#include "phlex/core/framework_graph.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/core/resource_api.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/utilities/sleep_for.hpp"
#include "phlex/utilities/thread_counter.hpp"
#include "plugins/layer_generator.hpp"
#include "test/resources_for_testing.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <atomic>
// Provides chrono literals used below but attributed to a transitive include by include-cleaner.
#include <chrono> // IWYU pragma: keep

using namespace phlex;
using namespace phlex::detail;
using namespace phlex::test;
using namespace std::chrono_literals;

TEST_CASE("Providers require registered unlimited resources", "[graph][provider][resource]")
{
  auto g = framework_graph::with_default_driver("test");
  auto provide = [](data_cell_index const&, integer_unlimited_resource const* number) {
    return number->value;
  };
  auto register_provider = [&] {
    g.provide(provide, concurrency::unlimited)
      .index_set("job", resource<integer_unlimited_resource>{})
      .output_product("input", "");
  };
  CHECK_THROWS_WITH(register_provider(),
                    Catch::Matchers::ContainsSubstring("has not been registered"));
  g.add_unlimited_resource<integer_unlimited_resource>(17);
  register_provider();
  g.observe("read", [](int value) { CHECK(value == 17); }).input_family({});
  g.execute();
  CHECK(g.execution_count("read") == 1);
}

TEST_CASE("A bound provider reads a serialized pointer token", "[graph][provider][resource]")
{
  struct input_file {
    using token_type = input_file*;
    int value;
  };
  struct reader {
    int offset;
    int read(data_cell_index const&, input_file* file) const { return file->value + offset; }
  };

  auto g = framework_graph::with_default_driver("test");
  g.add_serialized_resource<input_file>(35);
  g.make<reader>(7)
    .provide(&reader::read, concurrency::serial)
    .index_set("job", resource<input_file>{})
    .output_product("input", "");
  g.observe("read", [](int value) { CHECK(value == 42); }).input_family({});
  g.execute();
  CHECK(g.execution_count("read") == 1);
}

TEST_CASE("Providers and observers share a serialized resource", "[graph][provider][resource]")
{
  constexpr int events = 16;
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = events});
  auto g = framework_graph::without_driver("test");
  g.add_driver(gen);
  g.add_serialized_resource<custom_token_resource>();
  g.add_unlimited_resource<integer_unlimited_resource>(7);

  thread_counter::counter_type active{};
  auto use_token = [&active](int token) {
    thread_counter const guard{active};
    spin_for(1ms);
    return token;
  };
  auto provide =
    [&use_token](data_cell_index const&, int token, integer_unlimited_resource const* offset) {
      return use_token(token) + offset->value;
    };
  auto add_provider = [&](char const* creator) {
    return g.provide(provide, concurrency::unlimited)
      .index_set("event", resource<custom_token_resource>{}, resource<integer_unlimited_resource>{})
      .output_product(creator, "");
  };
  auto const first = add_provider("first");
  auto const second = add_provider("second");
  std::atomic<int> verified{};
  g.observe(
     "verify",
     [&use_token, &verified](int a, int b, int token) {
       if (use_token(token) == 42 && a == 49 && b == 49) {
         ++verified;
       }
     },
     concurrency::unlimited)
    .input_family(product_selector{.creator = "first", .layer = "event"},
                  product_selector{.creator = "second", .layer = "event"},
                  resource<custom_token_resource>{});
  g.execute();
  CHECK(first.execution_count() == events);
  CHECK(second.execution_count() == events);
  CHECK(verified == events);
}

TEST_CASE("registering a pointer resource with the graph", "[graph][resource]")
{
  auto g = framework_graph::with_default_driver("test");
  g.add_serialized_resource<pointer_token_resource>();

  g.provide([](data_cell_index const&) { return 42; }, concurrency::unlimited)
    .index_set("job")
    .output_product("number_maker", "");

  auto counter = thread_counter::counter_type{};
  // Catch2 assertions are not thread-safe, so each observer records its
  // observation and the expectations are checked after the graph completes.
  std::atomic<unsigned int> expected_numbers_seen{};
  auto verify_number = [&counter, &expected_numbers_seen](int const num,
                                                          pointer_token_resource const*) {
    // Both observers share one resource token and must not run concurrently.
    thread_counter const throw_if_more_than_one_thread{counter};
    if (num == 42) {
      ++expected_numbers_seen;
    }
    spin_for(1ms);
  };

  product_selector const number_selector{.creator = "number_maker", .layer = "job"};
  g.observe("verify1", verify_number, concurrency::unlimited)
    .input_family(number_selector, resource<pointer_token_resource>{});
  g.observe("verify2", verify_number, concurrency::unlimited)
    .input_family(number_selector, resource<pointer_token_resource>{});

  g.execute();

  CHECK(g.execution_count("verify1") == 1);
  CHECK(g.execution_count("verify2") == 1);
  // One observation per observer, each of the expected number.
  CHECK(expected_numbers_seen == 2u);
}
