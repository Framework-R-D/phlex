// Unit tests of the pre-dispatch resolution and post-dispatch binding machinery, exercised
// directly on product stores (no flow graph).

#include "phlex/core/bind_local_references.hpp"
#include "phlex/core/input_arguments.hpp"
#include "phlex/core/message.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/core/reference_resolution.hpp"
#include "phlex/core/resolved_association.hpp"
#include "phlex/model/association.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/handle.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/model/product_store.hpp"
#include "phlex/model/reference_token.hpp"
#include "phlex/model/type_id.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <gsl/pointers>

#include <memory>
#include <memory_resource>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

using namespace phlex;
using namespace phlex::detail;
using namespace phlex::experimental;
using namespace phlex::experimental::literals;
using Catch::Matchers::ContainsSubstring;

namespace {
  struct wire {
    int channel;
  };
  struct hit {
    double peak;
  };
  struct track {
    int id;
  };

  using wire_hits_t = association<wire, hit>;

  node_name const wires_creator{"wires"};
  node_name const hits_creator{"find_hits"};
  identifier const stage{"reco"};
  identifier const other_stage{"other"};

  product_specification const wires_spec{
    wires_creator, empty_string{}, make_type_id<std::vector<wire>>()};
  product_specification const hits_spec{hits_creator, "hits"_id, make_type_id<std::vector<hit>>()};
  product_specification const assns_spec{hits_creator, "wire_hits"_id, make_type_id<wire_hits_t>()};

  // Two cells: a spill and one of its APAs.
  struct fixture {
    data_cell_index_ptr spill = data_cell_index::job()->make_child("spill", 4);
    data_cell_index_ptr apa = spill->make_child("apa", 1);

    product_store_ptr wires_store =
      std::make_shared<product_store>(spill, gsl::not_null{&wires_creator}, gsl::not_null{&stage});
    product_store_ptr hits_store =
      std::make_shared<product_store>(apa, gsl::not_null{&hits_creator}, gsl::not_null{&stage});

    fixture()
    {
      wires_store->add_product(wires_spec, std::vector<wire>{{.channel = 7}, {.channel = 8}});
      hits_store->add_product(hits_spec,
                              std::vector<hit>{{.peak = 1.0}, {.peak = 2.0}, {.peak = 3.0}});
    }

    handle<std::vector<wire>> wires() const
    {
      return wires_store->get_handle<std::vector<wire>>(gsl::not_null{&wires_spec});
    }

    void add_association(wire_hits_t assns)
    {
      hits_store->add_product(assns_spec, std::move(assns));
    }

    resolve_selector<wire_hits_t> selector() const
    {
      return resolve<wire_hits_t>(
        product_selector{.creator = "find_hits", .layer = "apa", .suffix = "wire_hits"},
        product_selector{.creator = "wires", .layer = "spill"},
        product_selector{.creator = "find_hits", .layer = "apa", .suffix = "hits"});
    }

    auto messages() const
    {
      return std::tuple{message{.store = hits_store, .id = 1},
                        message{.store = wires_store, .id = 1},
                        message{.store = hits_store, .id = 1}};
    }
  };

  // Binds local hit references the way the framework does after find_hits returns.
  element_token bound_hit(fixture const& f, std::uint64_t index)
  {
    return {cell_coordinate{*f.apa}, product_locator::from(hits_spec, stage), index};
  }

} // namespace

TEST_CASE("Resolved ports reject colliding actual stores even for empty associations",
          "[references]")
{
  auto index = data_cell_index::job()->make_child("event", 1);
  node_name const creator{"input"}, links_creator{"links"};
  using links = association<int, double>;
  product_specification const ints{creator, "values"_id, make_type_id<std::vector<int>>()};
  product_specification const doubles{creator, "values"_id, make_type_id<std::vector<double>>()};
  product_specification const links_spec{links_creator, "links"_id, make_type_id<links>()};
  auto left =
    std::make_shared<product_store>(index, gsl::not_null{&creator}, gsl::not_null{&stage});
  auto right =
    std::make_shared<product_store>(index, gsl::not_null{&creator}, gsl::not_null{&stage});
  auto relationships =
    std::make_shared<product_store>(index, gsl::not_null{&links_creator}, gsl::not_null{&stage});
  left->add_product(ints, std::vector<int>{7});
  right->add_product(doubles, std::vector<double>{8.0});
  relationships->add_product(links_spec, links{});
  auto left_query = product_selector{.creator = "input", .layer = "event", .suffix = "values"};
  auto right_query = left_query;
  left_query.type = ints.type();
  right_query.type = doubles.type();
  auto selector = resolve<links>(
    {.creator = "links", .layer = "event", .suffix = "links"}, left_query, right_query);
  auto messages = std::tuple{message{.store = relationships, .id = 1},
                             message{.store = left, .id = 1},
                             message{.store = right, .id = 1}};
  CHECK_THROWS_WITH((phlex::detail::association_retriever<links, 0>{selector}.retrieve(messages)),
                    ContainsSubstring("Multiple stores share the reference locator"));
}

TEST_CASE("Whole-product local references reject collection output slots", "[references]")
{
  auto index = data_cell_index::job()->make_child("event", 1);
  node_name const creator{"input"};
  using links = association<int, int>;
  links relationships;
  relationships.add(local_product<int>(0), local_product<int>(0));
  auto outputs = std::tuple{std::vector<int>{7}, std::move(relationships)};
  product_specifications const specs{{creator, "values"_id, make_type_id<std::vector<int>>()},
                                     {creator, "links"_id, make_type_id<links>()}};
  CHECK_THROWS_WITH((bind_local_references<decltype(outputs)>(outputs, {*index, stage, specs})),
                    ContainsSubstring("Cannot bind local whole-product reference"));
}

TEST_CASE("resolve<>() types the association selector and leaves targets untyped", "[references]")
{
  fixture const f;
  auto const sel = f.selector();
  CHECK(sel.association.type == make_type_id<wire_hits_t>());
  CHECK_FALSE(sel.left_target.type.valid());
  CHECK_FALSE(sel.right_target.type.valid());
  static_assert(resolve_selector<wire_hits_t>::number_ports == 3);
  static_assert(is_input_spec<resolve_selector<wire_hits_t>>);
  static_assert(is_input_spec<product_selector>);
  static_assert(not is_resolve_selector<product_selector>);
}

TEST_CASE("port_layout accounts for three ports per resolved association", "[references]")
{
  using params = std::tuple<handle<std::vector<wire>>,
                            resolved_association<wire, hit> const&,
                            std::vector<hit> const&>;
  using layout = port_layout<params>;
  static_assert(layout::number_parameters == 3);
  static_assert(layout::number_ports == 5);
  static_assert(layout::offsets[0] == 0);
  static_assert(layout::offsets[1] == 1);
  static_assert(layout::offsets[2] == 4);
  static_assert(number_ports_for<std::tuple<int, double>> == 2);

  SECTION("populate_port_types enforces association concepts and preserves target declarations")
  {
    product_selectors ports(5);
    populate_port_types<params>(ports);
    CHECK(ports[0].type == make_type_id<std::vector<wire>>());
    CHECK(ports[1].type == make_type_id<wire_hits_t>());
    CHECK_FALSE(ports[2].type.valid());
    CHECK_FALSE(ports[3].type.valid());
    CHECK(ports[4].type == make_type_id<std::vector<hit>>());
  }

  SECTION("append_ports flattens a resolve selector")
  {
    fixture const f;
    product_selectors ports;
    append_ports(ports, product_selector{.creator = "a"});
    auto spec = f.selector();
    spec.association.type = make_type_id<int>();
    append_ports(ports, spec);
    REQUIRE(ports.size() == 4);
    CHECK_FALSE(ports[0].reference_input);
    CHECK(ports[1].reference_input);
    CHECK(ports[2].reference_input);
    CHECK(ports[3].reference_input);
    CHECK(ports[1].type == make_type_id<wire_hits_t>());
    CHECK(ports[1].suffix == "wire_hits"_id);
    CHECK(*ports[2].creator == "wires"_id);
    CHECK(ports[3].suffix == "hits"_id);
  }
}

TEST_CASE("Association rows are resolved against declared targets across cells", "[references]")
{
  fixture f;
  wire_hits_t assns;
  assns.add(ref_to(f.wires(), 0), ref<hit>::forward(bound_hit(f, 0)));
  assns.add(ref_to(f.wires(), 0), ref<hit>::forward(bound_hit(f, 1)));
  assns.add(ref_to(f.wires(), 1), ref<hit>::forward(bound_hit(f, 2)));
  f.add_association(std::move(assns));

  product_selectors ports;
  append_ports(ports, f.selector());
  auto retriever = make_retriever<association_retriever<wire_hits_t, 0>>(ports, 0);
  auto view = retriever.retrieve(f.messages());

  REQUIRE(view.size() == 3);
  CHECK(view.rows()[0].left->channel == 7);
  CHECK(view.rows()[2].left->channel == 8);
  CHECK(view.rows()[2].right->peak == 3.0);
  CHECK(view.rights_of(f.wires(), 0).size() == 2);
  CHECK(view.rights_of(f.wires(), 1).size() == 1);
  CHECK(view.lefts_of(bound_hit(f, 2)).front()->channel == 8);
  CHECK(&view.source() == &f.hits_store->get_product<wire_hits_t>(gsl::not_null{&assns_spec}));
  static_assert(not decltype(view)::has_payload);
}

TEST_CASE("Resolution rejects tokens outside the declared scope", "[references]")
{
  fixture f;
  product_selectors ports;
  append_ports(ports, f.selector());
  auto retriever = make_retriever<association_retriever<wire_hits_t, 0>>(ports, 0);

  SECTION("wrong cell")
  {
    auto other_apa = f.spill->make_child("apa", 2);
    wire_hits_t assns;
    assns.add(
      ref_to(f.wires(), 0),
      ref<hit>::forward({cell_coordinate{*other_apa}, product_locator::from(hits_spec, stage), 0}));
    f.add_association(std::move(assns));
    CHECK_THROWS_WITH(retriever.retrieve(f.messages()),
                      ContainsSubstring("right reference") &&
                        ContainsSubstring("does not point into the declared right target"));
  }

  SECTION("wrong stage")
  {
    wire_hits_t assns;
    assns.add(ref_to(f.wires(), 0),
              ref<hit>::forward(
                {cell_coordinate{*f.apa}, product_locator::from(hits_spec, other_stage), 0}));
    f.add_association(std::move(assns));
    CHECK_THROWS_WITH(retriever.retrieve(f.messages()), ContainsSubstring("right reference"));
  }

  SECTION("wrong product")
  {
    wire_hits_t assns;
    assns.add(
      ref<wire>::forward({cell_coordinate{*f.spill}, product_locator::from(hits_spec, stage), 0}),
      ref<hit>::forward(bound_hit(f, 0)));
    f.add_association(std::move(assns));
    CHECK_THROWS_WITH(retriever.retrieve(f.messages()), ContainsSubstring("left reference"));
  }

  SECTION("element index out of range")
  {
    // Minting checks the index, so only a forwarded token can carry a bad one this far.
    auto token = ref_to(f.wires(), 0).token();
    token.element = 5;
    wire_hits_t assns;
    assns.add(ref<wire>::forward(std::move(token)), ref<hit>::forward(bound_hit(f, 0)));
    f.add_association(std::move(assns));
    CHECK_THROWS_WITH(retriever.retrieve(f.messages()), ContainsSubstring("out of range"));
  }

  SECTION("unbound local reference")
  {
    wire_hits_t assns;
    assns.add(ref_to(f.wires(), 0), local<hit>(0));
    f.add_association(std::move(assns));
    CHECK_THROWS_WITH(retriever.retrieve(f.messages()),
                      ContainsSubstring("unbound local references"));
  }

  SECTION("missing association product")
  {
    CHECK_THROWS_WITH(retriever.retrieve(f.messages()), ContainsSubstring("No products found"));
  }

  SECTION("ambiguous target")
  {
    f.add_association({});
    f.hits_store->add_product(
      product_specification{hits_creator, "hits"_id, make_type_id<std::vector<track>>()},
      std::vector<track>{});
    CHECK_THROWS_WITH(retriever.retrieve(f.messages()),
                      ContainsSubstring("Multiple products found"));
  }
}

TEST_CASE("Product retrievers select their port from the message tuple", "[references]")
{
  fixture f;
  product_selectors ports{
    product_selector{.creator = "wires", .layer = "spill"},
    product_selector{.creator = "find_hits", .layer = "apa", .suffix = "hits"}};
  auto const msgs = std::tuple{message{.store = f.wires_store}, message{.store = f.hits_store}};

  auto wires = make_retriever<retriever<handle<std::vector<wire>>, 0>>(ports, 0);
  auto hits = make_retriever<retriever<std::vector<hit> const&, 1>>(ports, 1);
  CHECK(wires.retrieve(msgs)->size() == 2);
  CHECK(hits.retrieve(msgs)->size() == 3);
  CHECK(hits.retrieve(std::get<1>(msgs))->size() == 3);

  SECTION("missing product")
  {
    product_selectors bad{product_selector{.creator = "nobody", .layer = "spill"}};
    auto r = make_retriever<retriever<std::vector<wire> const&, 0>>(bad, 0);
    CHECK_THROWS_WITH(r.retrieve(msgs), ContainsSubstring("No products found"));
  }

  SECTION("ambiguous product")
  {
    f.hits_store->add_product(
      product_specification{hits_creator, "hits"_id, make_type_id<std::vector<track>>()},
      std::vector<track>{});
    product_selectors amb{
      product_selector{.creator = "find_hits", .layer = "apa", .suffix = "hits"}};
    auto r = make_retriever<retriever<std::vector<hit> const&, 0>>(amb, 0);
    CHECK_THROWS_WITH(r.retrieve(std::get<1>(msgs)), ContainsSubstring("Multiple products found"));
  }
}

TEST_CASE("Whole-product references resolve to the product itself", "[references]")
{
  fixture f;
  using track_wires_t = association<track, std::vector<wire>>;
  product_specification const tracks_spec{
    hits_creator, "tracks"_id, make_type_id<std::vector<track>>()};
  product_specification const tw_spec{
    hits_creator, "track_wires"_id, make_type_id<track_wires_t>()};
  f.hits_store->add_product(tracks_spec, std::vector<track>{{.id = 1}});

  track_wires_t assns;
  assns.add(
    ref<track>::forward({cell_coordinate{*f.apa}, product_locator::from(tracks_spec, stage), 0}),
    ref_to(f.wires()));
  f.hits_store->add_product(tw_spec, std::move(assns));

  product_selectors ports;
  append_ports(ports,
               resolve<track_wires_t>(
                 product_selector{.creator = "find_hits", .layer = "apa", .suffix = "track_wires"},
                 product_selector{.creator = "find_hits", .layer = "apa", .suffix = "tracks"},
                 product_selector{.creator = "wires", .layer = "spill"}));
  auto retriever = make_retriever<association_retriever<track_wires_t, 0>>(ports, 0);
  auto view = retriever.retrieve(std::tuple{message{.store = f.hits_store},
                                            message{.store = f.hits_store},
                                            message{.store = f.wires_store}});
  REQUIRE(view.size() == 1);
  CHECK(view.rows()[0].left->id == 1);
  CHECK(view.rows()[0].right->size() == 2);
  CHECK(view.rows()[0].right_token.is_whole_product());
}

// ==================================================================================================
// Gate2-local tests for UNQUALIFIED creator and EXPLICIT EMPTY suffix
// ==================================================================================================

namespace gate2_resolution_tests {

  // Gate2-specific fixture with UNQUALIFIED creator and EXPLICIT EMPTY suffix
  identifier const gate2_stage{"reco"};

  node_name const unqualified_creator{std::nullopt, "creator"_id};
  product_specification const unqualified_spec{
    unqualified_creator, empty_string{}, make_type_id<std::vector<hit>>()};

  struct gate2_fixture {
    data_cell_index_ptr apa = data_cell_index::job()->make_child("spill", 1)->make_child("apa", 2);

    product_store_ptr hits_store = std::make_shared<product_store>(
      apa, gsl::not_null{&unqualified_creator}, gsl::not_null{&gate2_stage});

    gate2_fixture()
    {
      hits_store->add_product(unqualified_spec,
                              std::vector<hit>{{.peak = 1.0}, {.peak = 2.0}, {.peak = 3.0}});
    }

    handle<std::vector<hit>> hits() const
    {
      return hits_store->get_handle<std::vector<hit>>(gsl::not_null{&unqualified_spec});
    }

    element_token bound_hit(std::uint64_t index) const
    {
      return {cell_coordinate{*apa}, product_locator::from(unqualified_spec, gate2_stage), index};
    }

    auto messages() const { return std::tuple{message{.store = hits_store}}; }
  };

  // Local reference binding fixture with UNQUALIFIED creator and empty suffix
  struct binding_fixture {
    data_cell_index_ptr apa = data_cell_index::job()->make_child("spill", 1)->make_child("apa", 2);

    product_specification const wire_spec{
      node_name{std::nullopt, "wires"_id}, empty_string{}, make_type_id<std::vector<wire>>()};
    product_specification const hit_spec{
      node_name{std::nullopt, "hits"_id}, empty_string{}, make_type_id<std::vector<hit>>()};
    product_specification const assns_spec{
      node_name{std::nullopt, "assns"_id}, empty_string{}, make_type_id<wire_hits_t>()};

    product_store_ptr wire_store = std::make_shared<product_store>(
      apa, gsl::not_null{&wire_spec.creator()}, gsl::not_null{&gate2_stage});
    product_store_ptr hit_store = std::make_shared<product_store>(
      apa, gsl::not_null{&hit_spec.creator()}, gsl::not_null{&gate2_stage});

    binding_fixture()
    {
      wire_store->add_product(wire_spec, std::vector<wire>{{.channel = 7}, {.channel = 8}});
      hit_store->add_product(hit_spec,
                             std::vector<hit>{{.peak = 1.0}, {.peak = 2.0}, {.peak = 3.0}});
    }

    handle<std::vector<wire>> wires() const
    {
      return wire_store->get_handle<std::vector<wire>>(gsl::not_null{&wire_spec});
    }

    element_token bound_hit(std::uint64_t index) const
    {
      return {cell_coordinate{*apa}, product_locator::from(hit_spec, gate2_stage), index};
    }

    void add_association(wire_hits_t assns)
    {
      hit_store->add_product(assns_spec, std::move(assns));
    }

    resolve_selector<wire_hits_t> selector() const
    {
      return resolve<wire_hits_t>(
        product_selector{.creator = "assns", .layer = "apa", .suffix = suffix_t{}},
        product_selector{.creator = "wires", .layer = "apa", .suffix = suffix_t{}},
        product_selector{.creator = "hits", .layer = "apa", .suffix = suffix_t{}});
    }

    auto messages() const
    {
      return std::tuple{message{.store = hit_store, .id = 1},
                        message{.store = wire_store, .id = 1},
                        message{.store = hit_store, .id = 1}};
    }
  };

  TEST_CASE("Product with UNQUALIFIED creator and empty suffix is retrieved correctly",
            "[references][gate2]")
  {
    gate2_fixture f;

    product_selectors ports;
    product_selector assoc{.creator = "creator", .layer = "apa", .suffix = suffix_t{}};
    assoc.type = make_type_id<std::vector<hit>>();
    ports.push_back(assoc);

    auto product_retriever = make_retriever<retriever<std::vector<hit> const&, 0>>(ports, 0);
    auto const& hits = *product_retriever.retrieve(f.messages());

    REQUIRE(hits.size() == 3);
    CHECK(hits[0].peak == 1.0);
    CHECK(hits[2].peak == 3.0);
  }

  TEST_CASE("Reference token with UNQUALIFIED creator and empty suffix matches correctly",
            "[references][gate2]")
  {
    gate2_fixture f;

    // Create reference with UNQUALIFIED creator and empty suffix
    auto r = ref_to(f.hits(), 1);
    REQUIRE(r.is_bound());
    auto const& t = r.token();

    // Verify absent plugin
    CHECK(t.product.creator.plugin() == std::nullopt);

    // Verify empty suffix
    CHECK(t.product.suffix.empty());

    // Verify element index
    CHECK(t.element == 1);

    // Verify identity (cell, stage)
    CHECK(t.cell == cell_coordinate{*f.apa});
    CHECK(t.product.stage == gate2_stage);

    // Verify exact product locator
    product_locator expected{unqualified_creator, empty_string{}, gate2_stage};
    CHECK(t.product == expected);
  }

  TEST_CASE("Association with UNQUALIFIED creator and empty suffix resolves against declared scope",
            "[references][gate2]")
  {
    binding_fixture f;

    wire_hits_t assns;
    assns.add(ref_to(f.wires(), 0), ref<hit>::forward(f.bound_hit(0)));
    assns.add(ref_to(f.wires(), 1), ref<hit>::forward(f.bound_hit(2)));
    f.add_association(std::move(assns));

    product_selectors ports;
    append_ports(ports, f.selector());
    auto retriever = make_retriever<association_retriever<wire_hits_t, 0>>(ports, 0);
    auto view = retriever.retrieve(f.messages());

    REQUIRE(view.size() == 2);
    CHECK(view.rows()[0].left->channel == 7);
    CHECK(view.rows()[1].left->channel == 8);
    CHECK(view.rows()[0].right->peak == 1.0);
    CHECK(view.rows()[1].right->peak == 3.0);
  }

  TEST_CASE("Resolution rejects token with UNQUALIFIED creator pointing to wrong product",
            "[references][gate2]")
  {
    binding_fixture f;

    // Wrong suffix (named vs empty)
    product_specification const named_spec{
      f.hit_spec.creator(), "hits"_id, make_type_id<std::vector<hit>>()};

    wire_hits_t assns;
    assns.add(ref_to(f.wires(), 0),
              ref<hit>::forward(
                {cell_coordinate{*f.apa}, product_locator::from(named_spec, gate2_stage), 0}));
    f.add_association(std::move(assns));

    product_selectors ports;
    append_ports(ports, f.selector());

    auto retriever = make_retriever<association_retriever<wire_hits_t, 0>>(ports, 0);
    CHECK_THROWS_WITH(retriever.retrieve(f.messages()), ContainsSubstring("right reference"));
  }

  TEST_CASE("Local references with UNQUALIFIED creator and empty suffix bind correctly",
            "[references][gate2]")
  {
    binding_fixture f;

    product_specifications const outputs{f.wire_spec, f.hit_spec, f.assns_spec};
    output_binding_context const ctx{*f.apa, gate2_stage, outputs};

    using result_t = std::tuple<std::vector<wire>, std::vector<hit>, wire_hits_t>;
    std::vector<hit> const three_hits{{.peak = 1.0}, {.peak = 2.0}, {.peak = 3.0}};
    result_t result{std::vector<wire>{{.channel = 7}, {.channel = 8}}, three_hits, {}};

    // Add local reference with UNQUALIFIED creator and empty suffix
    std::get<2>(result).add(ref_to(f.wires(), 0), local<hit>(1));
    bind_local_references<result_t>(result, ctx);

    auto const& bound = std::get<2>(result);
    REQUIRE(bound.fully_bound());
    CHECK(bound.rows()[0].right.token().element == 1);

    // Verify bound token has UNQUALIFIED creator and empty suffix
    auto const& bound_token = bound.rows()[0].right.token();
    CHECK(bound_token.product.creator.plugin() == std::nullopt);
    CHECK(bound_token.product.suffix.empty());
    CHECK(bound_token.product.creator.algorithm() == "hits"_id);
    CHECK(bound_token.product.stage == gate2_stage);
  }

  TEST_CASE(
    "Association with local references on both sides binds correctly with UNQUALIFIED creator",
    "[references][gate2]")
  {
    binding_fixture f;

    using hit_hit_t = association<hit, hit, int>;
    using hh_result_t = std::tuple<std::vector<wire>, std::vector<hit>, hit_hit_t>;

    product_specification const hh_spec{
      node_name{std::nullopt, "pairs"_id}, empty_string{}, make_type_id<hit_hit_t>()};
    product_specifications const two_outputs{f.wire_spec, f.hit_spec, hh_spec};
    output_binding_context const ctx2{*f.apa, gate2_stage, two_outputs};

    std::vector<hit> const three_hits{{.peak = 1.0}, {.peak = 2.0}, {.peak = 3.0}};
    hh_result_t result{std::vector<wire>{{.channel = 7}, {.channel = 8}}, three_hits, {}};
    std::get<2>(result).add(local<hit>(0), local<hit>(1), 7);
    std::get<2>(result).add(local<hit>(2), local<hit>(0), 8);
    bind_local_references<hh_result_t>(result, ctx2);

    auto const& bound = std::get<2>(result);
    REQUIRE(bound.fully_bound());
    CHECK(bound.rows()[0].left.token().element == 0);
    CHECK(bound.rows()[0].right.token().element == 1);
    CHECK(bound.rows()[0].data == 7);

    // Both sides should have UNQUALIFIED creator and empty suffix
    for (auto const& row : bound.rows()) {
      CHECK(row.left.token().product.creator.plugin() == std::nullopt);
      CHECK(row.left.token().product.suffix.empty());
      CHECK(row.right.token().product.creator.plugin() == std::nullopt);
      CHECK(row.right.token().product.suffix.empty());
    }
  }

  TEST_CASE("Empty-suffix local references have equal hash when same", "[references][gate2]")
  {
    binding_fixture f;

    auto local1 = local<hit>(5);
    auto local2 = local<hit>(5);
    auto local3 = local<hit>(5, std::nullopt);

    // All have same element and no slot -> equal local targets
    CHECK(local1.local_target() == local2.local_target());
    CHECK(local1.local_target() == local3.local_target());

    // After binding to products with UNQUALIFIED creator and empty suffix
    product_specification const spec{
      node_name{std::nullopt, "hits"_id}, empty_string{}, make_type_id<std::vector<hit>>()};

    local1.bind(cell_coordinate{*f.apa}, product_locator::from(spec, gate2_stage));
    local2.bind(cell_coordinate{*f.apa}, product_locator::from(spec, gate2_stage));

    // Bound tokens with same identity should have equal hash
    CHECK(local1.token() == local2.token());
    CHECK(hash_value(local1.token()) == hash_value(local2.token()));
  }

  TEST_CASE("Product locator with UNQUALIFIED creator and empty suffix formats correctly",
            "[references][gate2]")
  {
    product_specification const spec{
      node_name{std::nullopt, "creator"_id}, empty_string{}, make_type_id<std::vector<hit>>()};
    auto loc = product_locator::from(spec, gate2_stage);

    CHECK(loc.creator.plugin() == std::nullopt);
    CHECK(loc.suffix.empty());
    CHECK(loc.stage == gate2_stage);

    // Format: algorithm@stage (no plugin, empty suffix)
    CHECK(loc.to_string() == "creator/@reco");
  }

  TEST_CASE("Resolution with same/ancestor cells works with UNQUALIFIED creator and empty suffix",
            "[references][gate2]")
  {
    data_cell_index_ptr spill = data_cell_index::job()->make_child("spill", 1);
    data_cell_index_ptr apa = spill->make_child("apa", 1);

    product_specification const wire_spec{
      node_name{std::nullopt, "wires"_id}, empty_string{}, make_type_id<std::vector<wire>>()};
    product_specification const hit_spec{
      node_name{std::nullopt, "hits"_id}, empty_string{}, make_type_id<std::vector<hit>>()};
    product_specification const assns_spec{
      node_name{std::nullopt, "assns"_id}, empty_string{}, make_type_id<wire_hits_t>()};

    product_store_ptr wire_store = std::make_shared<product_store>(
      spill, gsl::not_null{&wire_spec.creator()}, gsl::not_null{&gate2_stage});
    product_store_ptr hit_store = std::make_shared<product_store>(
      apa, gsl::not_null{&hit_spec.creator()}, gsl::not_null{&gate2_stage});
    product_store_ptr assoc_store = std::make_shared<product_store>(
      apa, gsl::not_null{&assns_spec.creator()}, gsl::not_null{&gate2_stage});

    wire_store->add_product(wire_spec, std::vector<wire>{{.channel = 7}});
    hit_store->add_product(hit_spec, std::vector<hit>{{.peak = 1.0}, {.peak = 2.0}});

    wire_hits_t assns;
    assns.add(ref_to(wire_store->get_handle<std::vector<wire>>(gsl::not_null{&wire_spec}), 0),
              ref_to(hit_store->get_handle<std::vector<hit>>(gsl::not_null{&hit_spec}), 1));
    assoc_store->add_product(assns_spec, std::move(assns));

    product_selectors ports{
      product_selector{.creator = "assns",
                       .layer = "apa",
                       .suffix = suffix_t{},
                       .type = make_type_id<wire_hits_t>()},
      product_selector{.creator = "wires", .layer = "spill", .suffix = suffix_t{}},
      product_selector{.creator = "hits", .layer = "apa", .suffix = suffix_t{}}};

    auto retriever = make_retriever<association_retriever<wire_hits_t, 0>>(ports, 0);
    auto view = retriever.retrieve(std::tuple{message{.store = assoc_store, .id = 1},
                                              message{.store = wire_store, .id = 1},
                                              message{.store = hit_store, .id = 1}});

    REQUIRE(view.size() == 1);
    CHECK(view.rows()[0].left->channel == 7);
    CHECK(view.rows()[0].right->peak == 2.0);
  }

} // namespace gate2_resolution_tests

TEST_CASE("Type identity of an association product is distinguishable", "[references]")
{
  auto const id = make_type_id<wire_hits_t>();
  auto const swapped = make_type_id<association<hit, wire>>();
  auto const payload = make_type_id<association<wire, hit, double>>();
  REQUIRE(id.valid());
  CHECK(id.is_association());
  CHECK(id.has_children());
  CHECK(swapped.valid());
  CHECK(payload.valid());
  CHECK(id != swapped);
  CHECK(id != payload);
  CHECK_FALSE(id.exact_compare(swapped));

  product_selector const query{.creator = "find_hits", .suffix = "wire_hits", .type = id};
  CHECK(query.match(assns_spec));
  CHECK_FALSE(query.match(product_specification{hits_creator, "wire_hits"_id, swapped}));
  CHECK_FALSE(query.match(product_specification{hits_creator, "wire_hits"_id, payload}));
}

TEST_CASE("Typed reference queries cannot hide a second same-locator product",
          "[references][gate2]")
{
  fixture f;
  f.add_association({});
  product_selectors ports;
  append_ports(ports, f.selector());
  std::size_t port = 0;

  SECTION("association locator is ambiguous across association types")
  {
    f.hits_store->add_product(
      product_specification{hits_creator, "wire_hits"_id, make_type_id<association<hit, wire>>()},
      association<hit, wire>{});
  }
  SECTION("typed left target hides a different concrete product")
  {
    port = 1;
    ports[port].type = make_type_id<std::vector<wire>>();
    f.wires_store->add_product(
      product_specification{wires_creator, empty_string{}, make_type_id<std::vector<hit>>()},
      std::vector<hit>{});
  }
  SECTION("typed right target hides a different concrete product")
  {
    port = 2;
    ports[port].type = make_type_id<std::vector<hit>>();
    f.hits_store->add_product(
      product_specification{hits_creator, "hits"_id, make_type_id<std::vector<track>>()},
      std::vector<track>{});
  }

  auto const msgs = f.messages();
  auto const& msg = port == 1 ? std::get<1>(msgs) : std::get<0>(msgs);
  CHECK_NOTHROW(unique_match(ports[port], msg));
  auto r = make_retriever<association_retriever<wire_hits_t, 0>>(ports, 0);
  CHECK_THROWS_WITH(r.retrieve(msgs),
                    ContainsSubstring("Multiple products share the reference locator"));
}

TEST_CASE("Local inference distinguishes element and whole-product targets", "[references][gate2]")
{
  using assns_t = association<int, int>;
  using result_t = std::tuple<int, std::vector<int>, assns_t>;
  auto const cell = data_cell_index::job()->make_child("apa", 1);
  product_specifications const specs{{hits_creator, "scalar"_id, make_type_id<int>()},
                                     {hits_creator, "values"_id, make_type_id<std::vector<int>>()},
                                     {hits_creator, "pairs"_id, make_type_id<assns_t>()}};
  output_binding_context const ctx{*cell, stage, specs};
  result_t result{17, std::vector<int>{3, 5}, {}};
  auto& assns = std::get<2>(result);
  assns.add(local<int>(1), local_product<int>());
  assns.add(local_product<int>(), local<int>(0));
  bind_local_references<result_t>(result, ctx);

  REQUIRE(assns.fully_bound());
  CHECK(assns.rows()[0].left.token() ==
        element_token{cell_coordinate{*cell}, product_locator::from(specs[1], stage), 1});
  CHECK(assns.rows()[0].right.token() == element_token{cell_coordinate{*cell},
                                                       product_locator::from(specs[0], stage),
                                                       std::nullopt});
  CHECK(assns.rows()[1].left.token() == assns.rows()[0].right.token());
  CHECK(assns.rows()[1].right.token().product == assns.rows()[0].left.token().product);
  CHECK(assns.rows()[1].right.token().element == 0);
}

TEST_CASE("Local binding rejects duplicate output locators even with explicit slots",
          "[references][gate2]")
{
  using assns_t = association<int, int>;
  using result_t = std::tuple<int, std::vector<int>, assns_t>;
  auto const cell = data_cell_index::job();
  product_specifications const specs{{hits_creator, "values"_id, make_type_id<int>()},
                                     {hits_creator, "values"_id, make_type_id<std::vector<int>>()},
                                     {hits_creator, "pairs"_id, make_type_id<assns_t>()}};
  output_binding_context const ctx{*cell, stage, specs};
  result_t result{17, std::vector<int>{3}, {}};
  std::get<2>(result).add(local<int>(0, 1), local_product<int>(0));
  CHECK_THROWS_WITH(bind_local_references<result_t>(result, ctx),
                    ContainsSubstring("ambiguous output product locator"));
}

TEST_CASE("Local element binding rejects nondefault vectors and vector bool", "[references][gate2]")
{
  auto check = []<typename Collection>(std::optional<std::size_t> slot) {
    using value_t = typename Collection::value_type;
    using assns_t = association<value_t, value_t>;
    using result_t = std::tuple<Collection, assns_t>;
    auto const cell = data_cell_index::job();
    product_specifications const specs{{hits_creator, "values"_id, make_type_id<Collection>()},
                                       {hits_creator, "pairs"_id, make_type_id<assns_t>()}};
    output_binding_context const ctx{*cell, stage, specs};
    result_t result{Collection{1, 1}, {}};
    std::get<1>(result).add(local<value_t>(0, slot), local<value_t>(0, slot));
    auto const diagnostic =
      slot ? "Cannot bind local element reference" : "does not contain exactly one product";
    CHECK_THROWS_WITH(bind_local_references<result_t>(result, ctx), ContainsSubstring(diagnostic));
  };

  SECTION("inferred pmr vector") { check.template operator()<std::pmr::vector<int>>(std::nullopt); }
  SECTION("explicit pmr vector") { check.template operator()<std::pmr::vector<int>>(0); }
  SECTION("inferred vector bool") { check.template operator()<std::vector<bool>>(std::nullopt); }
  SECTION("explicit vector bool") { check.template operator()<std::vector<bool>>(0); }
}

TEST_CASE("Whole bool resolves but vector bool elements are explicitly unsupported",
          "[references][gate2]")
{
  using assns_t = association<bool, bool>;
  auto const cell = data_cell_index::job()->make_child("apa", 1);
  product_specification const flag_spec{hits_creator, "flag"_id, make_type_id<bool>()};
  product_specification const bits_spec{hits_creator, "bits"_id, make_type_id<std::vector<bool>>()};
  product_specification const pairs_spec{hits_creator, "pairs"_id, make_type_id<assns_t>()};
  auto store =
    std::make_shared<product_store>(cell, gsl::not_null{&hits_creator}, gsl::not_null{&stage});
  store->add_product(flag_spec, true);
  store->add_product(bits_spec, std::vector<bool>{true, false});
  assns_t assns;
  product_selector target{.creator = "find_hits", .layer = "apa", .suffix = "flag"};

  SECTION("whole bool product")
  {
    using result_t = std::tuple<bool, assns_t>;
    product_specifications const specs{flag_spec, pairs_spec};
    output_binding_context const ctx{*cell, stage, specs};
    result_t result{true, {}};
    std::get<1>(result).add(local_product<bool>(), local_product<bool>());
    bind_local_references<result_t>(result, ctx);
    assns = std::move(std::get<1>(result));
  }
  SECTION("vector bool element")
  {
    target.suffix = "bits"_id;
    auto const bits = store->get_handle<std::vector<bool>>(gsl::not_null{&bits_spec});
    assns.add(ref_to(bits, 0), ref_to(bits, 1));
  }

  store->add_product(pairs_spec, std::move(assns));
  product_selectors ports;
  append_ports(
    ports,
    resolve<assns_t>({.creator = "find_hits", .layer = "apa", .suffix = "pairs"}, target, target));
  auto r = make_retriever<association_retriever<assns_t, 0>>(ports, 0);
  auto const msgs =
    std::tuple{message{.store = store}, message{.store = store}, message{.store = store}};
  if (target.suffix == "bits"_id) {
    CHECK_THROWS_WITH(r.retrieve(msgs), ContainsSubstring("std::vector<bool> are unsupported"));
  } else {
    auto view = r.retrieve(msgs);
    REQUIRE(view.size() == 1);
    CHECK(view.rows()[0].left_token.is_whole_product());
    CHECK(view.rows()[0].right_token.is_whole_product());
    CHECK(*view.rows()[0].left);
    CHECK(view.rows()[0].left.get() ==
          std::addressof(store->get_product<bool>(gsl::not_null{&flag_spec})));
    CHECK(view.rows()[0].right.get() == view.rows()[0].left.get());
  }
}

namespace {
  struct deleted_address {
    int value;
    deleted_address* operator&() = delete;
    deleted_address const* operator&() const = delete;
  };
  struct misleading_address {
    int value;
    misleading_address* operator&() { return nullptr; }
    misleading_address const* operator&() const { return nullptr; }
  };
}

TEST_CASE("Resolved endpoints and payloads use actual addresses", "[references][gate2]")
{
  auto check = []<typename Endpoint, typename Payload>() {
    using assns_t = association<Endpoint, Endpoint, Payload>;
    auto const cell = data_cell_index::job()->make_child("apa", 1);
    product_specification const values_spec{
      hits_creator, "values"_id, make_type_id<std::vector<Endpoint>>()};
    product_specification const pairs_spec{hits_creator, "pairs"_id, make_type_id<assns_t>()};
    auto store =
      std::make_shared<product_store>(cell, gsl::not_null{&hits_creator}, gsl::not_null{&stage});
    store->add_product(values_spec, std::vector<Endpoint>{{.value = 3}, {.value = 5}});
    auto const values = store->get_handle<std::vector<Endpoint>>(gsl::not_null{&values_spec});
    assns_t assns;
    assns.add(ref_to(values, 0), ref_to(values, 1), Payload{.value = 7});
    store->add_product(pairs_spec, std::move(assns));
    product_selectors ports;
    append_ports(ports,
                 resolve<assns_t>({.creator = "find_hits", .layer = "apa", .suffix = "pairs"},
                                  {.creator = "find_hits", .layer = "apa", .suffix = "values"},
                                  {.creator = "find_hits", .layer = "apa", .suffix = "values"}));
    auto r = make_retriever<association_retriever<assns_t, 0>>(ports, 0);
    auto view = r.retrieve(
      std::tuple{message{.store = store}, message{.store = store}, message{.store = store}});
    REQUIRE(view.size() == 1);
    CHECK(view.rows()[0].left.get() == std::addressof((*values)[0]));
    CHECK(view.rows()[0].right.get() == std::addressof((*values)[1]));
    CHECK(view.rows()[0].data.get() == std::addressof(view.source().rows()[0].data));
    CHECK(view.rows()[0].left->value == 3);
    CHECK(view.rows()[0].right->value == 5);
    CHECK(view.rows()[0].data->value == 7);
  };
  SECTION("deleted endpoint and misleading payload address operators")
  {
    check.template operator()<deleted_address, misleading_address>();
  }
  SECTION("misleading endpoint and deleted payload address operators")
  {
    check.template operator()<misleading_address, deleted_address>();
  }
}

TEST_CASE("Matching tokens do not permit descendant or sibling targets", "[references][gate2]")
{
  fixture f;
  data_cell_index_ptr target_cell;
  SECTION("descendant target") { target_cell = f.apa->make_child("slice", 0); }
  SECTION("sibling target") { target_cell = f.spill->make_child("apa", 2); }
  auto store = std::make_shared<product_store>(
    target_cell, gsl::not_null{&wires_creator}, gsl::not_null{&stage});
  store->add_product(wires_spec, std::vector<wire>{{.channel = 7}});
  auto const wires = store->get_handle<std::vector<wire>>(gsl::not_null{&wires_spec});
  wire_hits_t assns;
  assns.add(ref_to(wires, 0), ref<hit>::forward(bound_hit(f, 0)));
  f.add_association(std::move(assns));
  product_selectors ports;
  append_ports(ports, f.selector());
  ports[1].layer = target_cell->layer_name();
  auto r = make_retriever<association_retriever<wire_hits_t, 0>>(ports, 0);
  CHECK_THROWS_WITH(r.retrieve(std::tuple{message{.store = f.hits_store},
                                          message{.store = store},
                                          message{.store = f.hits_store}}),
                    ContainsSubstring("requires same-cell or ancestor-cell targets"));
}

TEST_CASE("RT-7: Resolution is bounded to one target product per side", "[references][gate2][RT-7]")
{
  fixture f;
  product_specification const other_hits_spec{
    hits_creator, "other_hits"_id, make_type_id<std::vector<hit>>()};
  f.hits_store->add_product(other_hits_spec, std::vector<hit>{{.peak = 4.0}});
  wire_hits_t assns;
  assns.add(ref_to(f.wires(), 0), ref<hit>::forward(bound_hit(f, 0)));
  assns.add(
    ref_to(f.wires(), 0),
    ref<hit>::forward({cell_coordinate{*f.apa}, product_locator::from(other_hits_spec, stage), 0}));
  f.add_association(std::move(assns));
  product_selectors ports;
  append_ports(ports, f.selector());
  SECTION("a single declared right product excludes the other row target")
  {
    auto r = make_retriever<association_retriever<wire_hits_t, 0>>(ports, 0);
    CHECK_THROWS_WITH(r.retrieve(f.messages()),
                      ContainsSubstring("right reference") &&
                        ContainsSubstring("does not point into the declared right target"));
  }
  SECTION("a broad right selector cannot select both products")
  {
    ports[2].suffix.reset();
    ports[2].type = make_type_id<std::vector<hit>>();
    auto r = make_retriever<association_retriever<wire_hits_t, 0>>(ports, 0);
    CHECK_THROWS_WITH(r.retrieve(f.messages()), ContainsSubstring("Multiple products found"));
  }
}

TEST_CASE("One-sided views resolve only the selected endpoint", "[references]")
{
  fixture f;
  auto const both = f.selector();

  SECTION("Right-side resolution uses two ports after an ordinary input")
  {
    using view = resolved_association_side<wire, hit, association_side::right>;
    using params = std::tuple<std::vector<hit> const&, view const&>;
    static_assert(port_layout<params>::offsets[1] == 1);
    static_assert(number_ports_for<params> == 3);

    auto const unknown_wire =
      element_token{cell_coordinate{*f.spill}, product_locator::from(wires_spec, other_stage), 99};
    auto const hit_token = bound_hit(f, 1);
    wire_hits_t assns;
    assns.add(ref<wire>::forward(unknown_wire), ref<hit>::forward(hit_token));
    f.add_association(std::move(assns));

    product_selectors ports;
    append_ports(ports, both.right_target);
    append_ports(
      ports, resolve<wire_hits_t, association_side::right>(both.association, both.right_target));
    populate_port_types<params>(ports);
    auto const& retrievers = form_input_arguments<params>(ports);
    auto const msg = message{.store = f.hits_store};
    auto const messages = std::tuple{msg, msg, msg};
    auto const hits = std::get<0>(retrievers).retrieve(messages);
    auto const resolved = std::get<1>(retrievers).retrieve(messages);
    REQUIRE(resolved.size() == 1);
    CHECK(resolved.rows()[0].left_token == unknown_wire);
    CHECK(resolved.rows()[0].right_token == hit_token);
    CHECK(resolved.rows()[0].target.get() == &hits->at(1));
  }

  SECTION("Left-side resolution checks an ancestor target without checking the right token")
  {
    using view = resolved_association_side<wire, hit, association_side::left>;
    using params = std::tuple<view const&>;
    auto const unknown_hit = bound_hit(f, 99);
    auto const wires = f.wires();
    auto const wire_ref = ref_to(wires, 0);
    wire_hits_t assns;
    assns.add(wire_ref, ref<hit>::forward(unknown_hit));
    f.add_association(std::move(assns));

    product_selectors ports;
    append_ports(ports,
                 resolve<wire_hits_t, association_side::left>(both.association, both.left_target));
    auto const [retriever] = form_input_arguments<params>(ports);
    auto const messages =
      std::tuple{message{.store = f.hits_store}, message{.store = f.wires_store}};
    auto const resolved = retriever.retrieve(messages);
    REQUIRE(resolved.size() == 1);
    CHECK(resolved.rows()[0].left_token == wire_ref.token());
    CHECK(resolved.rows()[0].right_token == unknown_hit);
    CHECK(resolved.rows()[0].target.get() == &wires->at(0));

    ports.clear();
    append_ports(
      ports, resolve<wire_hits_t, association_side::right>(both.association, both.right_target));
    using right_view = resolved_association_side<wire, hit, association_side::right>;
    auto const [right] = form_input_arguments<std::tuple<right_view const&>>(ports);
    auto const msg = message{.store = f.hits_store};
    CHECK_THROWS_WITH(right.retrieve(std::tuple{msg, msg}),
                      ContainsSubstring("right reference") && ContainsSubstring("out of range"));
  }
}

TEST_CASE("A guarded endpoint checks the original collection size before returning an element",
          "[references]")
{
  fixture f;
  auto origin = std::make_shared<std::string const>("current-job");
  auto wires = std::make_shared<product_store>(f.spill,
                                               gsl::not_null{&wires_creator},
                                               gsl::not_null{&stage},
                                               phlex::detail::products{},
                                               origin);
  wires->add_product(wires_spec, std::vector<wire>{{.channel = 7}, {.channel = 8}});
  auto const original = ref_to(wires->get_handle<std::vector<wire>>(gsl::not_null{&wires_spec}), 0);
  REQUIRE(original.guard() == reference_guard{"current-job", 2});

  using view = resolved_association_side<wire, hit, association_side::left>;
  auto const both = f.selector();
  auto const selection =
    resolve<wire_hits_t, association_side::left>(both.association, both.left_target);
  product_selectors ports;
  append_ports(ports, selection);
  auto const [retriever] = form_input_arguments<std::tuple<view const&>>(ports);

  auto guard = original.guard();
  REQUIRE(guard);
  guard->size = 3;
  wire_hits_t associations;
  associations.add(ref<wire>::forward(original.token(), guard),
                   ref<hit>::forward(bound_hit(f, 99)));
  f.add_association(std::move(associations));
  auto const messages = std::tuple{message{.store = f.hits_store}, message{.store = wires}};
  CHECK_THROWS_WITH(retriever.retrieve(messages),
                    ContainsSubstring("left target") &&
                      ContainsSubstring("collection size mismatch") &&
                      ContainsSubstring("expected 3, got 2"));
}
