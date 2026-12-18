#include "phlex/core/framework_graph.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "plugins/layer_generator.hpp"

#include <catch2/catch_test_macros.hpp>

using namespace phlex;
using namespace oneapi::tbb;

namespace {
  data_cell_index provide_index(data_cell_index const& index) { return index; }

  void check_two_ids(data_cell_index const& parent_id, data_cell_index const& id)
  {
    CHECK(parent_id.depth() + 1ull == id.depth());
    CHECK(parent_id.hash() == id.parent()->hash());
  }

  void check_three_ids(data_cell_index const& grandparent_id,
                       data_cell_index const& parent_id,
                       data_cell_index const& id)
  {
    CHECK(id.depth() == 3ull);
    CHECK(parent_id.depth() == 2ull);
    CHECK(grandparent_id.depth() == 1ull);

    CHECK(grandparent_id.hash() == parent_id.parent()->hash());
    CHECK(parent_id.hash() == id.parent()->hash());
    CHECK(grandparent_id.hash() == id.parent()->parent()->hash());
  }
}

TEST_CASE("Testing families", "[data model]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("run", {.parent_layer = "job", .count = 1});
  gen->add_layer("subrun", {.parent_layer = "run", .count = 1});
  gen->add_layer("event", {.parent_layer = "subrun", .count = 1});

  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);

  // Wire up providers for each level
  auto const run_id_provider = g.provide(provide_index, concurrency::unlimited)
                                 .index_family("run")
                                 .output_product("dummy", "id");
  auto const subrun_id_provider = g.provide(provide_index, concurrency::unlimited)
                                    .index_family("subrun")
                                    .output_product("dummy", "id");
  auto const event_id_provider = g.provide(provide_index, concurrency::unlimited)
                                   .index_family("event")
                                   .output_product("dummy", "id");

  g.observe("se", check_two_ids)
    .input_family(product_selector{.creator = "dummy", .layer = "subrun", .suffix = "id"},
                  product_selector{.creator = "dummy", .layer = "event", .suffix = "id"});
  g.observe("rs", check_two_ids)
    .input_family(product_selector{.creator = "dummy", .layer = "run", .suffix = "id"},
                  product_selector{.creator = "dummy", .layer = "subrun", .suffix = "id"});
  g.observe("rse", check_three_ids)
    .input_family(product_selector{.creator = "dummy", .layer = "run", .suffix = "id"},
                  product_selector{.creator = "dummy", .layer = "subrun", .suffix = "id"},
                  product_selector{.creator = "dummy", .layer = "event", .suffix = "id"});
  g.execute();

  CHECK(g.execution_count("se") == 1ull);
  CHECK(g.execution_count("rs") == 1ull);
  CHECK(g.execution_count("rse") == 1ull);

  CHECK(run_id_provider.execution_count() == 1ull);
  CHECK(subrun_id_provider.execution_count() == 1ull);
  CHECK(event_id_provider.execution_count() == 1ull);
}
