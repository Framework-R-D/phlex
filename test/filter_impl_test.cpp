#include "phlex/core/detail/filter_impl.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/model/product_store.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <gsl/pointers>

#include <cstddef>
#include <memory>
#include <vector>

using namespace phlex::detail;

TEST_CASE("Filter values", "[filtering]")
{
  CHECK(is_complete(true_value));
  CHECK(is_complete(false_value));
  CHECK(not is_complete(0u));
}

TEST_CASE("Filter decision", "[filtering]")
{
  // This test does not exercise erasure of cached filter decisions
  decision_map decisions{2};

  SECTION("Test short-circuiting if false predicate result")
  {
    decisions.update({.msg_id = 1, .result = false});
    {
      auto const value = decisions.value(1);
      CHECK(is_complete(value));
      CHECK(to_boolean(value) == false);
    }
  }

  SECTION("Verify once a complete decision is made")
  {
    decisions.update({.msg_id = 3, .result = true});
    {
      auto const value = decisions.value(3);
      CHECK(not is_complete(value));
    }
    decisions.update({.msg_id = 3, .result = true});
    {
      auto const value = decisions.value(3);
      CHECK(is_complete(value));
      CHECK(to_boolean(value) == true);
    }
  }
}

TEST_CASE("Filter data map", "[filtering]")
{
  using namespace phlex::experimental;
  using phlex::product_selector;
  std::vector const data_products_to_cache{
    product_selector{.creator = "input", .layer = "spill", .suffix = "a"},
    product_selector{.creator = "input", .layer = "spill", .suffix = "b"}};
  data_map data{data_products_to_cache};

  // Stores with the data products "a" and "b" in the spill data layer
  auto const creator = node_name{"input"};
  auto const stage = "test_stage"_id;
  auto creator_ptr = gsl::make_not_null(&creator);
  auto stage_ptr = gsl::make_not_null(&stage);

  auto const spill_index = phlex::data_cell_index::job()->make_child("spill", 0);
  auto store_with_a = std::make_shared<product_store>(spill_index, creator_ptr, stage_ptr);
  store_with_a->add_product("input/a", 1);
  auto store_with_b = std::make_shared<product_store>(spill_index, creator_ptr, stage_ptr);
  store_with_b->add_product("input/b", 2);

  std::size_t const msg_id{1};
  CHECK(not data.is_complete(msg_id));

  data.update(msg_id, store_with_a);
  CHECK(not data.is_complete(msg_id));

  data.update(msg_id, store_with_b);
  CHECK(data.is_complete(msg_id));
}

TEST_CASE("Filter data map retains graph-resolved input ordinals", "[filtering][issue1157]")
{
  using namespace phlex::experimental;
  bool const reversed = GENERATE(false, true);
  phlex::product_selectors const inputs{
    {.creator = "input", .layer = "event", .suffix = "number", .stage = "first"_id},
    {.creator = "input", .layer = "event", .suffix = "number", .stage = "second"_id},
    {.creator = "input", .layer = "event", .suffix = "number", .stage = "second"_id}};
  data_map data{inputs};
  auto const creator = node_name{"input"};
  auto const first_stage = "first"_id;
  auto const second_stage = "second"_id;
  auto const event = phlex::data_cell_index::job()->make_child("event", 0);
  auto first = std::make_shared<product_store>(event, &creator, &first_stage);
  first->add_product("input/number", 1u);
  auto second = std::make_shared<product_store>(event, &creator, &second_stage);
  second->add_product("input/number", 2u);

  std::size_t const msg_id = 42;
  if (reversed) {
    data.update(msg_id, 1, second);
  } else {
    data.update(msg_id, 0, first);
  }
  CHECK_FALSE(data.is_complete(msg_id));
  data.update(msg_id, 2, second);
  CHECK_FALSE(data.is_complete(msg_id));
  if (reversed) {
    data.update(msg_id, 0, first);
  } else {
    data.update(msg_id, 1, second);
  }
  CHECK(data.is_complete(msg_id));
  auto const stores = data.release_data(msg_id);
  REQUIRE(stores.size() == 3);
  CHECK(stores[0] == first);
  CHECK(stores[1] == second);
  CHECK(stores[2] == second);
  CHECK_FALSE(data.is_complete(msg_id));
  CHECK(data.release_data(msg_id).empty());
}

TEST_CASE("Data map for output only", "[filtering]")
{
  using namespace phlex::experimental;

  // Exercises data_map(for_output_t) which uses the output-only product query
  data_map data{data_map::for_output};

  std::size_t const msg_id{1};
  CHECK(not data.is_complete(msg_id));

  // Output-only data maps accept any store (no product lookup required)
  auto const creator = node_name{"output_only"};
  auto const stage = "test_stage"_id;
  auto store = product_store::base(gsl::make_not_null(&creator), gsl::make_not_null(&stage));

  data.update(msg_id, store);
  CHECK(data.is_complete(msg_id));

  auto result = data.release_data(msg_id);
  CHECK(result.size() == 1);
  CHECK(not data.is_complete(msg_id));
}
