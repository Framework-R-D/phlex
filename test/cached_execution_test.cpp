// =======================================================================================
// This test executes the following graph
//
//    Index Router
//      |  |  |
//     A1  |  |
//      |\ |  |
//      | \|  |
//     A2 B1  |
//      |\ |\ |
//      | \| \|
//     A3 B2  C
//
// where A1, A2, and A3 are transforms that execute at the "run" layer; B1 and B2 are
// transforms that execute at the "subrun" layer; and C is a transform that executes at
// the event layer.
//
// This test verifies that for each "run", "subrun", and "event", the corresponding
// transforms execute only once.  This test assumes:
//
//  1 run
//    2 subruns per run
//      5 events per subrun
//
// Note that B1 and B2 rely on the output from A1 and A2; and C relies on the output from
// B1.  However, because the A transforms execute at a different cadence than the B
// transforms (and similar for C), the B transforms must use "cached" data from the A
// transforms.
// =======================================================================================

#include "phlex/core/framework_graph.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "plugins/layer_generator.hpp"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>

using namespace phlex;

namespace {
  // Provider functions
  int provide_number(data_cell_index const& index) { return 2 * static_cast<int>(index.number()); }
  int provide_another(data_cell_index const& index) { return 3 * static_cast<int>(index.number()); }
  int provide_still(data_cell_index const& index) { return 4 * static_cast<int>(index.number()); }

  int call_one(int) noexcept { return 1; }
  int call_two(int, int) noexcept { return 2; }
}

TEST_CASE("Cached function calls", "[data model]")
{
  constexpr unsigned int n_runs{1};
  constexpr unsigned int n_subruns{2u};
  constexpr unsigned int n_events{5000u};

  auto gen = experimental::layer_generator::make();
  gen->add_layer("run", {.parent_layer = "job", .count = n_runs});
  gen->add_layer("subrun", {.parent_layer = "run", .count = n_subruns});
  gen->add_layer("event", {.parent_layer = "subrun", .count = n_events});

  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);

  // Register providers
  auto const number_provider = g.provide(provide_number, concurrency::unlimited)
                                 .index_family("run")
                                 .output_product("input", "number");
  auto const another_provider = g.provide(provide_another, concurrency::unlimited)
                                  .index_family("subrun")
                                  .output_product("input", "another");
  auto const still_provider = g.provide(provide_still, concurrency::unlimited)
                                .index_family("event")
                                .output_product("input", "still");

  g.transform("A1", call_one, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "run", .suffix = "number"})
    .output_product_suffixes("one");
  g.transform("A2", call_one, concurrency::unlimited)
    .input_family(product_selector{.creator = "A1", .layer = "run", .suffix = "one"})
    .output_product_suffixes("used_one");
  g.transform("A3", call_one, concurrency::unlimited)
    .input_family(product_selector{.creator = "A2", .layer = "run", .suffix = "used_one"})
    .output_product_suffixes("done_one");

  g.transform("B1", call_two, concurrency::unlimited)
    .input_family(product_selector{.creator = "A1", .layer = "run", .suffix = "one"},
                  product_selector{.creator = "input", .layer = "subrun", .suffix = "another"})
    .output_product_suffixes("two");
  g.transform("B2", call_two, concurrency::unlimited)
    .input_family(product_selector{.creator = "A2", .layer = "run", .suffix = "used_one"},
                  product_selector{.creator = "B1", .layer = "subrun", .suffix = "two"})
    .output_product_suffixes("used_two");

  g.transform("C", call_two, concurrency::unlimited)
    .input_family(product_selector{.creator = "B2", .layer = "subrun", .suffix = "used_two"},
                  product_selector{.creator = "input", .layer = "event", .suffix = "still"})
    .output_product_suffixes("three");

  g.execute();

  CHECK(number_provider.execution_count() == n_runs);
  CHECK(g.execution_count("A1") == n_runs);
  CHECK(g.execution_count("A2") == n_runs);
  CHECK(g.execution_count("A3") == n_runs);

  CHECK(another_provider.execution_count() == std::size_t{n_runs} * n_subruns);
  CHECK(g.execution_count("B1") == std::size_t{n_runs} * n_subruns);
  CHECK(g.execution_count("B2") == std::size_t{n_runs} * n_subruns);

  CHECK(still_provider.execution_count() == std::size_t{n_runs} * n_subruns * n_events);
  CHECK(g.execution_count("C") == std::size_t{n_runs} * n_subruns * n_events);
}
