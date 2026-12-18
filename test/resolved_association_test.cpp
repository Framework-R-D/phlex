// =======================================================================================
// Bounded Gate 2 flow-graph acceptance tests for resolved_association
//
// Covers:
//   RT-1: Forwarding producer->resolved transform->resolved consumer (with/without payload)
//   RT-2: Same/ancestor resolved transforms/predicates with filtered downstream invocation
//   RT-3: Six logical params / sixteen ports / five associations with shared left target
//   RT-4: D16 structural mismatch and pre-dispatch exact-type/token rejection
//   RT-5: Valid/invalid local bindings preventing downstream publication
//   RT-6: Aliasing borrowed source/endpoint/payload and weak ownership release
// =======================================================================================

#include "phlex/core/framework_graph.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/core/reference_resolution.hpp"
#include "phlex/core/resolved_association.hpp"
#include "phlex/core/resource_api.hpp"
#include "phlex/model/association.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/handle.hpp"
#include "phlex/model/reference_token.hpp"
#include "phlex/model/type_id.hpp"
#include "plugins/layer_generator.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <atomic>
#include <cstddef>
#include <memory>
#include <tuple>
#include <utility>
#include <vector>

using namespace phlex;
using namespace phlex::experimental;
using namespace phlex::experimental::literals;
using Catch::Matchers::ContainsSubstring;

namespace {
  // Basic types for association tests
  struct wire {
    int channel;
    bool operator==(wire const&) const = default;
  };
  struct hit {
    int channel;
    double peak;
    bool operator==(hit const&) const = default;
  };
  struct track {
    int id;
    bool operator==(track const&) const = default;
  };

  using wire_hits_t = association<wire, hit, double>;
  using wire_hits_no_payload_t = association<wire, hit>;

  struct wire_copy {
    int channel;
  };

  struct check_resource {
    std::size_t expected_rows = 2;
  };
}

// RT-1: Association forwarding producer->transform->consumer
// With payload: producer creates association with payload, transform passes it through, consumer resolves
// Without payload: same but without payload data

TEST_CASE("RT-1: Association forwarding with payload through transform", "[references][RT-1]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("spill", {.parent_layer = "job", .count = 2});

  auto g = phlex::detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);

  // Producer: creates wires and association with payload
  g.provide(
     "provide_wires",
     [](data_cell_index const&) -> std::vector<wire> { return {{.channel = 10}, {.channel = 11}}; },
     concurrency::unlimited)
    .output_product("input", "wires", "spill");

  // Transform: creates hits and association with payload, forwarding from wires
  g.transform(
     "find_hits",
     [](handle<std::vector<wire>> wires) -> std::tuple<std::vector<hit>, wire_hits_t> {
       std::vector<hit> hits;
       wire_hits_t assns;
       for (std::size_t i = 0; i < wires->size(); ++i) {
         hits.push_back({.channel = (*wires)[i].channel, .peak = 10.0 + i});
         assns.add(ref_to(wires, i), local<hit>(i), 0.5 * i);
       }
       return {std::move(hits), std::move(assns)};
     },
     concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "spill", .suffix = "wires"})
    .output_product_suffixes("hits", "wire_hits");

  g.transform(
     "forward_hits",
     [](resolved_association<wire, hit, double> const& input) {
       wire_hits_t forwarded;
       for (auto const& row : input) {
         forwarded.add(
           ref<wire>::forward(row.left_token), ref<hit>::forward(row.right_token), *row.data);
       }
       return forwarded;
     },
     concurrency::serial)
    .input_family(
      resolve<wire_hits_t>({.creator = "find_hits", .layer = "spill", .suffix = "wire_hits"},
                           {.creator = "input", .layer = "spill", .suffix = "wires"},
                           {.creator = "find_hits", .layer = "spill", .suffix = "hits"}))
    .output_product_suffixes("forwarded");

  // Consumer: resolves association with payload and verifies values
  std::atomic<std::size_t> check_calls{0};
  std::atomic<double> total_payload{0};
  g.observe(
     "check_payload",
     [&](handle<std::vector<wire>> wires,
         std::vector<hit> const& hits,
         wire_hits_t const& original,
         resolved_association<wire, hit, double> const& wire_hits) {
       REQUIRE(wire_hits.size() == 2);
       REQUIRE(hits.size() == 2);
       REQUIRE(original.size() == 2);
       for (std::size_t i = 0; i < wire_hits.size(); ++i) {
         auto const& row = wire_hits.rows()[i];
         CHECK(row.left_token == original.rows()[i].left.token());
         CHECK(row.right_token == original.rows()[i].right.token());
         CHECK(row.left_token == ref_to(wires, i).token());
         CHECK(row.right_token.product.creator == node_name{"find_hits"});
         CHECK(row.right_token.product.suffix == suffix_t{"hits"});
         CHECK(row.right_token.product.stage == "test"_id);
         CHECK(row.left.get() == &(*wires)[i]);
         CHECK(row.right.get() == &hits[i]);
         CHECK(row.left->channel == 10 + static_cast<int>(i));
         CHECK(row.right->peak == 10.0 + i);
         CHECK(*row.data == 0.5 * i);
         CHECK(*row.data == original.rows()[i].data);
         total_payload.fetch_add(*row.data);
       }
       ++check_calls;
     },
     concurrency::serial)
    .input_family(
      product_selector{.creator = "input", .layer = "spill", .suffix = "wires"},
      product_selector{.creator = "find_hits", .layer = "spill", .suffix = "hits"},
      product_selector{.creator = "find_hits", .layer = "spill", .suffix = "wire_hits"},
      resolve<wire_hits_t>(
        product_selector{.creator = "forward_hits", .layer = "spill", .suffix = "forwarded"},
        product_selector{.creator = "input", .layer = "spill", .suffix = "wires"},
        product_selector{.creator = "find_hits", .layer = "spill", .suffix = "hits"}));

  g.execute();

  CHECK(check_calls == 2);
  CHECK(g.execution_count("find_hits") == 2);
  CHECK(g.execution_count("forward_hits") == 2);
  CHECK(total_payload == 1.0);
}

TEST_CASE("RT-1: Association forwarding without payload through transform", "[references][RT-1]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 3});

  auto g = phlex::detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);

  // Producer: creates collections
  g.provide(
     "provide_input",
     [](data_cell_index const&) -> std::vector<wire> {
       return {{.channel = 100}, {.channel = 101}, {.channel = 102}};
     },
     concurrency::unlimited)
    .output_product("input", "input", "event");

  // Transform: creates associations without payload
  g.transform(
     "make_assns",
     [](handle<std::vector<wire>> wires) -> std::tuple<std::vector<hit>, wire_hits_no_payload_t> {
       std::vector<hit> hits;
       wire_hits_no_payload_t assns;
       for (std::size_t i = 0; i < wires->size(); ++i) {
         hits.push_back({.channel = (*wires)[i].channel, .peak = 100.0 + i});
         assns.add(ref_to(wires, i), local<hit>(i));
       }
       return {std::move(hits), std::move(assns)};
     },
     concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "input"})
    .output_product_suffixes("hits", "wire_hits");

  g.transform(
     "forward_assns",
     [](resolved_association<wire, hit> const& input) {
       wire_hits_no_payload_t forwarded;
       for (auto const& row : input) {
         forwarded.add(ref<wire>::forward(row.left_token), ref<hit>::forward(row.right_token));
       }
       return forwarded;
     },
     concurrency::serial)
    .input_family(resolve<wire_hits_no_payload_t>(
      {.creator = "make_assns", .layer = "event", .suffix = "wire_hits"},
      {.creator = "input", .layer = "event", .suffix = "input"},
      {.creator = "make_assns", .layer = "event", .suffix = "hits"}))
    .output_product_suffixes("forwarded");

  // Consumer: resolves association without payload
  std::atomic<std::size_t> check_calls{0};
  g.observe(
     "check_no_payload",
     [&](handle<std::vector<wire>> wires,
         std::vector<hit> const& hits,
         wire_hits_no_payload_t const& original,
         resolved_association<wire, hit> const& wire_hits) {
       static_assert(!resolved_association<wire, hit>::has_payload);
       REQUIRE(wire_hits.size() == 3);
       REQUIRE(hits.size() == 3);
       REQUIRE(original.size() == 3);
       for (std::size_t i = 0; i < wire_hits.size(); ++i) {
         auto const& row = wire_hits.rows()[i];
         CHECK(row.left_token == original.rows()[i].left.token());
         CHECK(row.right_token == original.rows()[i].right.token());
         CHECK(row.left_token == ref_to(wires, i).token());
         CHECK(row.left->channel == 100 + static_cast<int>(i));
         CHECK(row.right->channel == row.left->channel);
         CHECK(row.right->peak == 100.0 + i);
         auto const related = wire_hits.rights_of(wires, i);
         REQUIRE(related.size() == 1);
         CHECK(related[0] == &hits[i]);
       }
       ++check_calls;
     },
     concurrency::serial)
    .input_family(
      product_selector{.creator = "input", .layer = "event", .suffix = "input"},
      product_selector{.creator = "make_assns", .layer = "event", .suffix = "hits"},
      product_selector{.creator = "make_assns", .layer = "event", .suffix = "wire_hits"},
      resolve<wire_hits_no_payload_t>(
        product_selector{.creator = "forward_assns", .layer = "event", .suffix = "forwarded"},
        product_selector{.creator = "input", .layer = "event", .suffix = "input"},
        product_selector{.creator = "make_assns", .layer = "event", .suffix = "hits"}));

  g.execute();

  CHECK(check_calls == 3);
  CHECK(g.execution_count("make_assns") == 3);
  CHECK(g.execution_count("forward_assns") == 3);
}

// RT-2: Same/ancestor resolved transforms with filtered downstream invocation

TEST_CASE("RT-2: Same-cell resolved transform with predicate filter", "[references][RT-2]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("spill", {.parent_layer = "job", .count = 4});

  auto g = phlex::detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);

  // Producer
  g.provide(
     "provide_wires",
     [](data_cell_index const& index) -> std::vector<wire> {
       auto const channel = 10 + 10 * static_cast<int>(index.number());
       return {{.channel = channel}, {.channel = channel + 1}};
     },
     concurrency::unlimited)
    .output_product("input", "wires", "spill");

  // Transform creates hits and association
  g.transform(
     "find_hits",
     [](handle<std::vector<wire>> wires) -> std::tuple<std::vector<hit>, wire_hits_t> {
       std::vector<hit> hits;
       wire_hits_t assns;
       for (std::size_t i = 0; i < wires->size(); ++i) {
         hits.push_back({.channel = (*wires)[i].channel, .peak = 10.0 * i});
         assns.add(ref_to(wires, i), local<hit>(i), 0.1 * i);
       }
       return {std::move(hits), std::move(assns)};
     },
     concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "spill", .suffix = "wires"})
    .output_product_suffixes("hits", "wire_hits");

  auto const input =
    resolve<wire_hits_t>({.creator = "find_hits", .layer = "spill", .suffix = "wire_hits"},
                         {.creator = "input", .layer = "spill", .suffix = "wires"},
                         {.creator = "find_hits", .layer = "spill", .suffix = "hits"});
  g.transform(
     "summarize",
     [](resolved_association<wire, hit, double> const& assns) {
       REQUIRE(assns.size() == 2);
       CHECK(assns.rows()[0].right->peak == 0.0);
       CHECK(assns.rows()[1].right->peak == 10.0);
       CHECK(*assns.rows()[1].data == 0.1);
       return assns.rows()[0].left->channel;
     },
     concurrency::serial)
    .input_family(input)
    .output_product_suffixes("channel");

  // The first two spills fail; the other two pass a decision based on resolved values.
  g.predicate(
     "high_channel",
     [](resolved_association<wire, hit, double> const& assns) {
       REQUIRE(assns.size() == 2);
       return assns.rows()[0].left->channel >= 30;
     },
     concurrency::serial)
    .input_family(input);

  // Consumer only invoked for high_channel=true
  std::atomic<std::size_t> check_calls{0};
  g.observe(
     "check_filtered",
     [&](handle<std::vector<wire>> wires,
         std::vector<hit> const& hits,
         int channel,
         resolved_association<wire, hit, double> const& wire_hits) {
       CHECK(wires->size() == 2);
       CHECK(hits.size() == 2);
       CHECK(wire_hits.size() == 2);
       CHECK(channel == (*wires)[0].channel);
       CHECK(channel >= 30);
       ++check_calls;
     },
     concurrency::serial)
    .input_family(
      product_selector{.creator = "input", .layer = "spill", .suffix = "wires"},
      product_selector{.creator = "find_hits", .layer = "spill", .suffix = "hits"},
      product_selector{.creator = "summarize", .layer = "spill", .suffix = "channel"},
      resolve<wire_hits_t>(
        product_selector{.creator = "find_hits", .layer = "spill", .suffix = "wire_hits"},
        product_selector{.creator = "input", .layer = "spill", .suffix = "wires"},
        product_selector{.creator = "find_hits", .layer = "spill", .suffix = "hits"}))
    .experimental_when("high_channel");

  g.execute();

  // Only 2 cells should pass (spill:2 and spill:3 have channel >= 20)
  CHECK(check_calls == 2);
  CHECK(g.execution_count("find_hits") == 4);
  CHECK(g.execution_count("summarize") == 4);
  CHECK(g.execution_count("high_channel") == 4);
}

TEST_CASE("RT-2: Ancestor resolved transform with multi-layer join", "[references][RT-2]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("spill", {.parent_layer = "job", .count = 2});
  gen->add_layer("apa", {.parent_layer = "spill", .count = 2});

  auto g = phlex::detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);

  // Wires produced at spill level
  g.provide(
     "provide_wires",
     [](data_cell_index const&) -> std::vector<wire> { return {{.channel = 10}, {.channel = 20}}; },
     concurrency::unlimited)
    .output_product("input", "wires", "spill");

  // Hits produced at apa level, referencing spill-level wires
  g.transform(
     "find_apa_hits",
     [](handle<std::vector<wire>> wires,
        int const marker) -> std::tuple<std::vector<hit>, wire_hits_t> {
       std::vector<hit> hits;
       wire_hits_t assns;
       for (std::size_t i = 0; i < wires->size(); ++i) {
         hits.push_back({.channel = (*wires)[i].channel, .peak = 10.0 * marker + i});
         assns.add(ref_to(wires, i), local<hit>(i), 0.25 * marker);
       }
       return {std::move(hits), std::move(assns)};
     },
     concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "spill", .suffix = "wires"},
                  product_selector{.creator = "input", .layer = "apa", .suffix = "marker"})
    .output_product_suffixes("hits", "wire_hits");

  g.provide("provide_marker", [](data_cell_index const& i) { return static_cast<int>(i.number()); })
    .output_product("input", "marker", "apa");

  auto const input =
    resolve<wire_hits_t>({.creator = "find_apa_hits", .layer = "apa", .suffix = "wire_hits"},
                         {.creator = "input", .layer = "spill", .suffix = "wires"},
                         {.creator = "find_apa_hits", .layer = "apa", .suffix = "hits"});
  g.transform(
     "summarize",
     [](resolved_association<wire, hit, double> const& assns) {
       REQUIRE(assns.size() == 2);
       return static_cast<int>(assns.rows()[0].right->peak);
     },
     concurrency::serial)
    .input_family(input)
    .output_product_suffixes("peak");
  g.predicate(
     "high_peak",
     [](resolved_association<wire, hit, double> const& assns) {
       REQUIRE(assns.size() == 2);
       return assns.rows()[0].right->peak == 10.0;
     },
     concurrency::serial)
    .input_family(input);

  // Consumer at apa level, resolving association where left target is spill
  std::atomic<std::size_t> check_calls{0};
  g.observe(
     "check_cross_cell",
     [&](handle<std::vector<wire>> wires,
         std::vector<hit> const& hits,
         int peak,
         resolved_association<wire, hit, double> const& wire_hits) {
       REQUIRE(wires->size() == 2);
       REQUIRE(hits.size() == 2);
       REQUIRE(wire_hits.size() == 2);
       CHECK((peak == 0 || peak == 10));
       // All hits should have been associated with wires from parent spill
       for (std::size_t i = 0; i < wire_hits.size(); ++i) {
         auto const& row = wire_hits.rows()[i];
         CHECK(row.left_token == ref_to(wires, i).token());
         CHECK(row.left_token.cell.depth() == 1);
         CHECK(row.right_token.cell.depth() == 2);
         CHECK(row.right_token.cell.is_ancestor_or_self_of(wires.data_cell_index()) == false);
         CHECK(row.left->channel == row.right->channel);
         CHECK(row.right->peak == peak + i);
         CHECK(*row.data == (peak == 0 ? 0.0 : 0.25));
       }
       ++check_calls;
     },
     concurrency::serial)
    .input_family(
      product_selector{.creator = "input", .layer = "spill", .suffix = "wires"},
      product_selector{.creator = "find_apa_hits", .layer = "apa", .suffix = "hits"},
      product_selector{.creator = "summarize", .layer = "apa", .suffix = "peak"},
      resolve<wire_hits_t>(
        product_selector{.creator = "find_apa_hits", .layer = "apa", .suffix = "wire_hits"},
        product_selector{.creator = "input", .layer = "spill", .suffix = "wires"},
        product_selector{.creator = "find_apa_hits", .layer = "apa", .suffix = "hits"}));

  std::atomic<std::size_t> filtered_calls{0};
  g.observe(
     "check_filtered_peak",
     [&](int peak) {
       CHECK(peak == 10);
       ++filtered_calls;
     },
     concurrency::serial)
    .input_family(product_selector{.creator = "summarize", .layer = "apa", .suffix = "peak"})
    .experimental_when("high_peak");

  g.execute();

  // 2 spills * 2 apas = 4 invocations
  CHECK(check_calls == 4);
  CHECK(filtered_calls == 2);
  CHECK(g.execution_count("find_apa_hits") == 4);
  CHECK(g.execution_count("summarize") == 4);
  CHECK(g.execution_count("high_peak") == 4);
}

// RT-3: Six logical params / sixteen ports / five associations (shared left target)

TEST_CASE("RT-3: Five associations with shared left target", "[references][RT-3]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 2});

  auto g = phlex::detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);

  // Producer creates collection A (shared left target)
  g.provide(
     "provide_a",
     [](data_cell_index const&) -> std::vector<wire> {
       return {{.channel = 100}, {.channel = 101}};
     },
     concurrency::unlimited)
    .output_product("input", "a", "event");

  // Five distinct right products and one shared left product: eleven dependencies.
  g.provide(
     "provide_b",
     [](data_cell_index const&) -> std::vector<hit> {
       return {{.channel = 200, .peak = 1.0}, {.channel = 201, .peak = 2.0}};
     },
     concurrency::unlimited)
    .output_product("input", "b", "event");

  g.provide(
     "provide_c",
     [](data_cell_index const&) -> std::vector<track> { return {{.id = 10}, {.id = 11}}; },
     concurrency::unlimited)
    .output_product("input", "c", "event");

  g.provide(
     "provide_d",
     [](data_cell_index const&) -> std::vector<int> { return {1, 2, 3}; },
     concurrency::unlimited)
    .output_product("input", "d", "event");

  g.provide(
     "provide_e",
     [](data_cell_index const&) -> std::vector<double> { return {10.0, 20.0}; },
     concurrency::unlimited)
    .output_product("input", "e", "event");

  g.provide(
     "provide_f",
     [](data_cell_index const&) -> std::vector<hit> { return {{.channel = 300, .peak = 3.0}}; },
     concurrency::unlimited)
    .output_product("input", "f", "event");

  // Transform creates five associations with shared left target (collection A)
  g.transform(
     "make_five_assns",
     [](handle<std::vector<wire>> a,
        handle<std::vector<hit>> b,
        handle<std::vector<track>> c,
        handle<std::vector<int>> d,
        handle<std::vector<double>> e,
        handle<std::vector<hit>> f) {
       wire_hits_t assn1;
       association<wire, track> assn2;
       association<wire, int> assn3;
       association<wire, double> assn4;
       wire_hits_no_payload_t assn5;

       // assn1: wire -> hit with payload
       assn1.add(ref_to(a, 0), ref<hit>::element_of(b, 0), 0.5);
       assn1.add(ref_to(a, 1), ref<hit>::element_of(b, 1), 0.6);

       // All five associations share A as their left target.
       assn2.add(ref_to(a, 0), ref_to(c, 0));
       assn2.add(ref_to(a, 1), ref_to(c, 1));

       assn3.add(ref_to(a, 0), ref_to(d, 0));
       assn3.add(ref_to(a, 1), ref_to(d, 1));

       assn4.add(ref_to(a, 0), ref_to(e, 0));
       assn4.add(ref_to(a, 1), ref_to(e, 1));

       assn5.add(ref_to(a, 0), ref_to(f, 0));

       return std::tuple{
         std::move(assn1), std::move(assn2), std::move(assn3), std::move(assn4), std::move(assn5)};
     },
     concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "a"},
                  product_selector{.creator = "input", .layer = "event", .suffix = "b"},
                  product_selector{.creator = "input", .layer = "event", .suffix = "c"},
                  product_selector{.creator = "input", .layer = "event", .suffix = "d"},
                  product_selector{.creator = "input", .layer = "event", .suffix = "e"},
                  product_selector{.creator = "input", .layer = "event", .suffix = "f"})
    .output_product_suffixes("assn1", "assn2", "assn3", "assn4", "assn5");

  // Consumer resolves all five associations with shared left target A
  using parameters = std::tuple<handle<std::vector<wire>>,
                                resolved_association<wire, hit, double> const&,
                                resolved_association<wire, track> const&,
                                resolved_association<wire, int> const&,
                                resolved_association<wire, double> const&,
                                resolved_association<wire, hit> const&>;
  static_assert(std::tuple_size_v<parameters> == 6);
  static_assert(phlex::detail::number_ports_for<parameters> == 16);
  std::atomic<std::size_t> check_calls{0};
  g.observe(
     "check_five_assns",
     [&](handle<std::vector<wire>> a,
         resolved_association<wire, hit, double> const& assn1,
         resolved_association<wire, track> const& assn2,
         resolved_association<wire, int> const& assn3,
         resolved_association<wire, double> const& assn4,
         resolved_association<wire, hit> const& assn5) {
       REQUIRE(a->size() == 2);
       REQUIRE(assn1.size() == 2);
       REQUIRE(assn2.size() == 2);
       REQUIRE(assn3.size() == 2);
       REQUIRE(assn4.size() == 2);
       REQUIRE(assn5.size() == 1);
       for (std::size_t i = 0; i < a->size(); ++i) {
         auto const token = ref_to(a, i).token();
         CHECK(assn1.rows()[i].left_token == token);
         CHECK(assn2.rows()[i].left_token == token);
         CHECK(assn3.rows()[i].left_token == token);
         CHECK(assn4.rows()[i].left_token == token);
         CHECK(assn1.rows()[i].left.get() == &(*a)[i]);
         auto const b = assn1.rights_of(a, i);
         auto const c = assn2.rights_of(a, i);
         auto const d = assn3.rights_of(a, i);
         auto const e = assn4.rights_of(a, i);
         auto const f = assn5.rights_of(a, i);
         REQUIRE(b.size() == 1);
         REQUIRE(c.size() == 1);
         REQUIRE(d.size() == 1);
         REQUIRE(e.size() == 1);
         REQUIRE(f.size() == (i == 0 ? 1 : 0));
         CHECK(b[0]->channel == 200 + static_cast<int>(i));
         CHECK(c[0]->id == 10 + static_cast<int>(i));
         CHECK(*d[0] == 1 + static_cast<int>(i));
         CHECK(*e[0] == 10.0 * (i + 1));
         CHECK(*assn1.rows()[i].data == (i == 0 ? 0.5 : 0.6));
         if (i == 0) {
           CHECK(f[0]->channel == 300);
           CHECK(assn5.rows()[0].left_token == token);
         }
       }
       ++check_calls;
     },
     concurrency::serial)
    .input_family(
      product_selector{.creator = "input", .layer = "event", .suffix = "a"},
      resolve<wire_hits_t>(
        product_selector{.creator = "make_five_assns", .layer = "event", .suffix = "assn1"},
        product_selector{.creator = "input", .layer = "event", .suffix = "a"},
        product_selector{.creator = "input", .layer = "event", .suffix = "b"}),
      resolve<association<wire, track>>(
        product_selector{.creator = "make_five_assns", .layer = "event", .suffix = "assn2"},
        product_selector{.creator = "input", .layer = "event", .suffix = "a"},
        product_selector{.creator = "input", .layer = "event", .suffix = "c"}),
      resolve<association<wire, int>>(
        product_selector{.creator = "make_five_assns", .layer = "event", .suffix = "assn3"},
        product_selector{.creator = "input", .layer = "event", .suffix = "a"},
        product_selector{.creator = "input", .layer = "event", .suffix = "d"}),
      resolve<association<wire, double>>(
        product_selector{.creator = "make_five_assns", .layer = "event", .suffix = "assn4"},
        product_selector{.creator = "input", .layer = "event", .suffix = "a"},
        product_selector{.creator = "input", .layer = "event", .suffix = "e"}),
      resolve<wire_hits_no_payload_t>(
        product_selector{.creator = "make_five_assns", .layer = "event", .suffix = "assn5"},
        product_selector{.creator = "input", .layer = "event", .suffix = "a"},
        product_selector{.creator = "input", .layer = "event", .suffix = "f"}));

  g.execute();

  CHECK(check_calls == 2);
  CHECK(g.execution_count("make_five_assns") == 2);
  CHECK(g.execution_count("check_five_assns") == 2);
}

// RT-3: Empty collections/associations

TEST_CASE("RT-3: Empty associations with repeated inputs", "[references][RT-3]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 2});

  auto g = phlex::detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);

  // Producer creates empty collections
  g.provide(
     "provide_empty",
     [](data_cell_index const&) -> std::vector<wire> { return {}; },
     concurrency::unlimited)
    .output_product("input", "empty", "event");

  // Transform creates empty association
  g.transform(
     "make_empty_assn",
     [](handle<std::vector<wire>>) -> std::tuple<std::vector<hit>, wire_hits_t> {
       return {std::vector<hit>{}, wire_hits_t{}};
     },
     concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "empty"})
    .output_product_suffixes("hits", "wire_hits");

  // Consumer with repeated inputs (same selector twice)
  std::atomic<std::size_t> check_calls{0};
  g.observe(
     "check_empty",
     [&](handle<std::vector<wire>> w1,
         handle<std::vector<wire>> w2,
         resolved_association<wire, hit, double> const& assn) {
       CHECK(w1 == w2);
       CHECK(w1->empty());
       CHECK(assn.empty());
       CHECK(assn.source().empty());
       CHECK(assn.source().fully_bound());
       CHECK(assn.rights_of(w1, 0).empty());
       ++check_calls;
     },
     concurrency::serial)
    .input_family(
      product_selector{.creator = "input", .layer = "event", .suffix = "empty"},
      product_selector{.creator = "input", .layer = "event", .suffix = "empty"},
      resolve<wire_hits_t>(
        product_selector{.creator = "make_empty_assn", .layer = "event", .suffix = "wire_hits"},
        product_selector{.creator = "input", .layer = "event", .suffix = "empty"},
        product_selector{.creator = "make_empty_assn", .layer = "event", .suffix = "hits"}));

  g.execute();

  CHECK(check_calls == 2);
}

// RT-4: Structural rejection is earlier than exact-C++-representation rejection.

TEST_CASE("RT-4: Association type mismatch rejects before consumer dispatch", "[references][RT-4]")
{
  using reverse_t = association<hit, wire, double>;
  using lookalike_t = association<wire_copy, hit, double>;
  auto const exact_mismatch = GENERATE(false, true);
  CAPTURE(exact_mismatch);
  CHECK(make_type_id<wire_hits_t>() != make_type_id<reverse_t>());
  CHECK(make_type_id<wire_hits_t>() == make_type_id<lookalike_t>());
  CHECK_FALSE(make_type_id<wire_hits_t>().exact_compare(make_type_id<lookalike_t>()));

  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 1});

  auto g = phlex::detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);

  std::atomic<std::size_t> upstream_calls{0};
  g.provide(
     "provide_wires",
     [&](data_cell_index const&) -> std::vector<wire> {
       ++upstream_calls;
       return {{.channel = 10}};
     },
     concurrency::unlimited)
    .output_product("input", "wires", "event");
  g.transform(
     "provide_assns",
     [&](handle<std::vector<wire>> wires) {
       ++upstream_calls;
       reverse_t reversed;
       reversed.add(local<hit>(0), ref_to(wires, 0), 0.5);
       lookalike_t lookalike;
       lookalike.add(ref<wire_copy>::forward(ref_to(wires, 0).token()), local<hit>(0), 0.5);
       return std::tuple{
         std::vector<hit>{{.channel = 10, .peak = 1.0}}, std::move(reversed), std::move(lookalike)};
     },
     concurrency::serial)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "wires"})
    .output_product_suffixes("hits", "reversed", "lookalike");

  std::atomic<std::size_t> invocations{0};
  g.observe(
     "check_mismatch",
     [&](resolved_association<wire, hit, double> const&) { ++invocations; },
     concurrency::serial)
    .input_family(resolve<wire_hits_t>(
      product_selector{.creator = "provide_assns",
                       .layer = "event",
                       .suffix = exact_mismatch ? "lookalike" : "reversed"},
      product_selector{.creator = "input", .layer = "event", .suffix = "wires"},
      product_selector{.creator = "provide_assns", .layer = "event", .suffix = "hits"}));

  if (exact_mismatch) {
    CHECK_THROWS_WITH(g.execute(),
                      ContainsSubstring("Cannot get product") && ContainsSubstring("lookalike"));
    CHECK(upstream_calls == 2);
    CHECK(g.execution_count("provide_assns") == 1);
  } else {
    CHECK_THROWS_WITH(g.execute(),
                      ContainsSubstring("No provider found") &&
                        ContainsSubstring("check_mismatch") && ContainsSubstring("reversed"));
    CHECK(upstream_calls == 0);
    CHECK(g.execution_count("provide_assns") == 0);
  }
  CHECK(invocations == 0);
  CHECK(g.execution_count("check_mismatch") == 0);
}

// RT-4: Invalid token prevents affected consumer dispatch

TEST_CASE("RT-4: Invalid token in association prevents dispatch", "[references][RT-4]")
{
  auto const defect = GENERATE(0, 1, 2, 3, 4);
  CAPTURE(defect);
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 1});

  auto g = phlex::detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);

  // Producer creates association with out-of-range token
  g.provide(
     "provide_wires",
     [](data_cell_index const&) -> std::vector<wire> { return {{.channel = 10}}; },
     concurrency::unlimited)
    .output_product("input", "wires", "event");

  g.transform(
     "make_bad_assn",
     [defect](handle<std::vector<wire>> wires) -> std::tuple<std::vector<hit>, wire_hits_t> {
       std::vector<hit> hits;
       wire_hits_t assns;
       hits.push_back({.channel = 20, .peak = 1.0});
       // The first row is valid; every row must pass validation before dispatch.
       assns.add(ref_to(wires, 0), local<hit>(0), 0.25);
       auto token = ref_to(wires, 0).token();
       switch (defect) {
       case 0:
         token.cell = cell_coordinate{};
         break;
       case 1:
         token.product.creator = node_name{"other"};
         break;
       case 2:
         token.product.suffix = suffix_t{"other"};
         break;
       case 3:
         token.product.stage = "other"_id;
         break;
       case 4:
         token.element = 999;
         break;
       }
       assns.add(ref<wire>::forward(std::move(token)), local<hit>(0), 0.5);
       return {std::move(hits), std::move(assns)};
     },
     concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "wires"})
    .output_product_suffixes("hits", "wire_hits");

  std::atomic<std::size_t> invocations{0};
  g.observe(
     "check_dispatch",
     [&](handle<std::vector<wire>>,
         std::vector<hit> const&,
         resolved_association<wire, hit, double> const&) { ++invocations; },
     concurrency::serial)
    .input_family(
      product_selector{.creator = "input", .layer = "event", .suffix = "wires"},
      product_selector{.creator = "make_bad_assn", .layer = "event", .suffix = "hits"},
      resolve<wire_hits_t>(
        product_selector{.creator = "make_bad_assn", .layer = "event", .suffix = "wire_hits"},
        product_selector{.creator = "input", .layer = "event", .suffix = "wires"},
        product_selector{.creator = "make_bad_assn", .layer = "event", .suffix = "hits"}));

  CHECK_THROWS_WITH(g.execute(),
                    ContainsSubstring(defect == 4 ? "out of range" : "does not point into"));
  CHECK(invocations == 0);
  CHECK(g.execution_count("make_bad_assn") == 1);
  CHECK(g.execution_count("check_dispatch") == 0);
}

// RT-5: Valid/invalid local bindings prevent downstream publication

TEST_CASE("RT-5: Invalid local binding prevents downstream publication", "[references][RT-5]")
{
  auto const defect = GENERATE(0, 1, 2, 3);
  CAPTURE(defect);
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 1});

  auto g = phlex::detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);

  // Producer with collection
  g.provide(
     "provide_data",
     [](data_cell_index const&) -> std::vector<wire> { return {{.channel = 10}, {.channel = 20}}; },
     concurrency::unlimited)
    .output_product("input", "data", "event");

  // Invalid slot, incompatible slot type, element bounds, and inferred-slot ambiguity.
  g.transform(
     "make_bad_binding",
     [defect](handle<std::vector<wire>> data) {
       std::vector<hit> hits;
       wire_hits_t assns;
       hits.push_back({.channel = (*data)[0].channel, .peak = 1.0});
       auto right = local<hit>(0, 5);
       if (defect == 1)
         right = local<hit>(0, 1);
       if (defect == 2)
         right = local<hit>(5, 0);
       if (defect == 3)
         right = local<hit>(0);
       assns.add(ref_to(data, 0), std::move(right), 0.5);
       return std::tuple{std::move(hits), std::move(assns), std::vector<hit>{}};
     },
     concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "data"})
    .output_product_suffixes("hits", "wire_hits", "other_hits");

  std::atomic<std::size_t> invocations{0};
  std::atomic<std::size_t> published_hits{0};
  g.observe("check_hits_publication", [&](std::vector<hit> const&) { ++published_hits; })
    .input_family(
      product_selector{.creator = "make_bad_binding", .layer = "event", .suffix = "hits"});
  g.observe(
     "check_local_binding",
     [&](handle<std::vector<wire>>,
         std::vector<hit> const&,
         resolved_association<wire, hit, double> const&) { ++invocations; },
     concurrency::serial)
    .input_family(
      product_selector{.creator = "input", .layer = "event", .suffix = "data"},
      product_selector{.creator = "make_bad_binding", .layer = "event", .suffix = "hits"},
      resolve<wire_hits_t>(
        product_selector{.creator = "make_bad_binding", .layer = "event", .suffix = "wire_hits"},
        product_selector{.creator = "input", .layer = "event", .suffix = "data"},
        product_selector{.creator = "make_bad_binding", .layer = "event", .suffix = "hits"}));

  CHECK_THROWS_WITH(g.execute(), ContainsSubstring("Cannot bind local"));
  CHECK(invocations == 0);
  CHECK(published_hits == 0);
  CHECK(g.execution_count("provide_data") == 1);
  CHECK(g.execution_count("check_hits_publication") == 0);
}

TEST_CASE("RT-5: Valid local binding allows downstream publication", "[references][RT-5]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 1});

  auto g = phlex::detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);

  g.provide(
     "provide_data",
     [](data_cell_index const&) -> std::vector<wire> { return {{.channel = 10}}; },
     concurrency::unlimited)
    .output_product("input", "data", "event");

  // Transform with valid local binding
  g.transform(
     "make_valid_binding",
     [](handle<std::vector<wire>> data) -> std::tuple<std::vector<hit>, wire_hits_t> {
       std::vector<hit> hits;
       wire_hits_t assns;
       hits.push_back({.channel = (*data)[0].channel, .peak = 1.0});
       assns.add(ref_to(data, 0), local<hit>(0, 0), 0.5);
       return {std::move(hits), std::move(assns)};
     },
     concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "data"})
    .output_product_suffixes("hits", "wire_hits");

  std::atomic<std::size_t> invocations{0};
  g.observe(
     "check_valid_binding",
     [&](handle<std::vector<wire>> data,
         handle<std::vector<hit>> hits,
         resolved_association<wire, hit, double> const& assn) {
       REQUIRE(assn.size() == 1);
       CHECK(assn.source().fully_bound());
       CHECK(assn.rows()[0].left_token == ref_to(data, 0).token());
       CHECK(assn.rows()[0].right_token == ref_to(hits, 0).token());
       CHECK(assn.rows()[0].left->channel == 10);
       CHECK(assn.rows()[0].right->channel == 10);
       CHECK(*assn.rows()[0].data == 0.5);
       ++invocations;
     },
     concurrency::serial)
    .input_family(
      product_selector{.creator = "input", .layer = "event", .suffix = "data"},
      product_selector{.creator = "make_valid_binding", .layer = "event", .suffix = "hits"},
      resolve<wire_hits_t>(
        product_selector{.creator = "make_valid_binding", .layer = "event", .suffix = "wire_hits"},
        product_selector{.creator = "input", .layer = "event", .suffix = "data"},
        product_selector{.creator = "make_valid_binding", .layer = "event", .suffix = "hits"}));

  g.execute();

  CHECK(invocations == 1);
  CHECK(g.execution_count("make_valid_binding") == 1);
}

// RT-6: Aliasing borrowed source/endpoint/payload and weak ownership release

TEST_CASE("RT-6: Aliasing within invocation", "[references][RT-6]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 2});

  auto g = phlex::detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);
  g.add_unlimited_resource<check_resource>();

  // Producer creates collection
  g.provide(
     "provide_source",
     [](data_cell_index const&) -> std::vector<wire> { return {{.channel = 10}, {.channel = 20}}; },
     concurrency::unlimited)
    .output_product("input", "source", "event");

  // Transform creates association referencing same collection multiple times
  g.transform(
     "make_aliasing",
     [](handle<std::vector<wire>> source) -> std::tuple<std::vector<hit>, wire_hits_t> {
       std::vector<hit> hits;
       wire_hits_t assns;
       // Both rows reference the same wire (aliasing)
       hits.push_back({.channel = (*source)[0].channel, .peak = 1.0});
       hits.push_back({.channel = (*source)[0].channel, .peak = 2.0});
       assns.add(ref_to(source, 0), local<hit>(0), 0.1);
       assns.add(ref_to(source, 0), local<hit>(1), 0.2);
       return {std::move(hits), std::move(assns)};
     },
     concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "source"})
    .output_product_suffixes("hits", "wire_hits");

  // Consumer verifies aliasing
  std::atomic<std::size_t> check_calls{0};
  std::vector<element_token> copied_tokens;
  g.observe(
     "check_aliasing",
     [&](handle<std::vector<wire>> source,
         std::vector<hit> const& hits,
         wire_hits_t const& original,
         resolved_association<wire, hit, double> const& wire_hits,
         check_resource const* resource) {
       REQUIRE(resource != nullptr);
       REQUIRE(source->size() == 2);
       REQUIRE(hits.size() == 2);
       REQUIRE(wire_hits.size() == resource->expected_rows);
       REQUIRE(original.size() == 2);
       CHECK(std::addressof(wire_hits.source()) == std::addressof(original));
       for (std::size_t i = 0; i < wire_hits.size(); ++i) {
         auto const& row = wire_hits.rows()[i];
         CHECK(row.left.get() == &(*source)[0]);
         CHECK(row.right.get() == &hits[i]);
         CHECK(row.data.get() == std::addressof(original.rows()[i].data));
         CHECK(*row.data == (i == 0 ? 0.1 : 0.2));
         CHECK(row.right->peak == 1.0 + i);
         copied_tokens.push_back(row.right_token);
       }
       auto const rights = wire_hits.rights_of(source, 0);
       REQUIRE(rights.size() == 2);
       CHECK(rights[0] == &hits[0]);
       CHECK(rights[1] == &hits[1]);
       CHECK(wire_hits.rights_of(source, 1).empty());
       ++check_calls;
     },
     concurrency::serial)
    .input_family(
      product_selector{.creator = "input", .layer = "event", .suffix = "source"},
      product_selector{.creator = "make_aliasing", .layer = "event", .suffix = "hits"},
      product_selector{.creator = "make_aliasing", .layer = "event", .suffix = "wire_hits"},
      resolve<wire_hits_t>(
        product_selector{.creator = "make_aliasing", .layer = "event", .suffix = "wire_hits"},
        product_selector{.creator = "input", .layer = "event", .suffix = "source"},
        product_selector{.creator = "make_aliasing", .layer = "event", .suffix = "hits"}),
      phlex::resource<check_resource>{});

  g.execute();

  CHECK(check_calls == 2);
  REQUIRE(copied_tokens.size() == 4);
  CHECK(copied_tokens[0].product.creator == node_name{"make_aliasing"});
}

TEST_CASE("RT-6: Borrowed payload release after graph invocations", "[references][RT-6]")
{
  using lifetime_association_t = association<wire, hit, std::shared_ptr<int>>;
  std::weak_ptr<int> lifetime;
  int owned_value = 0;
  std::vector<element_token> owned_tokens;
  std::atomic<std::size_t> check_calls{0};
  {
    auto gen = experimental::layer_generator::make();
    gen->add_layer("event", {.parent_layer = "job", .count = 1});
    auto g = phlex::detail::framework_graph::without_driver("test", 1);
    g.add_driver(gen);
    g.provide("provide_data",
              [](data_cell_index const&) -> std::vector<wire> { return {{.channel = 100}}; })
      .output_product("input", "data", "event");
    g.transform("make_assn",
                [&](handle<std::vector<wire>> data) {
                  auto owner = std::make_shared<int>(42);
                  lifetime = owner;
                  lifetime_association_t assns;
                  assns.add(ref_to(data, 0), local<hit>(0), std::move(owner));
                  return std::tuple{std::vector<hit>{{.channel = 100, .peak = 1.0}},
                                    std::move(assns)};
                })
      .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "data"})
      .output_product_suffixes("hits", "wire_hits");
    g.observe("check_pointers",
              [&](handle<std::vector<wire>> data,
                  std::vector<hit> const& hits,
                  resolved_association<wire, hit, std::shared_ptr<int>> const& assns) {
                REQUIRE(assns.size() == 1);
                REQUIRE(hits.size() == 1);
                CHECK_FALSE(lifetime.expired());
                auto const& row = assns.rows()[0];
                CHECK(row.left.get() == &(*data)[0]);
                CHECK(row.right.get() == &hits[0]);
                CHECK(row.data.get() == std::addressof(assns.source().rows()[0].data));
                owned_value = **row.data;
                owned_tokens.push_back(row.right_token);
                ++check_calls;
              })
      .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "data"},
                    product_selector{.creator = "make_assn", .layer = "event", .suffix = "hits"},
                    resolve<lifetime_association_t>(
                      {.creator = "make_assn", .layer = "event", .suffix = "wire_hits"},
                      {.creator = "input", .layer = "event", .suffix = "data"},
                      {.creator = "make_assn", .layer = "event", .suffix = "hits"}));
    g.execute();
  }
  // No borrowed pointer escapes, and no expired pointer is dereferenced.
  CHECK(check_calls == 1);
  CHECK(lifetime.expired());
  CHECK(owned_value == 42);
  REQUIRE(owned_tokens.size() == 1);
  CHECK(owned_tokens[0].product.creator == node_name{"make_assn"});
}

// Malformed input associations are supplied by a provider, not minted as transform outputs.

TEST_CASE("RT-4: Unbound references and missing or ambiguous targets prevent dispatch",
          "[references][RT-4]")
{
  auto const defect = GENERATE(0, 1, 2);
  CAPTURE(defect);
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 1});

  auto g = phlex::detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);

  g.provide(
     "provide_data",
     [](data_cell_index const&) -> std::vector<wire> { return {{.channel = 10}}; },
     concurrency::unlimited)
    .output_product("input", "data", "event");

  g.transform("make_targets",
              [](handle<std::vector<wire>>) {
                return std::tuple{std::vector<hit>{{.channel = 10, .peak = 1.0}},
                                  std::vector<hit>{}};
              })
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "data"})
    .output_product_suffixes("hits", "other_hits");
  g.provide(
     "provide_assns",
     [defect](data_cell_index const& index) {
       auto const left = ref<wire>::forward(
         {cell_coordinate{index}, {node_name{"input"}, suffix_t{"data"}, "test"_id}, 0});
       auto const right = ref<hit>::forward(
         {cell_coordinate{index}, {node_name{"make_targets"}, suffix_t{"hits"}, "test"_id}, 0});
       wire_hits_t assns;
       assns.add(left, defect == 0 ? local<hit>(0) : right, 0.5);
       return assns;
     })
    .output_product("input", "wire_hits", "event");

  product_selector target{.creator = "make_targets", .layer = "event", .suffix = "hits"};
  if (defect == 1)
    target.suffix = suffix_t{"missing"};
  if (defect == 2) {
    target.suffix.reset();
    target.type = make_type_id<std::vector<hit>>();
  }
  std::atomic<std::size_t> invocations{0};
  g.observe(
     "check_unbound",
     [&](resolved_association<wire, hit, double> const&) { ++invocations; },
     concurrency::serial)
    .input_family(
      resolve<wire_hits_t>({.creator = "input", .layer = "event", .suffix = "wire_hits"},
                           {.creator = "input", .layer = "event", .suffix = "data"},
                           target));

  if (defect == 0) {
    CHECK_THROWS_WITH(g.execute(), ContainsSubstring("unbound local references"));
    CHECK(g.execution_count("make_targets") == 1);
  } else if (defect == 1) {
    CHECK_THROWS_WITH(g.execute(),
                      ContainsSubstring("No provider found") && ContainsSubstring("missing") &&
                        ContainsSubstring("Declared right association target") &&
                        ContainsSubstring("association input file provenance is unavailable"));
    CHECK(g.execution_count("make_targets") == 0);
  } else {
    CHECK_THROWS_WITH(g.execute(), ContainsSubstring("Ambiguous product selector"));
    CHECK(g.execution_count("make_targets") == 0);
  }
  CHECK(invocations == 0);
  CHECK(g.execution_count("check_unbound") == 0);
}

TEST_CASE("Reference locators cannot collide across provider stores", "[references][RT-4]")
{
  auto gen = layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 1});
  auto g = phlex::detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);
  g.provide("integer_provider", [](data_cell_index const&) { return std::vector<int>{7}; })
    .output_product("input", "values", "event");
  g.provide("double_provider", [](data_cell_index const&) { return std::vector<double>{8.0}; })
    .output_product("input", "values", "event");
  std::atomic<std::size_t> calls{0};
  SECTION("Ordinary typed retrieval remains supported")
  {
    g.observe("ordinary",
              [&](std::vector<int> const& values) {
                CHECK(values == std::vector<int>{7});
                ++calls;
              })
      .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "values"});
    g.execute();
    CHECK(calls == 1);
  }
  SECTION("A typed reference declaration cannot hide a colliding locator")
  {
    using links = association<int, int>;
    g.provide("links_provider", [](data_cell_index const&) { return links{}; })
      .output_product("input", "links", "event");
    auto target = product_selector{.creator = "input", .layer = "event", .suffix = "values"};
    target.type = make_type_id<std::vector<int>>();
    g.observe("resolved", [&](resolved_association<int, int> const&) { ++calls; })
      .input_family(
        resolve<links>({.creator = "input", .layer = "event", .suffix = "links"}, target, target));
    CHECK_THROWS_WITH(g.execute(), ContainsSubstring("Ambiguous persistent reference locator"));
    CHECK(calls == 0);
    CHECK(g.execution_count("integer_provider") == 0);
    CHECK(g.execution_count("double_provider") == 0);
  }
}

TEST_CASE("Filtered cross-layer resolved consumers fail with a scheduler diagnostic",
          "[references][RT-2]")
{
  auto gen = layer_generator::make();
  gen->add_layer("run", {.parent_layer = "job", .count = 1});
  gen->add_layer("event", {.parent_layer = "run", .count = 1});
  auto g = phlex::detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);
  g.provide("left_provider", [](data_cell_index const&) { return std::vector<wire>{}; })
    .output_product("input", "wires", "run");
  g.provide("right_provider", [](data_cell_index const&) { return std::vector<hit>{}; })
    .output_product("input", "hits", "event");
  g.provide("links_provider", [](data_cell_index const&) { return wire_hits_t{}; })
    .output_product("input", "links", "event");
  g.provide("marker_provider", [](data_cell_index const&) { return 1; })
    .output_product("input", "marker", "event");
  g.predicate("accept", [](int) { return true; })
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "marker"});
  std::atomic<std::size_t> calls{0};
  g.observe("unsupported", [&](resolved_association<wire, hit, double> const&) { ++calls; })
    .input_family(resolve<wire_hits_t>({.creator = "input", .layer = "event", .suffix = "links"},
                                       {.creator = "input", .layer = "run", .suffix = "wires"},
                                       {.creator = "input", .layer = "event", .suffix = "hits"}))
    .experimental_when("accept");
  CHECK_THROWS_WITH(g.execute(), ContainsSubstring("Filtered resolved inputs across data layers"));
  CHECK(calls == 0);
  CHECK(g.execution_count("left_provider") == 0);
  CHECK(g.execution_count("right_provider") == 0);
}

TEST_CASE("Computational and provided reference targets keep their actual layers",
          "[references][RT-4]")
{
  auto gen = layer_generator::make();
  gen->add_layer("run", {.parent_layer = "job", .count = 1});
  gen->add_layer("event", {.parent_layer = "run", .count = 1});
  auto g = phlex::detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);
  g.provide("marker", [](data_cell_index const&) { return 1; })
    .output_product("input", "marker", "run");
  std::atomic<std::size_t> event_calls{0}, run_calls{0};
  auto register_run = [&]<typename T>() {
    g.transform(
       "make_hits", [](int) { return std::vector<T>{T{11}}; }, concurrency::unlimited)
      .input_family(product_selector{.creator = "input", .layer = "run", .suffix = "marker"})
      .output_product_suffixes("hits");
    g.observe("run_check",
              [&](std::vector<T> const& hits) {
                CHECK(hits == std::vector<T>{T{11}});
                ++run_calls;
              })
      .input_family(product_selector{.creator = "make_hits", .layer = "run", .suffix = "hits"});
  };
  SECTION("Different concrete target types") { register_run.template operator()<double>(); }
  SECTION("Same concrete target type") { register_run.template operator()<int>(); }
  g.provide("event_hits", [](data_cell_index const&) { return std::vector<int>{22}; })
    .output_product("make_hits", "hits", "event");
  using links = association<int, int>;
  auto target = product_selector{.creator = "make_hits", .layer = "event", .suffix = "hits"};
  target.type = make_type_id<std::vector<int>>();
  g.transform(
     "make_links",
     [](handle<std::vector<int>> const& hits) {
       links result;
       result.add(ref_to(hits, 0), ref_to(hits, 0));
       return result;
     },
     concurrency::unlimited)
    .input_family(target)
    .output_product_suffixes("links");
  g.observe("event_check",
            [&](resolved_association<int, int> const& view) {
              REQUIRE(view.size() == 1);
              CHECK(*view.rows()[0].left == 22);
              CHECK(*view.rows()[0].right == 22);
              ++event_calls;
            })
    .input_family(resolve<links>(
      {.creator = "make_links", .layer = "event", .suffix = "links"}, target, target));
  g.execute();
  CHECK(event_calls == 1);
  CHECK(run_calls == 1);
  CHECK(g.execution_count("make_hits") == 1);
  CHECK(g.execution_count("event_hits") == 1);
  CHECK(g.execution_count("make_links") == 1);
  CHECK(g.execution_count("event_check") == 1);
}

TEST_CASE("Filtered resolved inputs preserve effective edge stages", "[references][RT-3]")
{
  auto gen = layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 1});
  auto g = phlex::detail::framework_graph::without_driver("test", 2);
  g.add_driver(gen);
  g.provide("marker", [](data_cell_index const&) { return 1; })
    .output_product("input", "marker", "event");
  g.transform(
     "targets", [](int) { return std::vector<int>{11}; }, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "marker"})
    .output_product_suffixes("values");
  g.provide("old_targets", [](data_cell_index const&) { return std::vector<int>{22}; })
    .output_product("targets", "values", "event", "old");
  auto current = product_selector{.creator = "targets", .layer = "event", .suffix = "values"};
  auto old = current;
  old.stage = "old"_id;
  using links = association<int, int>;
  g.transform(
     "make_links",
     [](handle<std::vector<int>> const& left, handle<std::vector<int>> const& right) {
       links result;
       result.add(ref_to(left, 0), ref_to(right, 0));
       return result;
     },
     concurrency::unlimited)
    .input_family(current, old)
    .output_product_suffixes("links");
  g.predicate("accept", [](int) { return true; })
    .input_family(product_selector{.creator = "input", .layer = "event", .suffix = "marker"});
  std::atomic<std::size_t> calls{0};
  g.observe("check_stages",
            [&](resolved_association<int, int> const& view) {
              REQUIRE(view.size() == 1);
              CHECK(*view.rows()[0].left == 11);
              CHECK(*view.rows()[0].right == 22);
              CHECK(view.rows()[0].left_token.product.stage == "test"_id);
              CHECK(view.rows()[0].right_token.product.stage == "old"_id);
              ++calls;
            })
    .input_family(
      resolve<links>({.creator = "make_links", .layer = "event", .suffix = "links"}, current, old))
    .experimental_when("accept");
  g.execute();
  CHECK(calls == 1);
  CHECK(g.execution_count("check_stages") == 1);
}

TEST_CASE("Reference locator conflicts with unknown output domains are diagnosed",
          "[references][RT-4]")
{
  auto gen = layer_generator::make();
  gen->add_layer("run", {.parent_layer = "job", .count = 1});
  gen->add_layer("event", {.parent_layer = "run", .count = 1});
  auto g = phlex::detail::framework_graph::without_driver("test", 1);
  g.add_driver(gen);
  g.provide("run_marker", [](data_cell_index const&) { return 1; })
    .output_product("input", "run_marker", "run");
  g.provide("event_marker", [](data_cell_index const&) { return 2; })
    .output_product("input", "event_marker", "event");
  g.transform(
     "mixed", [](int, int) { return std::vector<double>{11.0}; }, concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "run", .suffix = "run_marker"},
                  product_selector{.creator = "input", .layer = "event", .suffix = "event_marker"})
    .output_product_suffixes("hits");
  g.provide("event_hits", [](data_cell_index const&) { return std::vector<int>{22}; })
    .output_product("mixed", "hits", "event");
  using links = association<int, int>;
  g.provide("links", [](data_cell_index const&) { return links{}; })
    .output_product("input", "links", "event");
  auto target = product_selector{.creator = "mixed", .layer = "event", .suffix = "hits"};
  target.type = make_type_id<std::vector<int>>();
  std::atomic<std::size_t> calls{0};
  g.observe("unsupported", [&](resolved_association<int, int> const&) { ++calls; })
    .input_family(
      resolve<links>({.creator = "input", .layer = "event", .suffix = "links"}, target, target));
  CHECK_THROWS_WITH(g.execute(), ContainsSubstring("computational output layer is unknown"));
  CHECK(calls == 0);
  CHECK(g.execution_count("mixed") == 0);
}
