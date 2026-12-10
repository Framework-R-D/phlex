// =======================================================================================
// This test executes unfolding functionality using the following graph
//
//     Index Router
//          |
//      unfold (creates children)
//          |
//         add(*)
//          |
//     print_result
//
// where the asterisk (*) indicates a fold step.  The difference here is that the
// *unfold* is responsible for sending the flush token instead of the
// source/index_router.
// =======================================================================================

#include "phlex/core/framework_graph.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/core/resource_api.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/handle.hpp"
#include "phlex/model/layer_path.hpp"
#include "phlex/utilities/sleep_for.hpp"
#include "phlex/utilities/thread_counter.hpp"
#include "plugins/layer_generator.hpp"
#include "test/ostream_logger.hpp"
#include "test/products_for_output.hpp"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <atomic>
// Provides chrono literals used below but attributed to a transitive include by include-cleaner.
#include <chrono> // IWYU pragma: keep
#include <cstddef>
#include <memory>
#include <numeric>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace phlex;
using namespace std::chrono_literals;

namespace {
  class iota {
  public:
    explicit iota(unsigned int max_number) : max_{max_number} {}
    static unsigned int initial_value() { return 0; }
    bool predicate(unsigned int i) const { return i != max_; }
    static auto unfold(unsigned int i) { return std::make_pair(i + 1, i); };

  private:
    unsigned int max_;
  };

  using numbers_t = std::vector<unsigned int>;

  class iterate_through {
  public:
    explicit iterate_through(numbers_t const& numbers) :
      begin_{numbers.begin()}, end_{numbers.end()}
    {
    }
    auto initial_value() const { return begin_; }
    bool predicate(numbers_t::const_iterator it) const { return it != end_; }
    static auto unfold(numbers_t::const_iterator it, data_cell_index const& lid)
    {
      spdlog::info("Unfolding into {}", lid.to_string());
      auto num = *it;
      return std::make_pair(++it, num);
    };

  private:
    numbers_t::const_iterator begin_;
    numbers_t::const_iterator end_;
  };

  void add(std::atomic<unsigned int>& counter, unsigned number) { counter += number; }
  void add_numbers(std::atomic<unsigned int>& counter, unsigned number) { counter += number; }

  using indexed_sums = std::vector<std::pair<unsigned int, unsigned int>>;

  // Provider algorithms
  unsigned int provide_max_number(data_cell_index const& id) { return 10u * (id.number() + 1); }

  auto provide_ten_numbers(data_cell_index const& id) { return numbers_t(10, id.number() + 1); }

  class iota_two_inputs {
  public:
    iota_two_inputs(unsigned int max_number, numbers_t numbers) :
      max_{max_number}, numbers_{std::move(numbers)}
    {
    }
    static unsigned int initial_value() { return 0; }
    bool predicate(unsigned int i) const { return i != max_ && !numbers_.empty(); }
    static auto unfold(unsigned int i) { return std::make_pair(i + 1, i); };

  private:
    unsigned int max_;
    numbers_t numbers_;
  };

  class iota_with_ancestor : public iota {
  public:
    iota_with_ancestor(unsigned int max_number, unsigned int /*ancestor*/) : iota{max_number} {}
  };

  void check_no_cached_entries(std::ostringstream const& output)
  {
    auto const messages = output.str();
    CHECK_FALSE(messages.contains("Cached"));
  }

  // Test load-bearing resource for unfold operations.
  struct unfold_resource {
    using token_type = unfold_resource*;

    detail::thread_counter::counter_type concurrent_unfolds;
  };

  class resource_iota {
  public:
    explicit resource_iota(unsigned int max_number) : max_{max_number} {}

    static unsigned int initial_value() { return 0; }
    bool predicate(unsigned int i) const { return i != max_; }

    static auto unfold(unsigned int i, unfold_resource* resource)
    {
      detail::thread_counter const guard{resource->concurrent_unfolds};
      detail::spin_for(1ms);
      return std::make_pair(i + 1, i);
    }

  private:
    unsigned int max_;
  };
}

TEST_CASE("Splitting the processing", "[graph]")
{
  std::ostringstream output;
  auto logger = test::use_ostream_logger(output);
  indexed_sums sums1;
  indexed_sums sums2;
  {
    constexpr auto index_limit = 2u;

    auto gen = experimental::layer_generator::make();
    gen->add_layer("event", {.parent_layer = "job", .count = index_limit});

    auto g = phlex::detail::framework_graph::without_driver("test");
    g.add_driver(gen);

    g.provide("provide_max_number", provide_max_number, concurrency::unlimited)
      .output_product("input", "max_number", "event");
    g.provide("provide_ten_numbers", provide_ten_numbers, concurrency::unlimited)
      .output_product("input", "ten_numbers", "event");

    g.unfold<iota>("iota", &iota::predicate, &iota::unfold, concurrency::unlimited, "lower1")
      .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "max_number"})
      .output_product_suffixes("new_number");
    g.fold("add", add, concurrency::unlimited, "event")
      .input_family(product_selector{.creator = "iota", .layer = "lower1", .suffix = "new_number"})
      .output_product_suffixes("sum1");
    g.observe(
       "check_sum",
       [&sums1](handle<unsigned int> sum) {
         sums1.emplace_back(sum.data_cell_index().number(), *sum);
       },
       concurrency::serial)
      .input_family(product_selector{.creator = "add", .layer = "event", .suffix = "sum1"});

    g.unfold<iterate_through>("iterate_through",
                              &iterate_through::predicate,
                              &iterate_through::unfold,
                              concurrency::unlimited,
                              "lower2")
      .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "ten_numbers"})
      .output_product_suffixes("each_number");
    g.fold("add_numbers", add_numbers, concurrency::unlimited, "event")
      .input_family(
        product_selector{.creator = "iterate_through", .layer = "lower2", .suffix = "each_number"})
      .output_product_suffixes("sum2");
    g.observe(
       "check_sum_same",
       [&sums2](handle<unsigned int> sum) {
         sums2.emplace_back(sum.data_cell_index().number(), *sum);
       },
       concurrency::serial)
      .input_family(product_selector{.creator = "add_numbers", .layer = "event", .suffix = "sum2"});

    g.make<experimental::test::products_for_output>().output(
      "save", &experimental::test::products_for_output::save, concurrency::serial);

    g.execute();

    CHECK(g.execution_count("iota") == index_limit);
    CHECK(g.execution_count("add") == 30);

    CHECK(g.execution_count("iterate_through") == index_limit);
    CHECK(g.execution_count("add_numbers") == 20);
  }
  std::ranges::sort(sums1);
  std::ranges::sort(sums2);
  CHECK(sums1 == indexed_sums{{0u, 45u}, {1u, 190u}});
  CHECK(sums2 == indexed_sums{{0u, 10u}, {1u, 20u}});
  // The graph must be destroyed before checking for cached-entry warnings.
  check_no_cached_entries(output);
}

// =======================================================================================
// This test exercises a multi-layer transform whose two inputs come from different data
// layers: one from the unfolded (child) layer and one from the parent (event) layer.
//
/*     Index Router                                                                     */
/*          |                                                                           */
/*     provide_max_number (event layer)                                                 */
/*          |      \                                                                    */
/*     unfold/iota (creates "subevent" children)                                        */
/*          |        \                                                                  */
/*          |         \                                                                 */
/*   (subevent)        (event, repeated)                                                */
/*    new_number        max_number                                                      */
/*          \          /                                                                */
/*      multi-layer transform: max_number + new_number                                  */
// =======================================================================================
TEST_CASE("Multi-layer transform with one input from an unfold", "[graph]")
{
  constexpr auto index_limit = 2u;

  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = index_limit});

  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);

  g.provide("provide_max_number", provide_max_number, concurrency::unlimited)
    .output_product("input", "max_number", "event");

  g.unfold<iota>("iota", &iota::predicate, &iota::unfold, concurrency::unlimited, "subevent")
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "max_number"})
    .output_product_suffixes("new_number");

  g.transform(
     "add_max_and_new",
     [](unsigned int i, unsigned int j) { return i + j; },
     concurrency::unlimited)
    .input_family(product_selector{.creator = "iota", .layer = "subevent", .suffix = "new_number"},
                  product_selector{.creator = "input", .layer = "event", .suffix = "max_number"})
    .output_product_suffixes("result");

  g.execute();

  // event 0: max_number=10, new_number in [0,9]  -> 10 executions
  // event 1: max_number=20, new_number in [0,19] -> 20 executions
  CHECK(g.execution_count("iota") == index_limit);
  CHECK(g.execution_count("add_max_and_new") == 30u);
}

TEST_CASE("Unfold stores each return slot after the cursor as a product", "[graph][unfold]")
{
  std::vector<unsigned int> numbers;
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 1});
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  g.provide("provide_max_number", provide_max_number, concurrency::unlimited)
    .output_product("input", "max_number", "event");

  auto const register_unfold = [&g](auto generate) {
    g.unfold<iota>("split", &iota::predicate, generate, concurrency::unlimited, "subevent")
      .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "max_number"})
      .output_product_suffixes("number");
  };

  SECTION("One scalar product")
  {
    g.observe(
       "check_number",
       [&numbers](handle<unsigned int> product) {
         auto const i = product.data_cell_index().number();
         CHECK(*product == i);
         numbers.push_back(static_cast<unsigned int>(i));
       },
       concurrency::serial)
      .input_family(product_selector{.creator = "split", .layer = "subevent", .suffix = "number"});

    SECTION("Pair return")
    {
      register_unfold([](unsigned int i) { return std::pair{i + 1, i}; });
    }
    SECTION("Tuple return")
    {
      register_unfold([](unsigned int i) { return std::tuple{i + 1, i}; });
    }
  }
  SECTION("One tuple-valued product")
  {
    g.observe(
       "check_number",
       [&numbers](handle<std::tuple<unsigned int, unsigned int>> product) {
         auto const i = product.data_cell_index().number();
         CHECK(std::get<0>(*product) == i);
         CHECK(std::get<1>(*product) == i + 100);
         numbers.push_back(static_cast<unsigned int>(i));
       },
       concurrency::serial)
      .input_family(product_selector{.creator = "split", .layer = "subevent", .suffix = "number"});

    SECTION("Pair return")
    {
      register_unfold([](unsigned int i) { return std::pair{i + 1, std::tuple{i, i + 100}}; });
    }
    SECTION("Tuple return")
    {
      register_unfold([](unsigned int i) { return std::tuple{i + 1, std::tuple{i, i + 100}}; });
    }
  }

  g.execute();
  CHECK(g.execution_count("split") == 1);
  CHECK(g.execution_count("check_number") == 10);
  std::ranges::sort(numbers);
  CHECK(numbers == numbers_t{0, 1, 2, 3, 4, 5, 6, 7, 8, 9});
}

TEST_CASE("Unfold products are independently selectable by suffix", "[graph][unfold]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 1});
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  g.provide("provide_max_number", provide_max_number, concurrency::unlimited)
    .output_product("input", "max_number", "event");

  auto const register_unfold = [&g](auto generate) {
    g.unfold<iota>("split", &iota::predicate, generate, concurrency::unlimited, "subevent")
      .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "max_number"})
      .output_product_suffixes("number", "offset", "owned");
  };

  SECTION("Generator without a child index")
  {
    register_unfold([](unsigned int i) {
      return std::tuple{i + 1, i, i + 100, std::make_unique<unsigned int>(i + 200)};
    });
  }
  SECTION("Generator with a child index")
  {
    register_unfold([](unsigned int i, data_cell_index const& index) {
      return std::tuple{i + 1,
                        static_cast<unsigned int>(index.number()),
                        i + 100,
                        std::make_unique<unsigned int>(i + 200)};
    });
  }

  g.observe(
     "check_number",
     [](handle<unsigned int> number) { CHECK(*number == number.data_cell_index().number()); },
     concurrency::serial)
    .input_family(product_selector{.creator = "split", .layer = "subevent", .suffix = "number"});
  g.observe(
     "check_offset",
     [](handle<unsigned int> offset) { CHECK(*offset == offset.data_cell_index().number() + 100); },
     concurrency::serial)
    .input_family(product_selector{.creator = "split", .layer = "subevent", .suffix = "offset"});
  g.observe(
     "check_owned",
     [](handle<std::unique_ptr<unsigned int>> owned) {
       REQUIRE(*owned);
       CHECK(**owned == owned.data_cell_index().number() + 200);
     },
     concurrency::serial)
    .input_family(product_selector{.creator = "split", .layer = "subevent", .suffix = "owned"});
  g.execute();
  CHECK(g.execution_count("split") == 1);
  CHECK(g.execution_count("check_number") == 10);
  CHECK(g.execution_count("check_offset") == 10);
  CHECK(g.execution_count("check_owned") == 10);
}

TEST_CASE("Unfold deduplicates same-layer inputs for bookkeeping", "[graph]")
{
  std::ostringstream output;
  auto logger = test::use_ostream_logger(output);
  indexed_sums sums;
  {
    constexpr auto index_limit = 2u;

    auto gen = experimental::layer_generator::make();
    gen->add_layer("event", {.parent_layer = "job", .count = index_limit});

    auto g = phlex::detail::framework_graph::without_driver("test");
    g.add_driver(gen);

    g.provide("provide_max_number", provide_max_number, concurrency::unlimited)
      .output_product("input", "max_number", "event");
    g.provide("provide_ten_numbers", provide_ten_numbers, concurrency::unlimited)
      .output_product("input", "ten_numbers", "event");

    g.unfold<iota_two_inputs>("iota_two_inputs",
                              &iota_two_inputs::predicate,
                              &iota_two_inputs::unfold,
                              concurrency::unlimited,
                              "subevent")
      .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "max_number"},
                    product_selector{.creator = "input", .layer = "event", .suffix = "ten_numbers"})
      .output_product_suffixes("new_number");

    g.fold("add_dual_input_unfold", add, concurrency::unlimited, "event")
      .input_family(
        product_selector{.creator = "iota_two_inputs", .layer = "subevent", .suffix = "new_number"})
      .output_product_suffixes("sum");

    g.observe(
       "check_dual_input_unfold_sum",
       [&sums](handle<unsigned int> sum) {
         sums.emplace_back(sum.data_cell_index().number(), *sum);
       },
       concurrency::serial)
      .input_family(
        product_selector{.creator = "add_dual_input_unfold", .layer = "event", .suffix = "sum"});

    g.execute();

    CHECK(g.execution_count("iota_two_inputs") == index_limit);
    CHECK(g.execution_count("add_dual_input_unfold") == 30u);
  }
  std::ranges::sort(sums);
  CHECK(sums == indexed_sums{{0u, 45u}, {1u, 190u}});
  // The graph must be destroyed before checking for cached-entry warnings.
  check_no_cached_entries(output);
}

TEST_CASE("Unfold receives a resource token", "[graph][unfold][resource]")
{
  constexpr auto num_events = 2u;

  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = num_events});

  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  g.add_serialized_resource<unfold_resource>();

  g.provide(
     "provide_max_number", [](data_cell_index const&) { return 10u; }, concurrency::unlimited)
    .output_product("input", "max_number", "event");

  g.unfold<resource_iota>("resource_iota",
                          &resource_iota::predicate,
                          &resource_iota::unfold,
                          concurrency::unlimited,
                          "subevent")
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "max_number"},
                  resource<unfold_resource>{})
    .output_product_suffixes("new_number");

  g.execute();

  CHECK(g.execution_count("resource_iota") == num_events);
}

// Reproducer for issue #955: job -> spill --split_a--> a --split_b--> b.
// Joining the spill product in split_b must not prevent the spill fold from flushing.
TEST_CASE("Nested unfold with a higher-layer input flushes the outer layer", "[graph][unfold]")
{
  using data_cell_index_number = unsigned int;
  using counts_t = std::vector<std::pair<data_cell_index_number, int>>;
  struct scenario {
    char const* description;
    std::vector<unsigned int> expected_b_counts;
  };
  auto const test =
    GENERATE(scenario{.description = "Two-input nested unfold (issue reproducer)",
                      .expected_b_counts = {2u, 2u, 2u}},
             scenario{.description = "Some empty b children, including an empty spill partition",
                      .expected_b_counts = {0u, 1u, 2u}},
             scenario{.description = "All b partitions empty", .expected_b_counts = {0u, 0u, 0u}});
  CAPTURE(test.description);

  std::ostringstream output;
  auto logger = test::use_ostream_logger(output);
  auto const run_graph = [](scenario const& test) {
    counts_t counts;
    counts_t sums;
    auto const num_spills = static_cast<unsigned int>(test.expected_b_counts.size());
    auto const num_b =
      std::accumulate(test.expected_b_counts.begin(), test.expected_b_counts.end(), std::size_t{0});

    auto gen = experimental::layer_generator::make();
    gen->add_layer("spill", {.parent_layer = "job", .count = num_spills});

    auto g = phlex::detail::framework_graph::without_driver("test");
    g.add_driver(gen);
    g.provide(
       "provide_n", [](data_cell_index const&) { return 2u; }, concurrency::unlimited)
      .output_product("src", "n", "spill");

    product_selector const spill_n{.creator = "src", .layer = "spill", .suffix = "n"};
    product_selector const a_n{.creator = "split_a", .layer = "a", .suffix = "n"};
    product_selector const b_n{.creator = "split_b", .layer = "b", .suffix = "n"};
    product_selector const split_b_input{
      .creator = "set_b_child_count", .layer = "a", .suffix = "n"};

    g.transform(
       "set_b_child_count",
       [expected_b_counts = test.expected_b_counts](handle<unsigned int> n) {
         auto const& index = n.data_cell_index();
         auto const spill_number = index.parent()->number();
         return static_cast<unsigned int>(index.number() < expected_b_counts.at(spill_number));
       },
       concurrency::unlimited)
      .input_family(a_n)
      .output_product_suffixes("n");

    g.unfold<iota>("split_a", &iota::predicate, &iota::unfold, concurrency::unlimited, "a")
      .input_family(spill_n)
      .output_product_suffixes("n");

    g.unfold<iota_with_ancestor>(
       "split_b", &iota::predicate, &iota::unfold, concurrency::unlimited, "b")
      .input_family(split_b_input, spill_n)
      .output_product_suffixes("n");

    g.fold(
       "count", [](int& count, unsigned int) { ++count; }, concurrency::serial, "spill")
      .input_family(b_n)
      .output_product_suffixes("count");
    g.observe(
       "check_count",
       [&counts](handle<int> count) {
         counts.emplace_back(count.data_cell_index().number(), *count);
       },
       concurrency::serial)
      .input_family(product_selector{.creator = "count", .layer = "spill", .suffix = "count"});

    g.transform(
       "join_b_spill",
       [](unsigned int b, unsigned int spill) { return static_cast<int>(b + spill); },
       concurrency::unlimited)
      .input_family(b_n, spill_n)
      .output_product_suffixes("n");
    g.fold(
       "sum_joined", [](int& sum, int n) { sum += n; }, concurrency::serial, "spill")
      .input_family(product_selector{.creator = "join_b_spill", .layer = "b", .suffix = "n"})
      .output_product_suffixes("sum");
    g.observe(
       "check_joined",
       [&sums](handle<int> sum) { sums.emplace_back(sum.data_cell_index().number(), *sum); },
       concurrency::serial)
      .input_family(product_selector{.creator = "sum_joined", .layer = "spill", .suffix = "sum"});

    g.execute();

    CHECK(g.execution_count("split_a") == num_spills);
    CHECK(g.execution_count("split_b") == static_cast<std::size_t>(2 * num_spills));
    CHECK(g.execution_count("count") == num_b);
    CHECK(g.execution_count("join_b_spill") == num_b);
    CHECK(g.execution_count("sum_joined") == num_b);
    // Check emission separately: checks inside the observer cannot catch it never running.
    CHECK(g.execution_count("check_count") == num_spills);
    CHECK(g.execution_count("check_joined") == num_spills);
    return std::make_pair(std::move(counts), std::move(sums));
  };
  // Destroy the graph before checking for cached-entry warnings.
  auto [counts, sums] = run_graph(test);
  std::ranges::sort(counts);
  std::ranges::sort(sums);
  counts_t expected_counts;
  counts_t expected_sums;
  for (data_cell_index_number spill = 0; spill != test.expected_b_counts.size(); ++spill) {
    auto const count = static_cast<int>(test.expected_b_counts[spill]);
    expected_counts.emplace_back(spill, count);
    // Each b product is 0, and the spill product is 2.
    expected_sums.emplace_back(spill, count * 2);
  }
  CHECK(counts == expected_counts);
  CHECK(sums == expected_sums);
  check_no_cached_entries(output);
}

TEST_CASE("Unfold flush expectations distinguish repeated layer names", "[graph][unfold]")
{
  std::ostringstream output;
  auto logger = test::use_ostream_logger(output);
  auto const run_graph = [] {
    std::vector<std::pair<std::string, int>> counts;
    std::vector<int> extra_counts;
    auto gen = experimental::layer_generator::make();
    gen->add_layer("run", {.parent_layer = "job", .count = 1});
    gen->add_layer("spill", {.parent_layer = "run", .count = 2});
    gen->add_layer("spill", {.parent_layer = "job", .count = 3});
    auto g = phlex::detail::framework_graph::without_driver("test");
    g.add_driver(gen);
    g.provide(
       "provide_n",
       [](data_cell_index const& index) { return index.depth() == 1 ? 2u : 3u; },
       concurrency::unlimited)
      .output_product("src", "n", "spill");
    g.provide(
       "provide_run", [](data_cell_index const&) { return 7u; }, concurrency::unlimited)
      .output_product("src", "n", "run");

    product_selector const spill_n{.creator = "src", .layer = "spill", .suffix = "n"};
    g.unfold<iota>("split_a", &iota::predicate, &iota::unfold, concurrency::unlimited, "a")
      .input_family(spill_n)
      .output_product_suffixes("n");
    // Only /job/run/spill has a run ancestor, so its flush gate expects a second unfold.
    g.unfold<iota_with_ancestor>(
       "split_c", &iota::predicate, &iota::unfold, concurrency::unlimited, "c")
      .input_family(spill_n, product_selector{.creator = "src", .layer = "run", .suffix = "n"})
      .output_product_suffixes("n");
    g.fold(
       "count_a", [](int& count, unsigned int) { ++count; }, concurrency::serial, "spill")
      .input_family(product_selector{.creator = "split_a", .layer = "a", .suffix = "n"})
      .output_product_suffixes("count");
    g.observe(
       "check_a",
       [&counts](handle<int> count) {
         counts.emplace_back(count.data_cell_index().layer_path().to_string(), *count);
       },
       concurrency::serial)
      .input_family(product_selector{.creator = "count_a", .layer = "spill", .suffix = "count"});
    g.fold(
       "count_c", [](int& count, unsigned int) { ++count; }, concurrency::serial, "run")
      .input_family(product_selector{.creator = "split_c", .layer = "c", .suffix = "n"})
      .output_product_suffixes("count");
    g.observe(
       "check_c",
       [&extra_counts](int count) { extra_counts.push_back(count); },
       concurrency::serial)
      .input_family(product_selector{.creator = "count_c", .layer = "run", .suffix = "count"});

    g.execute();
    CHECK(g.execution_count("split_a") == 5);
    CHECK(g.execution_count("split_c") == 2);
    CHECK(g.execution_count("count_a") == 12);
    CHECK(g.execution_count("count_c") == 6);
    CHECK(g.execution_count("check_a") == 5);
    CHECK(g.execution_count("check_c") == 1);
    return std::make_pair(std::move(counts), std::move(extra_counts));
  };
  // Destroy the graph before checking for cached-entry warnings.
  auto [counts, extra_counts] = run_graph();
  std::ranges::sort(counts);
  CHECK(counts == std::vector<std::pair<std::string, int>>{{"/job/run/spill", 3},
                                                           {"/job/run/spill", 3},
                                                           {"/job/spill", 2},
                                                           {"/job/spill", 2},
                                                           {"/job/spill", 2}});
  CHECK(extra_counts == std::vector<int>{6});
  check_no_cached_entries(output);
}
