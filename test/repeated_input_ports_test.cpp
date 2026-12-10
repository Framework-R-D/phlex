#include "phlex/core/framework_graph.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/handle.hpp"
#include "plugins/layer_generator.hpp"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <tuple>

using namespace phlex;

TEST_CASE("Repeated input selectors reach each transform port", "[repeated_inputs]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 4, .start_at = 1});
  auto g = detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);

  std::atomic<unsigned int> mismatches{0};
  std::atomic<unsigned int> total{0};
  g.provide(
     "provide_number",
     [](data_cell_index const& index) { return static_cast<unsigned int>(index.number()); },
     concurrency::unlimited)
    .output_product("input", "number", "event");
  auto const number = product_selector{.creator = "input", .layer = "event", .suffix = "number"};
  g.transform(
     "twice",
     [&mismatches](handle<unsigned int> first, handle<unsigned int> second) {
       if (first != second) {
         ++mismatches;
       }
       return *first + *second;
     },
     concurrency::unlimited)
    .input_family(number, number)
    .output_product_suffixes("sum");
  g.observe(
     "collect", [&total](unsigned int sum) { total += sum; }, concurrency::unlimited)
    .input_family({.creator = "twice", .layer = "event", .suffix = "sum"});

  g.execute();

  CHECK(mismatches == 0);
  CHECK(total == 20);
  CHECK(g.execution_count("provide_number") == 4);
  CHECK(g.execution_count("twice") == 4);
  CHECK(g.execution_count("collect") == 4);
}

TEST_CASE("Repeated ancestor selectors reach their distinct join participants", "[repeated_inputs]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 4, .start_at = 1});
  auto g = detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);

  std::atomic<unsigned int> mismatches{0};
  std::atomic<unsigned int> total{0};
  g.provide(
     "provide_parent", [](data_cell_index const&) { return 100u; }, concurrency::unlimited)
    .output_product("parent", "number", "job");
  g.provide(
     "provide_number",
     [](data_cell_index const& index) { return static_cast<unsigned int>(index.number()); },
     concurrency::unlimited)
    .output_product("input", "number", "event");
  auto const parent = product_selector{.creator = "parent", .layer = "job", .suffix = "number"};
  g.transform(
     "combine",
     [&mismatches](handle<unsigned int> first, handle<unsigned int> second, unsigned int number) {
       if (first != second || first.layer() != "job") {
         ++mismatches;
       }
       return *first + *second + number;
     },
     concurrency::unlimited)
    .input_family(
      parent, parent, product_selector{.creator = "input", .layer = "event", .suffix = "number"})
    .output_product_suffixes("sum");
  g.observe(
     "collect", [&total](unsigned int sum) { total += sum; }, concurrency::unlimited)
    .input_family({.creator = "combine", .layer = "event", .suffix = "sum"});

  g.execute();

  CHECK(mismatches == 0);
  CHECK(total == 810);
  CHECK(g.execution_count("provide_parent") == 1);
  CHECK(g.execution_count("combine") == 4);
  CHECK(g.execution_count("collect") == 4);
}

TEST_CASE("Filtered consumers receive every repeated input", "[repeated_inputs][filtering]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 4, .start_at = 1});
  auto g = detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);

  std::atomic<unsigned int> mismatches{0};
  std::atomic<unsigned int> total{0};
  g.provide(
     "provide_number",
     [](data_cell_index const& index) { return static_cast<unsigned int>(index.number()); },
     concurrency::unlimited)
    .output_product("input", "number", "event");
  auto const number = product_selector{.creator = "input", .layer = "event", .suffix = "number"};
  g.predicate(
     "is_even", [](unsigned int value) { return value % 2u == 0; }, concurrency::unlimited)
    .input_family(number);
  g.observe(
     "collect",
     [&mismatches, &total](handle<unsigned int> first, handle<unsigned int> second) {
       if (first != second || *first % 2u != 0) {
         ++mismatches;
       }
       total += *first + *second;
     },
     concurrency::unlimited)
    .input_family(number, number)
    .experimental_when("is_even");

  g.execute();

  CHECK(mismatches == 0);
  CHECK(total == 12);
  CHECK(g.execution_count("is_even") == 4);
  CHECK(g.execution_count("collect") == 2);
}

TEST_CASE("Filtered consumers receive distinct products from one sender once",
          "[repeated_inputs][filtering]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 4, .start_at = 1});
  auto g = detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);

  std::atomic<unsigned int> total{0};
  g.provide(
     "provide_number",
     [](data_cell_index const& index) { return static_cast<unsigned int>(index.number()); },
     concurrency::unlimited)
    .output_product("input", "number", "event");
  auto const number = product_selector{.creator = "input", .layer = "event", .suffix = "number"};
  g.transform(
     "pair",
     [](unsigned int value) { return std::tuple{value, value * 10u}; },
     concurrency::unlimited)
    .input_family(number)
    .output_product_suffixes("first", "second");
  auto const first = product_selector{.creator = "pair", .layer = "event", .suffix = "first"};
  auto const second = product_selector{.creator = "pair", .layer = "event", .suffix = "second"};
  g.predicate(
     "is_even", [](unsigned int value) { return value % 2u == 0; }, concurrency::unlimited)
    .input_family(first);
  g.observe(
     "collect",
     [&total](unsigned int left, unsigned int right) { total += left + right; },
     concurrency::unlimited)
    .input_family(first, second)
    .experimental_when("is_even");

  g.execute();

  CHECK(total == 66);
  CHECK(g.execution_count("pair") == 4);
  CHECK(g.execution_count("is_even") == 4);
  CHECK(g.execution_count("collect") == 2);
}

TEST_CASE("Predicates receive every repeated input", "[repeated_inputs][filtering]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 4, .start_at = 1});
  auto g = detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);

  std::atomic<unsigned int> total{0};
  g.provide(
     "provide_number",
     [](data_cell_index const& index) { return static_cast<unsigned int>(index.number()); },
     concurrency::unlimited)
    .output_product("input", "number", "event");
  auto const number = product_selector{.creator = "input", .layer = "event", .suffix = "number"};
  g.predicate(
     "is_even",
     [](unsigned int first, unsigned int second) { return first == second && first % 2u == 0; },
     concurrency::unlimited)
    .input_family(number, number);
  g.observe(
     "collect", [&total](unsigned int value) { total += value; }, concurrency::unlimited)
    .input_family(number)
    .experimental_when("is_even");

  g.execute();

  CHECK(total == 6);
  CHECK(g.execution_count("is_even") == 4);
  CHECK(g.execution_count("collect") == 2);
}
