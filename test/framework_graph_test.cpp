#include "phlex/core/framework_graph.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/core/source.hpp"
#include "phlex/driver.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/fixed_hierarchy.hpp"
#include "phlex/model/fwd.hpp"
#include "phlex/provider_bundle.hpp"
#include "plugins/layer_generator.hpp"
#include "test/ostream_logger.hpp"

#include <boost/core/demangle.hpp>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fmt/format.h>

#include <atomic>
#include <exception>
#include <functional>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

using namespace phlex;
using phlex::detail::driver_bundle;
using phlex::detail::framework_driver;

namespace {
  struct test_source final : phlex::source {
    provider_bundles create_providers(product_selector const&) override { return {}; }
  };

  struct other_source final : phlex::source {
    provider_bundles create_providers(product_selector const&) override { return {}; }
  };

  struct test_driver_builder {
    static fixed_hierarchy hierarchy() { return {}; }

    static std::function<void(data_cell_yielder const)> driver_function()
    {
      return [](data_cell_yielder const /*yielder*/) {};
    }
  };

  class split {
  public:
    explicit split(unsigned int count) : count_{count} {}
    static unsigned int initial_value() { return 0; }
    bool predicate(unsigned int i) const { return i < count_; }
    static auto unfold(unsigned int i) { return std::make_pair(i + 1, 1u); }

  private:
    unsigned int count_;
  };

  class split_with_run : public split {
  public:
    split_with_run(unsigned int count, unsigned int /*run*/) : split{count} {}
  };
}

TEST_CASE("Catch STL exceptions", "[graph]")
{
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(driver_bundle{
    .driver = [](framework_driver&) { throw std::runtime_error("STL error"); }, .hierarchy = {}});
  CHECK_THROWS_AS(g.execute(), std::exception);
}

TEST_CASE("Catch other exceptions", "[graph]")
{
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(driver_bundle{.driver = [](framework_driver&) { throw 2.5; }, .hierarchy = {}});
  CHECK_THROWS_AS(g.execute(), double);
}

TEST_CASE("Reject a second job index from the driver", "[graph]")
{
  auto g = phlex::detail::framework_graph::without_driver("test", 1);

  SECTION("Job-only driver")
  {
    g.add_driver(driver_bundle{.driver =
                                 [](framework_driver& driver) {
                                   driver.yield(data_cell_index::job());
                                   driver.yield(data_cell_index::job());
                                 },
                               .hierarchy = {}});
  }

  SECTION("Repeated job before driver children")
  {
    g.add_driver(driver_bundle{.driver =
                                 [](framework_driver& driver) {
                                   driver.yield(data_cell_index::job());
                                   driver.yield(data_cell_index::job());
                                 },
                               .hierarchy = fixed_hierarchy{{"run", "event"}}});
  }

  SECTION("Repeated job after driver children")
  {
    g.add_driver(driver_bundle{.driver =
                                 [](framework_driver& driver) {
                                   auto const job = data_cell_index::job();
                                   auto const run = job->make_child("run", 0);
                                   driver.yield(job);
                                   driver.yield(run);
                                   driver.yield(run->make_child("event", 0));
                                   driver.yield(data_cell_index::job());
                                 },
                               .hierarchy = fixed_hierarchy{{"run", "event"}}});
  }

  CHECK_THROWS_WITH(g.execute(),
                    "The driver emitted a second job-layer data cell. Only one job-layer data cell "
                    "is supported per graph execution. Emit the job once and yield subsequent data "
                    "cells as descendants of that job.");
}

TEST_CASE("Make progress with one thread", "[graph]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("spill", {.parent_layer = "job", .count = 1000});

  auto g = phlex::detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);
  auto const provider =
    g.provide([](data_cell_index const& index) -> unsigned int { return index.number(); },
              concurrency::unlimited)
      .index_family("spill")
      .output_product("input", "number");
  g.observe(
     "observe_number", [](unsigned int const /*number*/) {}, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "spill", .suffix = "number"});
  g.execute();

  CHECK(gen->emitted_cell_count("/job/spill") == 1000);
  CHECK(provider.execution_count() == 1000);
  CHECK(g.execution_count("observe_number") == 1000);
}

TEST_CASE("Stop driver when workflow throws exception", "[graph]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("spill", {.parent_layer = "job", .count = 1000});

  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  auto const provider = g.provide(
                           [](data_cell_index const&) -> unsigned int {
                             throw std::runtime_error("Error to stop driver");
                           },
                           concurrency::unlimited)
                          .index_family("spill")
                          .output_product("input", "number");

  // Must have at least one downstream node that requires something of the
  // provider...otherwise provider will not be executed.
  g.observe(
     "downstream_of_exception", [](unsigned int) {}, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "spill", .suffix = "number"});

  CHECK_THROWS(g.execute());

  // The framework will see no more data cells than what the driver emits.
  //
  // With the current implementation, it is possible that framework graph will not see the
  // "/job/spill" data layer before the job ends.  In that case, the "/job/spill" layer
  // will not have been recorded, and we therefore allow it to be "missing", which is what
  // the 'true' argument allows for.
  CHECK(gen->emitted_cell_count("/job/spill") >= g.seen_cell_count("/job/spill", true));

  // A node has not "executed" until it has returned successfully.  For that reason,
  // neither the "throw_exception" provider nor the "downstream_of_exception" observer
  // will have executed.
  CHECK(provider.execution_count() == 0ull);
  CHECK(g.execution_count("downstream_of_exception") == 0ull);
}

TEST_CASE("Throw when predicate specified by consumer does not exist", "[graph]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 1, .start_at = 1});

  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  g.provide([](data_cell_index const& id) -> unsigned int { return id.number(); },
            concurrency::unlimited)
    .index_family("event")
    .output_product("input", "num");

  g.observe(
     "observe_num", [](unsigned int const) {}, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "num"})
    .experimental_when("missing_predicate");

  CHECK_THROWS_WITH(
    g.execute(),
    Catch::Matchers::ContainsSubstring(
      "A non-existent filter with the name 'missing_predicate' was specified for observe_num"));
}

TEST_CASE("Throw for invalid deferred driver setup", "[graph]")
{
  auto g = phlex::detail::framework_graph::without_driver("test");

  SECTION("Throw when source specified for driver does not exist")
  {
    CHECK_THROWS_WITH(
      g.driver_proxy({"missing_source"}),
      Catch::Matchers::ContainsSubstring("Unknown source with name: missing_source"));
  }

  SECTION("Throw when no driver configured")
  {
    CHECK_THROWS_WITH(
      g.execute(), Catch::Matchers::ContainsSubstring("No driver configured for framework_graph"));
  }

  SECTION("Throw when configuring empty driver bundle")
  {
    CHECK_THROWS_WITH(
      g.add_driver(driver_bundle{}),
      Catch::Matchers::ContainsSubstring("Cannot configure framework_graph with an empty driver."));
  }
}

TEST_CASE("Use default driver", "[graph]")
{
  auto g = phlex::detail::framework_graph::with_default_driver("test");

  SECTION("Throw when attempting to add a driver in default mode")
  {
    CHECK_THROWS_WITH(
      g.add_driver(driver_bundle{}),
      Catch::Matchers::ContainsSubstring(
        "Cannot configure framework_graph with a driver when not in deferred mode."));
  }

  SECTION("Ensure default driver executes one job cell")
  {
    auto const provider =
      g.provide([](data_cell_index const&) -> unsigned int { return 42u; }, concurrency::unlimited)
        .index_family("job")
        .output_product("input", "number");
    g.observe(
       "observe_number", [](unsigned int const) {}, concurrency::unlimited)
      .input_family(product_selector{.creator = "input", .layer = "job", .suffix = "number"});

    g.execute();

    CHECK(provider.execution_count() == 1);
    CHECK(g.execution_count("observe_number") == 1);
  }
}

TEST_CASE("Throw on duplicate node registration", "[graph]")
{
  auto g = phlex::detail::framework_graph::with_default_driver("test");

  g.observe(
     "duplicate_name", [](unsigned int const) {}, concurrency::unlimited)
    .input_family(product_selector{.layer = "job"});
  g.observe(
     "duplicate_name", [](unsigned int const) {}, concurrency::unlimited)
    .input_family(product_selector{.layer = "job"});

  CHECK_THROWS_WITH(g.execute(),
                    Catch::Matchers::ContainsSubstring("Configuration errors") &&
                      Catch::Matchers::ContainsSubstring("duplicate_name"));
}

TEST_CASE("Allow late driver configuration", "[graph]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("spill", {.parent_layer = "job", .count = 3});

  auto g = phlex::detail::framework_graph::without_driver("test");

  auto const provider =
    g.provide([](data_cell_index const& index) -> unsigned int { return index.number(); },
              concurrency::unlimited)
      .index_family("spill")
      .output_product("input", "number");
  g.observe(
     "observe_number", [](unsigned int const /*number*/) {}, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "spill", .suffix = "number"});

  g.add_driver(gen);
  g.execute();

  CHECK(provider.execution_count() == 3);
  CHECK(g.execution_count("observe_number") == 3);
}

TEST_CASE("driver_proxy validates sources and generator", "[graph]")
{
  std::vector<phlex::source const*> sources{};
  auto src = std::make_unique<test_source>();
  sources.push_back(src.get());
  detail::driver_proxy const proxy{sources};

  SECTION("Throw when source parameter count mismatches")
  {
    CHECK_THROWS_WITH(
      proxy.driver(fixed_hierarchy{}, [](data_cell_cursor) {}),
      Catch::Matchers::ContainsSubstring(
        "Number of source parameters of driver function does not match the number of sources ") &&
        Catch::Matchers::ContainsSubstring("specified in the configuration"));
  }

  SECTION("Throw when driver_builder is empty")
  {
    std::shared_ptr<test_driver_builder> const null_generator{nullptr};
    CHECK_THROWS_WITH(
      proxy.driver(null_generator),
      Catch::Matchers::ContainsSubstring("Cannot configure driver with an empty driver builder"));
  }
}

TEST_CASE("driver_proxy creates bundle from driver builder", "[graph]")
{
  detail::driver_proxy const proxy{{}};
  auto const bundle = proxy.driver(std::make_shared<test_driver_builder>());

  CHECK(static_cast<bool>(bundle.driver));
}

TEST_CASE("Driver function receives registered source", "[graph]")
{
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_source<test_source>("src");

  test_source const* received_src{nullptr};
  auto bundle = g.driver_proxy({"src"}).driver(
    fixed_hierarchy{},
    [&received_src](data_cell_cursor, test_source const& src) { received_src = &src; });
  g.add_driver(std::move(bundle));
  g.execute();

  CHECK(received_src != nullptr);
}

TEST_CASE("Driver function throws on source type mismatch", "[graph]")
{
  // Register other_source but declare test_source const& in the driver function.
  // The source downcast inside invoke_driver_with_sources throws with context.
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_source<other_source>("src");

  auto bundle = g.driver_proxy({"src"}).driver(fixed_hierarchy{},
                                               [](data_cell_cursor, test_source const& /*src*/) {});
  g.add_driver(std::move(bundle));

  auto const expected_msg =
    fmt::format("Driver source type mismatch at source index 0: expected '{}' but got '{}'.",
                boost::core::demangle(typeid(test_source).name()),
                boost::core::demangle(typeid(other_source).name()));

  CHECK_THROWS_WITH(g.execute(), expected_msg);
}

TEST_CASE("Throw when configuring driver twice", "[graph]")
{
  auto g = phlex::detail::framework_graph::without_driver("test");

  auto gen = experimental::layer_generator::make();
  CHECK_NOTHROW(g.add_driver(gen));
  CHECK_THROWS_WITH(
    g.add_driver(gen),
    Catch::Matchers::ContainsSubstring("Driver has already been configured for framework_graph"));
}

TEST_CASE("Leaf-only hierarchy joins ancestor products and completes folds", "[graph][join]")
{
  auto const [description, hierarchy] =
    GENERATE(Catch::Generators::table<char const*, fixed_hierarchy>(
      {{"Implicit job prefix", fixed_hierarchy{{"run", "spill"}}},
       {"Explicit job prefix", fixed_hierarchy{{"job", "run", "spill"}}}}));
  CAPTURE(description);

  std::ostringstream output;
  auto logger = test::use_ostream_logger(output);
  auto const run_graph = [](fixed_hierarchy const& hierarchy) {
    std::vector<unsigned int> sums;
    auto g = phlex::detail::framework_graph::without_driver("test");
    g.add_driver(g.driver_proxy({}).driver(hierarchy, [](data_cell_cursor job) {
      for (auto r = 0u; r != 2; ++r) {
        auto run = job.yield_child("run", r);
        for (auto s = 0u; s != 3; ++s) {
          run.yield_child("spill", s);
        }
      }
    }));
    g.provide([](data_cell_index const&) { return 2u; }, concurrency::unlimited)
      .index_family("run")
      .output_product("input", "run_number");
    g.provide([](data_cell_index const&) { return 3u; }, concurrency::unlimited)
      .index_family("spill")
      .output_product("input", "spill_number");

    g.transform("join", [](unsigned int run, unsigned int spill) { return run + spill; })
      .input_family(
        product_selector{.creator = "input", .layer = "run", .suffix = "run_number"},
        product_selector{.creator = "input", .layer = "spill", .suffix = "spill_number"})
      .output_product_suffixes("number");
    g.fold(
       "joined_sum",
       [](std::atomic<unsigned int>& sum, unsigned int number) { sum += number; },
       concurrency::unlimited,
       "job",
       0u)
      .input_family(product_selector{.creator = "join", .layer = "spill", .suffix = "number"})
      .output_product_suffixes("sum");
    g.observe(
       "collect_joined_sum",
       [&sums](unsigned int sum) { sums.push_back(sum); },
       concurrency::serial)
      .input_family(product_selector{.creator = "joined_sum", .layer = "job", .suffix = "sum"});

    g.execute();
    CHECK(g.execution_count("join") == 6);
    CHECK(g.execution_count("joined_sum") == 6);
    CHECK(g.execution_count("collect_joined_sum") == 1);
    return sums;
  };
  // Destroy the graph before checking for cached-entry warnings.
  auto const sums = run_graph(hierarchy);
  CHECK(sums == std::vector<unsigned int>{30});
  CHECK_FALSE(output.str().contains("Cached"));
}

TEST_CASE("Leaf-only hierarchy resolves dependent multilayer unfolds", "[graph][unfold][issue955]")
{
  auto const [description, hierarchy] =
    GENERATE(Catch::Generators::table<char const*, fixed_hierarchy>(
      {{"Implicit job prefix", fixed_hierarchy{{"run", "spill"}}},
       {"Explicit job prefix", fixed_hierarchy{{"job", "run", "spill"}}}}));
  CAPTURE(description);

  std::ostringstream output;
  auto logger = test::use_ostream_logger(output);
  auto const run_graph = [](fixed_hierarchy const& hierarchy) {
    std::vector<unsigned int> sums;
    auto g = phlex::detail::framework_graph::without_driver("test");
    g.add_driver(g.driver_proxy({}).driver(hierarchy, [](data_cell_cursor job) {
      for (auto r = 0u; r != 2; ++r) {
        auto run = job.yield_child("run", r);
        for (auto s = 0u; s != 3; ++s) {
          run.yield_child("spill", s);
        }
      }
    }));
    g.provide([](data_cell_index const&) { return 2u; }, concurrency::unlimited)
      .index_family("run")
      .output_product("input", "run_number");
    g.provide([](data_cell_index const&) { return 3u; }, concurrency::unlimited)
      .index_family("spill")
      .output_product("input", "spill_number");

    // The dependent name sorts before its producer and consumes an implicit ancestor prefix.
    g.unfold<split_with_run>("a_split",
                             &split_with_run::predicate,
                             &split_with_run::unfold,
                             concurrency::unlimited,
                             "unit")
      .input_family(product_selector{.creator = "z_split", .layer = "piece", .suffix = "number"},
                    product_selector{.creator = "input", .layer = "run", .suffix = "run_number"})
      .output_product_suffixes("number");
    g.unfold<split>("z_split", &split::predicate, &split::unfold, concurrency::unlimited, "piece")
      .input_family(
        product_selector{.creator = "input", .layer = "spill", .suffix = "spill_number"})
      .output_product_suffixes("number");

    g.fold(
       "sum",
       [](std::atomic<unsigned int>& sum, unsigned int number) { sum += number; },
       concurrency::unlimited,
       "job",
       0u)
      .input_family(product_selector{.creator = "a_split", .layer = "unit", .suffix = "number"})
      .output_product_suffixes("sum");
    g.observe(
       "collect_sum", [&sums](unsigned int sum) { sums.push_back(sum); }, concurrency::serial)
      .input_family(product_selector{.creator = "sum", .layer = "job", .suffix = "sum"});

    g.execute();
    CHECK(g.execution_count("z_split") == 6);
    CHECK(g.execution_count("a_split") == 18);
    CHECK(g.execution_count("sum") == 18);
    CHECK(g.execution_count("collect_sum") == 1);
    return sums;
  };
  // Destroy the graph before checking for cached-entry warnings.
  auto const sums = run_graph(hierarchy);
  CHECK(sums == std::vector<unsigned int>{18});
  CHECK_FALSE(output.str().contains("Cached"));
}
