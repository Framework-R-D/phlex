#include "phlex/core/consumer.hpp"
#include "phlex/core/filter.hpp"
#include "phlex/core/framework_graph.hpp"
#include "phlex/core/join_registration.hpp"
#include "phlex/core/message.hpp"
#include "phlex/core/multilayer_join_node.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/core/resource_api.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/product_store.hpp"
#include "plugins/layer_generator.hpp"
#include "test/ostream_logger.hpp"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <oneapi/tbb/concurrent_vector.h>
#include <oneapi/tbb/parallel_invoke.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using namespace phlex;
using namespace phlex::detail;

namespace {
  // Provider algorithms
  unsigned int give_me_nums(data_cell_index const& id) { return id.number() - 1; }

  unsigned int give_me_other_nums(data_cell_index const& id) { return 100 + id.number() - 1; }

  constexpr bool evens_only(unsigned int const value)
  {
    spdlog::debug("evens_only: {} is {}", value, value % 2 == 0 ? "even" : "odd");
    return value % 2u == 0u;
  }
  constexpr bool odds_only(unsigned int const value)
  {
    spdlog::debug("odds_only: {} is {}", value, value % 2 == 0 ? "even" : "odd");
    return not evens_only(value);
  }

  // Hacky!
  struct sum_numbers {
    explicit sum_numbers(unsigned int const n) : total_{n} {}
    ~sum_numbers() { CHECK(sum == total_); }
    sum_numbers(sum_numbers const&) = delete;
    sum_numbers& operator=(sum_numbers const&) = delete;
    sum_numbers(sum_numbers&&) = delete;
    sum_numbers& operator=(sum_numbers&&) = delete;
    void add(unsigned int const num) { sum += num; }
    std::atomic<unsigned int> sum;

  private:
    unsigned int const total_;
  };

  // Hacky!
  struct collect_numbers {
    collect_numbers(std::initializer_list<unsigned int> numbers) : expected_{numbers} {}
    ~collect_numbers()
    {
      std::vector<unsigned int> sorted_actual(std::begin(actual), std::end(actual));
      std::ranges::sort(sorted_actual);
      CHECK(expected_ == sorted_actual);
    }
    collect_numbers(collect_numbers const&) = delete;
    collect_numbers& operator=(collect_numbers const&) = delete;
    collect_numbers(collect_numbers&&) = delete;
    collect_numbers& operator=(collect_numbers&&) = delete;
    void collect(unsigned int const num) { actual.push_back(num); }
    tbb::concurrent_vector<unsigned int> actual;

  private:
    // Immutable test expectation set at construction; intentionally prevents accidental mutation.
    // NOLINTNEXTLINE(cppcoreguidelines-avoid-const-or-ref-data-members)
    std::vector<unsigned int> const expected_;
  };

  // Hacky!
  struct check_multiple_numbers {
    explicit check_multiple_numbers(int const n) : total_{n}
    {
      spdlog::debug("construct check_multiple_numbers with n = {}", n);
    }
    ~check_multiple_numbers() { CHECK(std::abs(sum) >= std::abs(total_)); }
    check_multiple_numbers(check_multiple_numbers const&) = delete;
    check_multiple_numbers& operator=(check_multiple_numbers const&) = delete;
    check_multiple_numbers(check_multiple_numbers&&) = delete;
    check_multiple_numbers& operator=(check_multiple_numbers&&) = delete;
    void add_difference(unsigned int const a, unsigned int const b)
    {
      // The difference is calculated to test that add(a, b) yields a different result
      // than add(b, a).
      spdlog::debug(
        "check_multiple_numbers(n = {}): run add_difference. a = {}, b = {}", total_, a, b);
      sum += static_cast<int>(b) - static_cast<int>(a);
    }
    std::atomic<int> sum;

  private:
    int const total_;
  };

  constexpr bool in_range(unsigned int const b, unsigned int const e, unsigned int const i) noexcept
  {
    return i >= b and i < e;
  }

  class not_in_range {
  public:
    explicit not_in_range(unsigned int const b, unsigned int const e) : begin_{b}, end_{e} {}
    bool eval(unsigned int const i) const noexcept { return not in_range(begin_, end_, i); }

  private:
    // Immutable range bounds set at construction; intentionally prevents accidental mutation.
    // NOLINTBEGIN(cppcoreguidelines-avoid-const-or-ref-data-members)
    unsigned int const begin_;
    unsigned int const end_;
    // NOLINTEND(cppcoreguidelines-avoid-const-or-ref-data-members)
  };

  struct predicate_resource {
    using token_type = predicate_resource const*;
  };

  bool evens_with_resource(unsigned int const value, predicate_resource const*)
  {
    return value % 2u == 0u;
  }

  class filtered_unfolder {
  public:
    filtered_unfolder(unsigned int run_number, unsigned int event_number) :
      value_{run_number + event_number}
    {
    }
    static unsigned int initial_value() { return 0u; }
    static bool predicate(unsigned int index) { return index != 2u; }
    auto unfold(unsigned int index) const { return std::pair{index + 1u, value_ + index}; }

  private:
    unsigned int value_;
  };

  class invocation_consumer : public consumer {
  public:
    explicit invocation_consumer(
      tbb::flow::graph& g,
      product_selectors inputs = {{.creator = "input", .layer = "run", .suffix = "run_number"},
                                  {.creator = "input", .layer = "event", .suffix = "event_number"},
                                  {.creator = "input",
                                   .layer = "event",
                                   .suffix = "event_number"}}) :
      consumer{"invocation", {"accept"}, std::move(inputs), g, require_layers::multi_input_only},
      join_{g, "invocation", layers()},
      sink_{g}
    {
      make_edge(join_, sink_);
    }

    bool try_get(message_tuple<3>& messages) { return sink_.try_get(messages); }
    std::size_t num_calls() const override { return 0; }

  private:
    tbb::flow::receiver<message>& port_for(product_selector const& selector) override
    {
      return internal::receiver_for<3>(join_, input(), selector);
    }
    join_registration index_ports_for() override { return join_.index_ports(); }
    multilayer_join_node<3> join_;
    tbb::flow::queue_node<message_tuple<3>> sink_;
  };
}

TEST_CASE("Filtered invocation inputs tolerate every arrival order", "[filtering][issue1157]")
{
  using namespace phlex::experimental;
  bool const accept = GENERATE(true, false);
  std::array order{0, 1, 2, 3, 4};
  for (bool more = true; more; more = std::ranges::next_permutation(order).found) {
    CAPTURE(order, accept);
    std::ostringstream warnings;
    auto logger = phlex::test::use_ostream_logger(warnings);
    {
      tbb::flow::graph graph;
      invocation_consumer node{graph};
      filter gate{graph, node};
      auto const creator = node_name{"input"};
      auto const stage = "test"_id;
      auto const run = data_cell_index::job()->make_child("run", 0);
      auto const event = run->make_child("event", 0);
      auto run_store = std::make_shared<product_store>(run, &creator, &stage);
      run_store->add_product("input/run_number", 7u);
      auto event_store = std::make_shared<product_store>(event, &creator, &stage);
      event_store->add_product("input/event_number", 0u);
      auto const ports = node.index_ports();
      for (int const arrival : order) {
        switch (arrival) {
        case 0:
          REQUIRE(gate.data_port(0).try_put({.store = run_store, .id = 10}));
          break;
        case 1:
          REQUIRE(gate.data_port(1).try_put({.store = event_store, .id = 20}));
          REQUIRE(gate.data_port(2).try_put({.store = event_store, .id = 20}));
          break;
        case 2:
          REQUIRE(gate.predicate_port().try_put({.msg_id = 20, .result = accept}));
          break;
        case 3:
          REQUIRE(
            ports.participants[0].index_port->try_put({.index = run, .msg_id = 20, .cache = true}));
          for (std::size_t i = 1; i != 3; ++i) {
            REQUIRE(ports.participants[i].index_port->try_put(
              {.index = event, .msg_id = 20, .cache = false}));
          }
          break;
        case 4:
          REQUIRE(ports.participants[0].completion_port->try_put({.index = run, .count = 1}));
          break;
        default:
          FAIL("Unknown arrival case");
          break;
        }
        graph.wait_for_all();
      }
      message_tuple<3> messages;
      REQUIRE(node.try_get(messages) == accept);
      if (accept) {
        CHECK(std::get<0>(messages).store == run_store);
        CHECK(std::get<1>(messages).store == event_store);
        CHECK(std::get<2>(messages).store == event_store);
        CHECK(std::get<0>(messages).id == 20);
        CHECK(std::get<1>(messages).id == 20);
        CHECK(std::get<2>(messages).id == 20);
        CHECK(std::get<0>(messages).store->index() == run);
      }
      CHECK_FALSE(node.try_get(messages));
    }
    CHECK_FALSE(warnings.str().contains("Cached messages"));
  }
}

TEST_CASE("Rejected incomplete invocations release stores and ignore late data",
          "[filtering][issue1157][rejection]")
{
  using namespace phlex::experimental;
  auto const arrival = GENERATE(0, 1, 2);
  tbb::flow::graph graph;
  invocation_consumer node{graph,
                           {{.creator = "input", .layer = "event", .suffix = "run_number"},
                            {.creator = "input", .layer = "event", .suffix = "event_number"},
                            {.creator = "input", .layer = "event", .suffix = "missing"}}};
  filter gate{graph, node};
  auto const creator = node_name{"input"};
  auto const stage = "test"_id;
  auto const event = data_cell_index::job()->make_child("event", 0);
  for (std::size_t id = 1; id != 65; ++id) {
    CAPTURE(arrival, id);
    auto store = std::make_shared<product_store>(event, &creator, &stage);
    store->add_product("input/run_number", 7u);
    std::weak_ptr<product_store const> const lifetime = store;
    bool data_admitted{};
    bool decision_admitted{};
    auto send_data = [&] { data_admitted = gate.data_port(0).try_put({.store = store, .id = id}); };
    auto reject = [&] {
      decision_admitted = gate.predicate_port().try_put({.msg_id = id, .result = false});
    };
    if (arrival == 0) {
      send_data();
      store.reset();
      graph.wait_for_all();
      CHECK_FALSE(lifetime.expired());
      reject();
    } else if (arrival == 1) {
      reject();
      graph.wait_for_all();
      send_data();
      store.reset();
    } else {
      tbb::parallel_invoke(send_data, reject);
      store.reset();
    }
    graph.wait_for_all();
    REQUIRE(data_admitted);
    REQUIRE(decision_admitted);
    CHECK(lifetime.expired());

    auto late_store = std::make_shared<product_store>(event, &creator, &stage);
    late_store->add_product("input/event_number", 0u);
    std::weak_ptr<product_store const> const late_lifetime = late_store;
    REQUIRE(gate.data_port(1).try_put({.store = late_store, .id = id}));
    REQUIRE(gate.predicate_port().try_put({.msg_id = id, .result = true}));
    late_store.reset();
    graph.wait_for_all();
    CHECK(late_lifetime.expired());
    message_tuple<3> messages;
    CHECK_FALSE(node.try_get(messages));
  }
}

TEST_CASE("Rejected consumers do not retain ancestors when a filtered product never arrives",
          "[filtering][issue1157][rejection]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("run", {.parent_layer = "job", .count = 2});
  gen->add_layer("event", {.parent_layer = "run", .count = 32});
  auto g = framework_graph::without_driver("test");
  g.add_driver(gen);
  tbb::concurrent_vector<std::weak_ptr<unsigned int>> lifetimes;
  g.provide(
     "provide_run",
     [&lifetimes](data_cell_index const&) {
       auto token = std::make_shared<unsigned int>(7u);
       lifetimes.push_back(token);
       return token;
     },
     concurrency::unlimited)
    .output_product("input", "run_token", "run");
  g.provide(
     "provide_event",
     [](data_cell_index const& id) { return static_cast<unsigned int>(id.number()); },
     concurrency::unlimited)
    .output_product("input", "event_number", "event");
  product_selector const run{.creator = "input", .layer = "run", .suffix = "run_token"};
  product_selector const event{.creator = "input", .layer = "event", .suffix = "event_number"};
  g.predicate(
     "reject", [](unsigned int) { return false; }, concurrency::unlimited)
    .input_family(event);
  g.transform(
     "never_produced", [](unsigned int e) { return e; }, concurrency::unlimited)
    .input_family(event)
    .experimental_when("reject")
    .output_product_suffixes("event_number");
  product_selector const missing_event{
    .creator = "never_produced", .layer = "event", .suffix = "event_number"};
  g.observe(
     "never_called",
     [](std::shared_ptr<unsigned int> const&, unsigned int) {},
     concurrency::unlimited)
    .input_family(run, missing_event)
    .experimental_when("reject");

  g.execute();

  CHECK(g.execution_count("reject") == 64u);
  CHECK(g.execution_count("never_produced") == 0u);
  CHECK(g.execution_count("never_called") == 0u);
  REQUIRE(lifetimes.size() == 2u);
  CHECK(std::ranges::all_of(lifetimes, [](auto const& lifetime) { return lifetime.expired(); }));
}

TEST_CASE("Ambiguous filtered consumer names fail before graph wiring", "[filtering][issue1157]")
{
  bool const both_filtered = GENERATE(false, true);
  auto gen = experimental::layer_generator::make();
  gen->add_layer("run", {.parent_layer = "job", .count = 1});
  gen->add_layer("event", {.parent_layer = "run", .count = 2});
  auto g = framework_graph::without_driver("test");
  g.add_driver(gen);
  product_selector const run{.creator = "input", .layer = "run", .suffix = "run_number"};
  product_selector const event{.creator = "input", .layer = "event", .suffix = "event_number"};
  g.predicate(
     "accept", [](unsigned int) { return true; }, concurrency::unlimited)
    .input_family(event);
  if (both_filtered) {
    g.observe(
       "collision", [](unsigned int, unsigned int, unsigned int) {}, concurrency::unlimited)
      .input_family(run, event, event)
      .experimental_when("accept");
  } else {
    g.observe(
       "collision", [](unsigned int, unsigned int, unsigned int) {}, concurrency::unlimited)
      .input_family(run, event, event);
  }
  g.fold(
     "collision",
     [](unsigned int& total, unsigned int r, unsigned int e) { total += r + e; },
     concurrency::serial,
     "run")
    .input_family(run, event)
    .experimental_when("accept")
    .output_product_suffixes("total");

  CHECK_THROWS_WITH(g.execute(),
                    Catch::Matchers::ContainsSubstring(
                      "Filtered node 'collision' shares its name with another node"));
  CHECK(g.execution_count("accept") == 0u);
  CHECK(g.execution_count("collision") == 0u);
}

TEST_CASE("Filtered consumers distinguish competing provider stages", "[filtering][issue1157]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 2});
  auto g = framework_graph::without_driver("test");
  g.add_driver(gen);
  g.provide(
     "first_provider", [](data_cell_index const&) { return 1u; }, concurrency::unlimited)
    .output_product("input", "number", "event", "first");
  g.provide(
     "second_provider", [](data_cell_index const&) { return 2u; }, concurrency::unlimited)
    .output_product("input", "number", "event", "second");
  product_selector const first{
    .creator = "input", .layer = "event", .suffix = "number", .stage = "first"_id};
  product_selector const second{
    .creator = "input", .layer = "event", .suffix = "number", .stage = "second"_id};
  g.predicate(
     "accept", [](unsigned int number) { return number == 1u; }, concurrency::unlimited)
    .input_family(first);
  tbb::concurrent_vector<std::array<unsigned int, 3>> values;
  g.observe(
     "collect",
     [&values](unsigned int a, unsigned int b, unsigned int c) { values.push_back({a, b, c}); },
     concurrency::unlimited)
    .input_family(first, second, second)
    .experimental_when("accept");

  g.execute();

  CHECK(g.execution_count("accept") == 2u);
  CHECK(g.execution_count("collect") == 2u);
  REQUIRE(values.size() == 2u);
  std::array<unsigned int, 3> const expected{1u, 2u, 2u};
  CHECK(std::ranges::all_of(values, [&expected](auto const& value) { return value == expected; }));
}

TEST_CASE("Filtered unfolds retain ancestor inputs and child completion", "[filtering][issue1157]")
{
  std::ostringstream warnings;
  auto logger = phlex::test::use_ostream_logger(warnings);
  {
    auto gen = experimental::layer_generator::make();
    gen->add_layer("run", {.parent_layer = "job", .count = 1});
    gen->add_layer("event", {.parent_layer = "run", .count = 2});
    auto g = framework_graph::without_driver("test");
    g.add_driver(gen);
    g.provide(
       "provide_run", [](data_cell_index const&) { return 7u; }, concurrency::unlimited)
      .output_product("input", "run_number", "run");
    g.provide(
       "provide_event",
       [](data_cell_index const& id) { return static_cast<unsigned int>(id.number()); },
       concurrency::unlimited)
      .output_product("input", "event_number", "event");
    product_selector const run{.creator = "input", .layer = "run", .suffix = "run_number"};
    product_selector const event{.creator = "input", .layer = "event", .suffix = "event_number"};
    g.predicate(
       "accept", [](unsigned int) { return true; }, concurrency::unlimited)
      .input_family(event);
    g.unfold<filtered_unfolder>("split",
                                &filtered_unfolder::predicate,
                                &filtered_unfolder::unfold,
                                concurrency::unlimited,
                                "sample")
      .input_family(run, event)
      .experimental_when("accept")
      .output_product_suffixes("number");
    product_selector const sample{.creator = "split", .layer = "sample", .suffix = "number"};
    tbb::concurrent_vector<std::array<unsigned int, 3>> values;
    g.observe(
       "collect",
       [&values](unsigned int r, unsigned int e, unsigned int number) {
         values.push_back({r, e, number});
       },
       concurrency::unlimited)
      .input_family(run, event, sample);

    g.execute();

    CHECK(g.execution_count("accept") == 2u);
    CHECK(g.execution_count("split") == 2u);
    CHECK(g.execution_count("collect") == 4u);
    CHECK(g.seen_cell_count("sample") == 4u);
    std::vector<std::array<unsigned int, 3>> actual(values.begin(), values.end());
    std::ranges::sort(actual);
    std::vector<std::array<unsigned int, 3>> const expected{
      {7u, 0u, 7u}, {7u, 0u, 8u}, {7u, 1u, 8u}, {7u, 1u, 9u}};
    CHECK(actual == expected);
  }
  CHECK_FALSE(warnings.str().contains("Cached messages"));
}

TEST_CASE("Filtered consumers retain ancestor inputs", "[filtering][issue1157]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("run", {.parent_layer = "job", .count = 1});
  gen->add_layer("event", {.parent_layer = "run", .count = 2});
  auto g = framework_graph::without_driver("test");
  g.add_driver(gen);
  g.provide(
     "provide_run", [](data_cell_index const&) { return 7u; }, concurrency::unlimited)
    .output_product("input", "run_number", "run");
  g.provide(
     "provide_event",
     [](data_cell_index const& id) { return static_cast<unsigned int>(id.number()); },
     concurrency::unlimited)
    .output_product("input", "event_number", "event");
  product_selector const run{.creator = "input", .layer = "run", .suffix = "run_number"};
  product_selector const event{.creator = "input", .layer = "event", .suffix = "event_number"};
  g.predicate(
     "accept", [](unsigned int) { return true; }, concurrency::unlimited)
    .input_family(event);
  tbb::concurrent_vector<std::pair<unsigned int, unsigned int>> control;
  tbb::concurrent_vector<std::pair<unsigned int, unsigned int>> filtered;
  g.observe(
     "control",
     [&control](unsigned int r, unsigned int e) { control.emplace_back(r, e); },
     concurrency::unlimited)
    .input_family(run, event);
  g.observe(
     "filtered",
     [&filtered](unsigned int r, unsigned int e) { filtered.emplace_back(r, e); },
     concurrency::unlimited)
    .input_family(run, event)
    .experimental_when("accept");

  g.execute();

  std::vector<std::pair<unsigned int, unsigned int>> const expected{{7u, 0u}, {7u, 1u}};
  auto sorted = [](auto const& values) {
    std::vector<std::pair<unsigned int, unsigned int>> result(values.begin(), values.end());
    std::ranges::sort(result);
    return result;
  };
  CHECK(g.execution_count("accept") == 2u);
  CHECK(g.execution_count("control") == 2u);
  CHECK(sorted(control) == expected);
  CHECK(g.execution_count("filtered") == 2u);
  CHECK(sorted(filtered) == expected);
}

TEST_CASE("Filtered multilayer consumers preserve counts, producers, and resources",
          "[filtering][issue1157][resource]")
{
  bool const produced = GENERATE(false, true);
  unsigned int const events = GENERATE(0u, 2u);
  unsigned int const mode = GENERATE(0u, 1u, 2u);
  CAPTURE(produced, events, mode);
  std::ostringstream warnings;
  auto logger = phlex::test::use_ostream_logger(warnings);
  {
    auto gen = experimental::layer_generator::make();
    gen->add_layer("run", {.parent_layer = "job", .count = 2});
    gen->add_layer("event", {.parent_layer = "run", .count = events});
    auto g = framework_graph::without_driver("test");
    g.add_driver(gen);
    g.add_serialized_resource<predicate_resource>();
    g.provide(
       "provide_run",
       [](data_cell_index const& id) { return 7u + static_cast<unsigned int>(id.number()); },
       concurrency::unlimited)
      .output_product("input", "run_number", "run");
    g.provide(
       "provide_event",
       [](data_cell_index const& id) { return static_cast<unsigned int>(id.number()); },
       concurrency::unlimited)
      .output_product("input", "event_number", "event");
    product_selector run{
      .creator = "input", .layer = "run", .suffix = "run_number", .stage = "CURRENT"_id};
    product_selector event{
      .creator = "input", .layer = "event", .suffix = "event_number", .stage = "test"_id};
    if (produced) {
      g.transform(
         "copy_run", [](unsigned int r) { return r; }, concurrency::unlimited)
        .input_family(run)
        .output_product_suffixes("run_number");
      g.transform(
         "copy_event", [](unsigned int e) { return e; }, concurrency::unlimited)
        .input_family(event)
        .output_product_suffixes("event_number");
      run.creator = "copy_run";
      event.creator = "copy_event";
    }
    g.predicate(
       "accept",
       [mode](unsigned int e) { return mode == 0u or (mode == 1u and e == 1u); },
       concurrency::unlimited)
      .input_family(event);
    g.predicate(
       "also_accept", [](unsigned int) { return true; }, concurrency::unlimited)
      .input_family(event);
    tbb::concurrent_vector<std::pair<unsigned int, unsigned int>> control;
    tbb::concurrent_vector<std::pair<unsigned int, unsigned int>> filtered;
    std::atomic<unsigned int> resource_calls{};
    g.observe(
       "control",
       [&control](unsigned int r, unsigned int e) { control.emplace_back(r, e); },
       concurrency::unlimited)
      .input_family(run, event);
    g.observe(
       "filtered",
       [&filtered,
        &resource_calls](unsigned int e, unsigned int r, predicate_resource const* token) {
         filtered.emplace_back(r, e);
         resource_calls += token != nullptr;
       },
       concurrency::unlimited)
      .input_family(event, run, resource<predicate_resource>{})
      .experimental_when("accept", "also_accept");
    g.transform(
       "repeated",
       [](unsigned int r, unsigned int e, unsigned int repeated, predicate_resource const*) {
         return r + e + repeated;
       },
       concurrency::unlimited)
      .input_family(run, event, event, resource<predicate_resource>{})
      .experimental_when("accept", "also_accept")
      .output_product_suffixes("sum");
    tbb::concurrent_vector<unsigned int> sums;
    g.observe(
       "collect_sums", [&sums](unsigned int sum) { sums.push_back(sum); }, concurrency::unlimited)
      .input_family({.creator = "repeated", .layer = "event", .suffix = "sum"})
      .experimental_when("accept");

    g.execute();

    std::vector<std::pair<unsigned int, unsigned int>> expected_control;
    std::vector<std::pair<unsigned int, unsigned int>> expected_filtered;
    std::vector<unsigned int> expected_sums;
    for (unsigned int r = 7u; r != 9u; ++r) {
      for (unsigned int e = 0u; e != events; ++e) {
        expected_control.emplace_back(r, e);
        if (mode == 0u or (mode == 1u and e == 1u)) {
          expected_filtered.emplace_back(r, e);
          expected_sums.push_back(r + (2u * e));
        }
      }
    }
    auto sorted = [](auto const& values) {
      std::vector<typename std::remove_cvref_t<decltype(values)>::value_type> result(values.begin(),
                                                                                     values.end());
      std::ranges::sort(result);
      return result;
    };
    CHECK(sorted(control) == expected_control);
    CHECK(sorted(filtered) == expected_filtered);
    std::ranges::sort(expected_sums);
    CHECK(sorted(sums) == expected_sums);
    std::size_t const expected_event_count = 2u * std::size_t{events};
    CHECK(g.execution_count("accept") == expected_event_count);
    CHECK(g.execution_count("also_accept") == expected_event_count);
    CHECK(g.execution_count("control") == expected_control.size());
    CHECK(g.execution_count("filtered") == expected_filtered.size());
    CHECK(g.execution_count("repeated") == expected_filtered.size());
    CHECK(g.execution_count("collect_sums") == expected_filtered.size());
    CHECK(resource_calls == expected_filtered.size());
  }
  CHECK_FALSE(warnings.str().contains("Cached messages"));
}

TEST_CASE("Filtered folds retain ancestor inputs", "[filtering][issue1157][fold][resource]")
{
  unsigned int const events = GENERATE(0u, 2u);
  bool const produced = GENERATE(false, true);
  CAPTURE(events, produced);
  std::ostringstream warnings;
  auto logger = phlex::test::use_ostream_logger(warnings);
  {
    auto gen = experimental::layer_generator::make();
    gen->add_layer("run", {.parent_layer = "job", .count = 1});
    gen->add_layer("event", {.parent_layer = "run", .count = events});
    auto g = framework_graph::without_driver("test");
    g.add_driver(gen);
    g.add_serialized_resource<predicate_resource>();
    g.provide(
       "provide_run", [](data_cell_index const&) { return 7u; }, concurrency::unlimited)
      .output_product("input", "run_number", "run");
    g.provide(
       "provide_event",
       [](data_cell_index const& id) { return static_cast<unsigned int>(id.number()); },
       concurrency::unlimited)
      .output_product("input", "event_number", "event");
    product_selector run{.creator = "input", .layer = "run", .suffix = "run_number"};
    product_selector event{.creator = "input", .layer = "event", .suffix = "event_number"};
    if (produced) {
      g.transform(
         "copy_run", [](unsigned int r) { return r; }, concurrency::unlimited)
        .input_family(run)
        .output_product_suffixes("run_number");
      g.transform(
         "copy_event", [](unsigned int e) { return e; }, concurrency::unlimited)
        .input_family(event)
        .output_product_suffixes("event_number");
      run.creator = "copy_run";
      event.creator = "copy_event";
    }
    g.predicate(
       "accept", [](unsigned int) { return true; }, concurrency::unlimited)
      .input_family(event);
    std::atomic<unsigned int> resource_calls{};
    g.fold(
       "sum",
       [&resource_calls](std::atomic<unsigned int>& total,
                         unsigned int r,
                         unsigned int e,
                         predicate_resource const* token) {
         total += (10u * r) + e;
         resource_calls += token != nullptr;
       },
       concurrency::unlimited,
       "run")
      .input_family(run, event, resource<predicate_resource>{})
      .experimental_when("accept")
      .output_product_suffixes("total");
    tbb::concurrent_vector<unsigned int> totals;
    g.observe(
       "collect_totals",
       [&totals](unsigned int total) { totals.push_back(total); },
       concurrency::unlimited)
      .input_family({.creator = "sum", .layer = "run", .suffix = "total"});

    g.execute();

    CHECK(g.execution_count("accept") == events);
    CHECK(g.execution_count("sum") == events);
    CHECK(g.execution_count("collect_totals") == 1u);
    CHECK(resource_calls == events);
    REQUIRE(totals.size() == 1u);
    CHECK(totals.front() == (events == 0u ? 0u : 141u));
  }
  CHECK_FALSE(warnings.str().contains("Cached messages"));
}

TEST_CASE("Predicate receives a resource token", "[filtering][resource]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 10, .start_at = 1});
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  g.add_serialized_resource<predicate_resource>();
  g.provide("provide_num", give_me_nums, concurrency::unlimited)
    .output_product("input", "num", "event");
  g.predicate("evens_with_resource", evens_with_resource, concurrency::unlimited)
    .input_family({.creator = "input", .layer = "event", .suffix = "num"},
                  resource<predicate_resource>{});
  g.observe(
     "collect_evens", [](unsigned int) {}, concurrency::unlimited)
    .input_family({.creator = "input", .layer = "event", .suffix = "num"})
    .experimental_when("evens_with_resource");

  g.execute();

  CHECK(g.execution_count("evens_with_resource") == 10);
  CHECK(g.execution_count("collect_evens") == 5);
}

TEST_CASE("Two predicates", "[filtering]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 10, .start_at = 1});
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  g.provide("provide_num", give_me_nums, concurrency::unlimited)
    .output_product("input", "num", "event");
  g.predicate("evens_only", evens_only, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "num"});
  g.predicate("odds_only", odds_only, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "num"});
  g.make<sum_numbers>(20u)
    .observe("add_evens", &sum_numbers::add, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "num"})
    .experimental_when("evens_only");
  g.make<sum_numbers>(25u)
    .observe("add_odds", &sum_numbers::add, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "num"})
    .experimental_when("odds_only");

  g.execute();

  CHECK(g.execution_count("add_evens") == 5);
  CHECK(g.execution_count("add_odds") == 5);
}

TEST_CASE("Two predicates in series", "[filtering]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 10, .start_at = 1});
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  g.provide("provide_num", give_me_nums, concurrency::unlimited)
    .output_product("input", "num", "event");
  g.predicate("evens_only", evens_only, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "num"});
  g.predicate("odds_only", odds_only, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "num"})
    .experimental_when("evens_only");
  g.make<sum_numbers>(0u)
    .observe("add", &sum_numbers::add, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "num"})
    .experimental_when("odds_only");

  g.execute();

  CHECK(g.execution_count("add") == 0);
}

TEST_CASE("Two predicates in parallel", "[filtering]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 10, .start_at = 1});
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  g.provide("provide_num", give_me_nums, concurrency::unlimited)
    .output_product("input", "num", "event");
  g.predicate("evens_only", evens_only, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "num"});
  g.predicate("odds_only", odds_only, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "num"});
  g.make<sum_numbers>(0u)
    .observe("add", &sum_numbers::add, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "num"})
    .experimental_when("odds_only", "evens_only");

  g.execute();

  CHECK(g.execution_count("add") == 0);
}

TEST_CASE("Three predicates in parallel", "[filtering]")
{
  struct predicate_config {
    std::string name;
    unsigned int begin;
    unsigned int end;
  };
  std::vector<predicate_config> const configs{{.name = "exclude_0_to_4", .begin = 0, .end = 4},
                                              {.name = "exclude_6_to_7", .begin = 6, .end = 7},
                                              {.name = "exclude_gt_8", .begin = 8, .end = -1u}};

  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 10, .start_at = 1});
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  g.provide("provide_num", give_me_nums, concurrency::unlimited)
    .output_product("input", "num", "event");
  for (auto const& [name, b, e] : configs) {
    g.make<not_in_range>(b, e)
      .predicate(name, &not_in_range::eval, concurrency::unlimited)
      .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "num"});
  }

  std::vector<std::string> const predicate_names{
    "exclude_0_to_4", "exclude_6_to_7", "exclude_gt_8"};
  auto const expected_numbers = {4u, 5u, 7u};
  g.make<collect_numbers>(expected_numbers)
    .observe("collect", &collect_numbers::collect, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "num"})
    .experimental_when(predicate_names);

  g.execute();

  CHECK(g.execution_count("collect") == 3);
}

TEST_CASE("Two predicates in parallel (each with multiple arguments)", "[filtering]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 10, .start_at = 1});
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  g.provide("provide_num", give_me_nums, concurrency::unlimited)
    .output_product("input", "num", "event");
  g.provide("provide_other_num", give_me_other_nums, concurrency::unlimited)
    .output_product("input", "other_num", "event");
  g.predicate("evens_only", evens_only, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "num"});
  g.predicate("odds_only", odds_only, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "num"});
  g.make<check_multiple_numbers>(5 * 100)
    .observe("check_evens", &check_multiple_numbers::add_difference, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "num"},
                  product_selector{.creator = "input",
                                   .layer = "event",
                                   .suffix = "other_num"}) // <= Note input order
    .experimental_when("evens_only");

  g.make<check_multiple_numbers>(-5 * 100)
    .observe("check_odds", &check_multiple_numbers::add_difference, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "other_num"},
                  product_selector{
                    .creator = "input", .layer = "event", .suffix = "num"}) // <= Note input order
    .experimental_when("odds_only");
  g.observe(
     "print_evens",
     [](unsigned int i, unsigned int j) { spdlog::debug("{} is EVEN, j is {}", i, j); },
     concurrency::unlimited)
    .input_family(
      product_selector{.creator = "input"_id, .layer = "event"_id, .suffix = "num"_id},
      product_selector{.creator = "input"_id, .layer = "event"_id, .suffix = "other_num"_id})
    .experimental_when("evens_only");
  g.observe(
     "print_odds",
     [](unsigned int i, unsigned int j) { spdlog::debug("{} is ODD. j is {}", i, j); },
     concurrency::unlimited)
    .input_family(
      product_selector{.creator = "input"_id, .layer = "event"_id, .suffix = "num"_id},
      product_selector{.creator = "input"_id, .layer = "event"_id, .suffix = "other_num"_id})
    .experimental_when("odds_only");
  g.execute();

  CHECK(g.execution_count("check_odds") == 5);
  CHECK(g.execution_count("check_evens") == 5);
}
