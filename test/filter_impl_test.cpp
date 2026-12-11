#include "phlex/core/consumer.hpp"
#include "phlex/core/detail/filter_impl.hpp"
#include "phlex/core/filter.hpp"
#include "phlex/core/join_registration.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/model/product_store.hpp"
#include "phlex/model/type_id.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <gsl/pointers>

#include <array>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <utility>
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

TEST_CASE("Filter slots retain declared stages and repeated selectors", "[filtering]")
{
  using namespace phlex::experimental;
  using phlex::product_selector;
  auto const creator = node_name{"input"};
  auto const left_stage = "left_stage"_id;
  auto const right_stage = "right_stage"_id;
  auto const spill = phlex::data_cell_index::job()->make_child("spill", 0);
  auto const make_store =
    [&](phlex::data_cell_index_ptr index, identifier const& stage, auto value) {
      auto store = std::make_shared<product_store>(
        index, gsl::make_not_null(&creator), gsl::make_not_null(&stage));
      store->add_product({creator, "value", make_type_id<decltype(value)>()}, value);
      return store;
    };
  auto const left = make_store(spill, left_stage, 11);
  auto const right = make_store(spill, right_stage, 22);

  // Both the selector list and the pipeline-stage argument expire before updates.
  auto data = [&] {
    product_selector const left_query{.creator = "input",
                                      .layer = "spill",
                                      .suffix = "value",
                                      .stage = left_stage,
                                      .type = make_type_id<int>()};
    auto current_query = left_query;
    current_query.stage = "CURRENT"_id;
    auto right_query = left_query;
    right_query.stage = right_stage;
    return std::make_unique<data_map>(
      phlex::product_selectors{left_query, current_query, left_query, right_query},
      "right_stage"_id);
  }();

  std::size_t const msg_id{1};
  data->update(msg_id, make_store(spill->make_child("apa", 0), left_stage, 33));
  data->update(msg_id, make_store(spill, left_stage, 44.0));
  CHECK(not data->is_complete(msg_id));
  auto const left_first = GENERATE(false, true);
  data->update(msg_id, left_first ? left : right);
  CHECK(not data->is_complete(msg_id));
  data->update(msg_id, left_first ? right : left);
  CHECK(data->is_complete(msg_id));
  std::vector<product_store_const_ptr> const expected{left, right, left, right};
  CHECK(data->release_data(msg_id) == expected);
  CHECK(data->release_data(msg_id).empty());
}

TEST_CASE("Filter data map fills only the incoming edge ordinal", "[filtering]")
{
  using namespace phlex::experimental;
  using phlex::product_selector;
  auto const creator = node_name{"input"};
  auto const current_stage = "current"_id;
  auto const old_stage = "old"_id;
  auto const spill = phlex::data_cell_index::job()->make_child("spill", 0);
  auto const make_store =
    [&](phlex::data_cell_index_ptr index, identifier const& stage, auto value) {
      auto store = std::make_shared<product_store>(
        index, gsl::make_not_null(&creator), gsl::make_not_null(&stage));
      store->add_product({creator, "value", make_type_id<decltype(value)>()}, value);
      return store;
    };
  auto const current = make_store(spill, current_stage, 11);
  auto const old = make_store(spill, old_stage, 22);
  product_selector const left_query{
    .creator = "input", .layer = "spill", .suffix = "value", .type = make_type_id<int>()};
  auto right_query = left_query;
  auto const repeated_queries = GENERATE(false, true);
  if (not repeated_queries) {
    right_query.stage = old_stage;
  }
  data_map data{phlex::product_selectors{left_query, right_query}, current_stage};
  std::size_t const msg_id{1};

  data.update(msg_id, make_store(spill->make_child("apa", 0), old_stage, 33), 1);
  data.update(msg_id, make_store(spill, old_stage, 44.0), 1);
  if (not repeated_queries) {
    data.update(msg_id, current, 1);
  }
  CHECK(not data.is_complete(msg_id));
  auto const rejected = data.release_data(msg_id);
  REQUIRE(rejected.size() == 2);
  CHECK(not rejected[0]);
  CHECK(not rejected[1]);

  auto const old_first = GENERATE(false, true);
  data.update(msg_id, old_first ? old : current, old_first ? 1 : 0);
  CHECK(not data.is_complete(msg_id));
  data.update(msg_id, old_first ? current : old, old_first ? 0 : 1);
  CHECK(data.is_complete(msg_id));
  std::vector<product_store_const_ptr> const expected{current, old};
  CHECK(data.release_data(msg_id) == expected);
  CHECK(not data.is_complete(msg_id));
}

TEST_CASE("Filter data map rejects invalid ordinal metadata before caching", "[filtering]")
{
  using namespace phlex::experimental;
  auto const creator = node_name{"input"};
  auto const stage = "current"_id;
  auto store = product_store::base(gsl::make_not_null(&creator), gsl::make_not_null(&stage));
  message const msg{.store = store, .id = 1, .input_ordinal = 1};
  data_map data{data_map::for_output};
  CHECK_THROWS_AS(data.update(msg.id, msg.store, msg.input_ordinal), std::out_of_range);
  CHECK(not data.is_complete(msg.id));
  CHECK(data.release_data(msg.id).empty());
  data.update(msg.id, msg.store, 0);
  CHECK(data.is_complete(msg.id));
  data_map inputs{phlex::product_selectors{{.creator = "input"}}};
  CHECK_THROWS_AS(inputs.update(msg.id, msg.store, msg.input_ordinal), std::out_of_range);
  CHECK(inputs.release_data(msg.id).empty());
}

TEST_CASE("Filter adapters preserve distinct input slots and clear downstream ordinals",
          "[filtering]")
{
  using namespace phlex::experimental;
  class filtered_consumer : public consumer {
  public:
    filtered_consumer(tbb::flow::graph& graph, phlex::product_selectors inputs) :
      consumer{"sink", {"predicate"}, std::move(inputs), graph, require_layers::multi_input_only},
      received_left{graph},
      received_right{graph}
    {
    }
    std::size_t num_calls() const override { return 0; }
    tbb::flow::queue_node<message> received_left;
    tbb::flow::queue_node<message> received_right;

  private:
    tbb::flow::receiver<message>& port_for(phlex::product_selector const&) override
    {
      return received_left;
    }
    tbb::flow::receiver<message>& port_for_ordinal(std::size_t input_ordinal) override
    {
      return input_ordinal == 0 ? received_left : received_right;
    }
    join_registration index_ports_for() override { return {}; }
  };

  auto const creator = node_name{"input"};
  auto const current_stage = "current"_id;
  auto const old_stage = "old"_id;
  auto const spill = phlex::data_cell_index::job()->make_child("spill", 0);
  auto const make_store = [&](identifier const& stage, int value) {
    auto store = std::make_shared<product_store>(
      spill, gsl::make_not_null(&creator), gsl::make_not_null(&stage));
    store->add_product({creator, "value", make_type_id<int>()}, value);
    return store;
  };
  auto const current = make_store(current_stage, 11);
  auto const old = make_store(old_stage, 22);
  phlex::product_selector const left_query{
    .creator = "input", .layer = "spill", .suffix = "value", .type = make_type_id<int>()};
  auto right_query = left_query;
  auto const repeated_queries = GENERATE(false, true);
  if (not repeated_queries) {
    right_query.stage = old_stage;
  }
  tbb::flow::graph graph;
  filtered_consumer sink{graph, {left_query, right_query}};
  filter node{graph, sink, current_stage};
  CHECK(&node.data_port(0) != &node.data_port(1));
  CHECK_THROWS_AS(node.data_port(2), std::out_of_range);
  std::size_t const msg_id{1};
  auto const decision_first = GENERATE(false, true);
  if (decision_first) {
    REQUIRE(node.predicate_port().try_put({.msg_id = msg_id, .result = true}));
    graph.wait_for_all();
  }
  auto const old_first = GENERATE(false, true);
  REQUIRE(node.data_port(old_first ? 1 : 0)
            .try_put({.store = old_first ? old : current, .id = msg_id, .input_ordinal = 99}));
  graph.wait_for_all();
  message received;
  CHECK(not sink.received_left.try_get(received));
  CHECK(not sink.received_right.try_get(received));
  REQUIRE(
    node.data_port(old_first ? 0 : 1).try_put({.store = old_first ? current : old, .id = msg_id}));
  graph.wait_for_all();
  if (not decision_first) {
    REQUIRE(node.predicate_port().try_put({.msg_id = msg_id, .result = true}));
    graph.wait_for_all();
  }
  REQUIRE(sink.received_left.try_get(received));
  CHECK(received.store == current);
  CHECK(received.id == msg_id);
  CHECK(not received.input_ordinal);
  CHECK(not sink.received_left.try_get(received));
  REQUIRE(sink.received_right.try_get(received));
  CHECK(received.store == old);
  CHECK(received.id == msg_id);
  CHECK(not received.input_ordinal);
  CHECK(not sink.received_right.try_get(received));
}

TEST_CASE("Registered filter collectors isolate graph-assigned input slots",
          "[filtering][issue1157]")
{
  using namespace phlex::experimental;
  using queue = tbb::flow::queue_node<message>;
  class registered_consumer : public consumer {
  public:
    registered_consumer(tbb::flow::graph& graph, phlex::product_selectors inputs) :
      consumer{"sink", {"predicate"}, std::move(inputs), graph, require_layers::multi_input_only},
      received{queue{graph}, queue{graph}, queue{graph}, queue{graph}}
    {
    }
    std::size_t num_calls() const override { return 0; }
    std::array<queue, 4> received;

  private:
    tbb::flow::receiver<message>& port_for(phlex::product_selector const&) override
    {
      throw std::logic_error{"Expected registered invocation ports"};
    }
    join_registration index_ports_for() override
    {
      join_registration registration;
      for (auto& port : received) {
        registration.inputs.push_back({.data_port = &port, .invocation_port = &port});
      }
      return registration;
    }
  };

  auto const creator = node_name{"input"};
  auto const current_stage = "test_stage"_id;
  auto const old_stage = "old_stage"_id;
  auto const event = phlex::data_cell_index::job()->make_child("event", 0);
  auto const make_store = [&](identifier const& stage, unsigned int value) {
    auto store = std::make_shared<product_store>(event, &creator, &stage);
    store->add_product("input/number", value);
    return store;
  };
  auto const current = make_store(current_stage, 1u);
  auto const old = make_store(old_stage, 2u);
  phlex::product_selector const current_query{
    .creator = "input", .layer = "event", .suffix = "number", .stage = "CURRENT"_id};
  auto old_query = current_query;
  old_query.stage = old_stage;
  auto explicit_current_query = current_query;
  explicit_current_query.stage = current_stage;

  tbb::flow::graph graph;
  registered_consumer sink{graph, {current_query, old_query, old_query, explicit_current_query}};
  filter node{graph, sink, current_stage};
  std::array const expected{current, old, old, current};
  std::size_t const msg_id{42};
  auto const predicate_first = GENERATE(false, true);
  auto const old_first = GENERATE(false, true);
  CAPTURE(predicate_first, old_first);
  auto const send_predicate = [&] {
    REQUIRE(node.predicate_port().try_put({.msg_id = msg_id, .result = true}));
    graph.wait_for_all();
  };
  auto const check_no_forwarding = [&] {
    message received;
    for (auto& port : sink.received) {
      CHECK_FALSE(port.try_get(received));
    }
  };

  if (predicate_first) {
    send_predicate();
    check_no_forwarding();
  }
  // Each stage supplies two slots, but a single edge delivery must not fill both.
  std::array<std::size_t, 4> const order =
    old_first ? std::array<std::size_t, 4>{1, 0, 2, 3} : std::array<std::size_t, 4>{0, 1, 3, 2};
  for (auto const ordinal : order) {
    CAPTURE(ordinal);
    REQUIRE(node.data_port(ordinal).try_put(
      {.store = expected[ordinal], .id = msg_id, .input_ordinal = 99}));
    graph.wait_for_all();
    if (not predicate_first or ordinal != order.back()) {
      check_no_forwarding();
    }
  }
  if (not predicate_first) {
    send_predicate();
  }

  for (std::size_t ordinal = 0; ordinal != expected.size(); ++ordinal) {
    CAPTURE(ordinal);
    message received;
    auto& port = sink.received[ordinal];
    REQUIRE(port.try_get(received));
    CHECK(received.store == expected[ordinal]);
    CHECK(received.id == msg_id);
    CHECK_FALSE(received.input_ordinal.has_value());
    CHECK_FALSE(port.try_get(received));
  }
}

TEST_CASE("False filter decisions release inputs and remain terminal", "[filtering]")
{
  using namespace phlex::experimental;
  class filtered_consumer : public consumer {
  public:
    explicit filtered_consumer(tbb::flow::graph& graph) :
      consumer{"sink",
               {"predicate"},
               {{.creator = "input", .layer = "spill", .suffix = "value"}},
               graph,
               require_layers::multi_input_only},
      received{graph}
    {
    }
    std::size_t num_calls() const override { return 0; }
    tbb::flow::queue_node<message> received;

  private:
    tbb::flow::receiver<message>& port_for(phlex::product_selector const&) override
    {
      return received;
    }
    join_registration index_ports_for() override { return {}; }
  };

  auto const creator = node_name{"input"};
  auto const stage = "test_stage"_id;
  tbb::flow::graph graph;
  filtered_consumer sink{graph};
  filter node{graph, sink};
  auto const ordinal_input = GENERATE(false, true);
  auto& data_input = ordinal_input ? node.data_port(0) : node.data_port();
  auto const make_store = [&] {
    auto store =
      std::make_shared<product_store>(phlex::data_cell_index::job()->make_child("spill", 0),
                                      gsl::make_not_null(&creator),
                                      gsl::make_not_null(&stage));
    store->add_product("input/value", 1);
    return store;
  };
  std::size_t const msg_id{1};
  auto const decision_first = GENERATE(false, true);
  if (decision_first) {
    REQUIRE(node.predicate_port().try_put({.msg_id = msg_id, .result = false}));
    graph.wait_for_all();
  }
  auto store = make_store();
  std::weak_ptr<product_store> const cached = store;
  REQUIRE(data_input.try_put({.store = store, .id = msg_id}));
  store.reset();
  graph.wait_for_all();
  if (not decision_first) {
    CHECK(not cached.expired());
    REQUIRE(node.predicate_port().try_put({.msg_id = msg_id, .result = false}));
    graph.wait_for_all();
  }
  CHECK(cached.expired());
  message received;
  CHECK(not sink.received.try_get(received));

  // Late data and a positive decision must not reopen the rejected invocation.
  auto next = make_store();
  std::weak_ptr<product_store> const late = next;
  REQUIRE(node.predicate_port().try_put({.msg_id = msg_id, .result = true}));
  REQUIRE(data_input.try_put({.store = next, .id = msg_id}));
  next.reset();
  graph.wait_for_all();
  CHECK(late.expired());
  CHECK(not sink.received.try_get(received));
}
