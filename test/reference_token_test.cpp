#include "phlex/model/association.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/handle.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/model/reference_token.hpp"
#include "phlex/model/type_id.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <gsl/pointers>

#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

using namespace phlex;
using namespace phlex::experimental;
using namespace phlex::experimental::literals;
using Catch::Matchers::ContainsSubstring;

namespace {
  struct wire {
    int channel;
    bool operator==(wire const&) const = default;
  };
  struct hit {
    double peak;
    bool operator==(hit const&) const = default;
  };

  identifier const stage{"reco"};

  template <typename T>
  handle<T> make_handle(T const& product,
                        data_cell_index const& index,
                        product_specification const& spec)
  {
    return handle<T>{gsl::make_not_null(&product),
                     gsl::make_not_null(&index),
                     gsl::make_not_null(&spec),
                     gsl::make_not_null(&stage)};
  }
}

TEST_CASE("cell_coordinate round-trips a data_cell_index", "[references]")
{
  auto job = data_cell_index::job();
  auto run3 = job->make_child("run", 3);
  auto spill5 = run3->make_child("spill", 5);
  auto apa9 = spill5->make_child("apa", 9);

  cell_coordinate const job_coord{*job};
  CHECK(job_coord.is_job());
  CHECK(job_coord.depth() == 0);
  CHECK(job_coord.to_string() == "job");
  CHECK_THROWS(job_coord.layer_name());

  cell_coordinate const coord{*apa9};
  CHECK(coord.depth() == 3);
  CHECK(coord.layer_name() == "apa"_id);
  CHECK(coord.layers() == std::vector<identifier>{"run"_id, "spill"_id, "apa"_id});
  CHECK(coord.numbers() == std::vector<std::size_t>{3, 5, 9});
  CHECK(coord.to_string() == "job/run:3/spill:5/apa:9");

  SECTION("matching is exact on depth and numbers")
  {
    CHECK(coord.matches(*apa9));
    CHECK_FALSE(coord.matches(*spill5));
    CHECK_FALSE(coord.matches(*spill5->make_child("apa", 10)));
    CHECK_FALSE(coord.matches(*run3->make_child("spill", 6)->make_child("apa", 9)));
    CHECK(cell_coordinate{*spill5} == cell_coordinate{*run3->make_child("spill", 5)});
    CHECK(cell_coordinate{*spill5} != coord);
  }

  SECTION("ancestor-or-self relationship")
  {
    cell_coordinate const spill_coord{*spill5};
    CHECK(spill_coord.is_ancestor_or_self_of(*apa9));
    CHECK(spill_coord.is_ancestor_or_self_of(*spill5));
    CHECK(job_coord.is_ancestor_or_self_of(*apa9));
    CHECK_FALSE(coord.is_ancestor_or_self_of(*spill5));
    CHECK_FALSE(spill_coord.is_ancestor_or_self_of(*run3->make_child("spill", 6)));
    CHECK_FALSE(cell_coordinate{*job->make_child("subrun", 5)}.is_ancestor_or_self_of(*apa9));
  }

  SECTION("coordinates hash consistently")
  {
    CHECK(hash_value(coord) == hash_value(cell_coordinate{*apa9}));
    CHECK(hash_value(coord) != hash_value(cell_coordinate{*spill5}));
  }
}

TEST_CASE("product_locator is derived from a specification and a stage", "[references]")
{
  product_specification const spec{"plugin:find_hits", "hits", make_type_id<std::vector<hit>>()};
  auto const loc = product_locator::from(spec, stage);
  CHECK(loc.creator == node_name{"plugin:find_hits"});
  CHECK(loc.suffix == "hits"_id);
  CHECK(loc.stage == stage);
  CHECK(loc.to_string() == "plugin:find_hits/hits@reco");
  CHECK(hash_value(loc) == hash_value(product_locator::from(spec, stage)));
  CHECK(hash_value(loc) != hash_value(product_locator::from(spec, "other"_id)));
}

TEST_CASE("Minting element and whole-product references from handles", "[references]")
{
  auto apa = data_cell_index::job()->make_child("spill", 1)->make_child("apa", 2);
  std::vector<wire> const wires{{.channel = 10}, {.channel = 11}};
  product_specification const wire_spec{"wires", "", make_type_id<std::vector<wire>>()};
  auto const wires_h = make_handle(wires, *apa, wire_spec);

  SECTION("element reference")
  {
    auto r = ref_to(wires_h, 1);
    static_assert(std::same_as<decltype(r), ref<wire>>);
    REQUIRE(r.is_bound());
    CHECK_FALSE(r.is_local());
    auto const& t = r.token();
    CHECK(t.element == 1);
    CHECK_FALSE(t.is_whole_product());
    CHECK(t.cell == cell_coordinate{*apa});
    CHECK(t.product == product_locator::from(wire_spec, stage));
    CHECK(t.to_string() == "wires/@reco [1] in job/spill:1/apa:2");
    CHECK(r == ref<wire>::element_of(wires_h, 1));
    CHECK(r != ref_to(wires_h, 0));
  }

  SECTION("whole-product reference")
  {
    auto r = ref_to(wires_h);
    static_assert(std::same_as<decltype(r), ref<std::vector<wire>>>);
    REQUIRE(r.is_bound());
    CHECK(r.token().is_whole_product());
    CHECK(r.token().to_string() == "wires/@reco in job/spill:1/apa:2");
  }

  SECTION("forwarding a token preserves identity")
  {
    auto const original = ref_to(wires_h, 0);
    auto forwarded = ref<wire>::forward(original.token());
    CHECK(forwarded == original);
  }

  SECTION("tokens are hashable and comparable")
  {
    std::unordered_set<element_token> tokens;
    tokens.insert(ref_to(wires_h, 0).token());
    tokens.insert(ref_to(wires_h, 1).token());
    tokens.insert(ref_to(wires_h, 0).token());
    CHECK(tokens.size() == 2);
    CHECK(ref_to(wires_h, 0).token() < ref_to(wires_h, 1).token());
  }

  SECTION("an element index outside the collection is rejected")
  {
    CHECK_NOTHROW(ref_to(wires_h, wires.size() - 1));
    CHECK_THROWS_WITH(ref_to(wires_h, wires.size()),
                      ContainsSubstring("wires/@reco [2] in job/spill:1/apa:2") &&
                        ContainsSubstring("out of range (size 2)"));
    CHECK_THROWS_AS(ref<wire>::element_of(wires_h, 7), std::runtime_error);

    std::vector<wire> const no_wires;
    auto const empty_h = make_handle(no_wires, *apa, wire_spec);
    CHECK_THROWS_WITH(ref_to(empty_h, 0), ContainsSubstring("out of range (size 0)"));
  }

  SECTION("a forwarded token is not checked")
  {
    auto token = ref_to(wires_h, 0).token();
    token.element = 7;
    CHECK(ref<wire>::forward(token).token().element == 7);
  }
}

TEST_CASE("Local references are bound after the fact", "[references]")
{
  auto r = local<hit>(4);
  REQUIRE(r.is_local());
  CHECK_FALSE(r.is_bound());
  CHECK(r.local_target().element == 4);
  CHECK_FALSE(r.local_target().slot.has_value());
  CHECK_THROWS(r.token());

  auto with_slot = local<hit>(4, 1);
  CHECK(with_slot.local_target().slot == 1);
  CHECK(with_slot != r);

  auto whole = local_product<std::vector<hit>>();
  CHECK(whole.is_local());
  CHECK_FALSE(whole.local_target().element.has_value());

  auto apa = data_cell_index::job()->make_child("spill", 1)->make_child("apa", 2);
  product_specification const hit_spec{"find_hits", "hits", make_type_id<std::vector<hit>>()};
  r.bind(cell_coordinate{*apa}, product_locator::from(hit_spec, stage));
  REQUIRE(r.is_bound());
  CHECK(r.token().element == 4);
  CHECK(r.token().product.suffix == "hits"_id);
  CHECK_THROWS(r.local_target());
}

TEST_CASE("association records rows with and without payload", "[references]")
{
  auto apa = data_cell_index::job()->make_child("spill", 1)->make_child("apa", 2);
  std::vector<wire> const wires{{.channel = 10}, {.channel = 11}};
  product_specification const wire_spec{"wires", "", make_type_id<std::vector<wire>>()};
  auto const wires_h = make_handle(wires, *apa, wire_spec);

  SECTION("without payload")
  {
    association<wire, hit> assns;
    static_assert(not decltype(assns)::has_payload);
    CHECK(assns.empty());
    assns.add(ref_to(wires_h, 0), local<hit>(0));
    assns.add(ref_to(wires_h, 0), local<hit>(1));
    assns.add(ref_to(wires_h, 1), local<hit>(2));
    CHECK(assns.size() == 3);
    CHECK_FALSE(assns.fully_bound());

    std::size_t bound = 0;
    product_specification const hit_spec{"find_hits", "hits", make_type_id<std::vector<hit>>()};
    assns.bind_local(
      [](local_reference const&) -> element_token {
        throw std::logic_error("No local left references expected");
      },
      [&](local_reference const& l) {
        ++bound;
        return element_token{
          cell_coordinate{*apa}, product_locator::from(hit_spec, stage), l.element};
      });
    CHECK(bound == 3);
    CHECK(assns.fully_bound());
    CHECK(assns.rows()[2].right.token().element == 2);
    CHECK(assns.rows()[2].left.token().element == 1);
    CHECK(std::ranges::distance(assns.begin(), assns.end()) == 3);
  }

  SECTION("with payload")
  {
    association<wire, hit, double> assns;
    static_assert(decltype(assns)::has_payload);
    assns.add(ref_to(wires_h, 0), local<hit>(0), 0.75);
    REQUIRE(assns.size() == 1);
    CHECK(assns.rows()[0].data == 0.75);
    CHECK(assns.rows()[0] == assns.rows()[0]);
  }

  SECTION("already-bound associations are unchanged by binding")
  {
    association<wire, wire> assns;
    assns.add(ref_to(wires_h, 0), ref_to(wires_h, 1));
    CHECK(assns.fully_bound());
    auto unexpected_local = [](local_reference const&) -> element_token {
      throw std::logic_error("Already-bound references must not invoke binding callbacks");
    };
    assns.bind_local(unexpected_local, unexpected_local);
    CHECK(assns.rows()[0].left.token().element == 0);
    CHECK(assns.rows()[0].right.token().element == 1);
  }
}

// ==================================================================================================
// Gate2-local tests for UNQUALIFIED creator and EXPLICIT EMPTY suffix
// ==================================================================================================

namespace gate2_tests {

  // Test fixture with UNQUALIFIED creator and empty suffix
  identifier const gate2_stage{"reco"};

  TEST_CASE("Local reference with UNQUALIFIED creator and EXPLICIT EMPTY suffix",
            "[references][gate2]")
  {
    auto apa = data_cell_index::job()->make_child("spill", 1)->make_child("apa", 2);

    // UNQUALIFIED creator (no plugin), EXPLICIT EMPTY suffix
    product_specification const spec{
      node_name{std::nullopt, "creator"_id}, empty_string{}, make_type_id<std::vector<hit>>()};
    std::vector<hit> const hits{{.peak = 1.0}, {.peak = 2.0}};
    auto const hits_h = make_handle(hits, *apa, spec);

    SECTION("element reference preserves absent plugin and empty suffix")
    {
      auto r = ref_to(hits_h, 0);
      REQUIRE(r.is_bound());
      auto const& t = r.token();
      CHECK(t.product.creator.plugin() == std::nullopt);
      CHECK(t.product.suffix.empty());
      CHECK(t.element == 0);
      CHECK(t.cell == cell_coordinate{*apa});
      CHECK(t.product.stage == gate2_stage);
    }

    SECTION("whole-product reference preserves absent plugin and empty suffix")
    {
      auto r = ref_to(hits_h);
      REQUIRE(r.is_bound());
      auto const& t = r.token();
      CHECK(t.product.creator.plugin() == std::nullopt);
      CHECK(t.product.suffix.empty());
      CHECK(t.is_whole_product());
    }

    SECTION("forwarded token with UNQUALIFIED creator and empty suffix preserves identity")
    {
      auto const original = ref_to(hits_h, 1);
      auto forwarded = ref<hit>::forward(original.token());
      auto const& ft = forwarded.token();
      CHECK(ft.product.creator.plugin() == std::nullopt);
      CHECK(ft.product.suffix.empty());
      CHECK(ft == original.token());
    }
  }

  TEST_CASE("Equal empty-suffix locators have hash equality", "[references][gate2]")
  {
    auto apa = data_cell_index::job()->make_child("spill", 1)->make_child("apa", 2);

    // Two specifications with UNQUALIFIED creator and EXPLICIT EMPTY suffix
    product_specification const spec1{
      node_name{std::nullopt, "creator"_id}, empty_string{}, make_type_id<std::vector<hit>>()};
    product_specification const spec2{
      node_name{std::nullopt, "creator"_id}, empty_string{}, make_type_id<std::vector<hit>>()};

    std::vector<hit> const hits{{.peak = 1.0}};
    auto const h1 = make_handle(hits, *apa, spec1);
    auto const h2 = make_handle(hits, *apa, spec2);

    auto r1 = ref_to(h1, 0);
    auto r2 = ref_to(h2, 0);

    // Locators should be equal
    CHECK(r1.token().product == r2.token().product);

    // Hash values should match
    CHECK(hash_value(r1.token().product) == hash_value(r2.token().product));
    CHECK(hash_value(r1.token()) == hash_value(r2.token()));

    // Tokens should be equal (same cell, same locator, same element)
    CHECK(r1.token() == r2.token());
  }

  TEST_CASE("Independent-job local references have distinct identity not globally inferred",
            "[references][gate2]")
  {
    auto spill1 = data_cell_index::job()->make_child("spill", 1);
    auto spill2 = data_cell_index::job()->make_child("spill", 2);

    // Same UNQUALIFIED creator and EXPLICIT EMPTY suffix in different cells
    product_specification const spec{
      node_name{std::nullopt, "creator"_id}, empty_string{}, make_type_id<std::vector<hit>>()};
    std::vector<hit> const hits1{{.peak = 1.0}};
    std::vector<hit> const hits2{{.peak = 2.0}};

    auto const h1 = make_handle(hits1, *spill1, spec);
    auto const h2 = make_handle(hits2, *spill2, spec);

    auto r1 = ref_to(h1, 0);
    auto r2 = ref_to(h2, 0);

    // Same locator but different cells -> different tokens
    CHECK(r1.token().product == r2.token().product);
    CHECK(r1.token().cell != r2.token().cell);
    CHECK(r1.token() != r2.token());

    // Independent local references in same cell with no slot have distinct identity
    auto local1 = local<hit>(5);
    auto local2 = local<hit>(5);
    auto local3 = local<hit>(5, std::nullopt);

    // All have same element, no slot -> compare as locals, not tokens
    CHECK(local1.local_target() == local2.local_target());
    CHECK(local1.local_target() == local3.local_target());

    // After binding to different products, tokens become distinct
    product_specification const spec1{
      node_name{std::nullopt, "creator1"_id}, empty_string{}, make_type_id<std::vector<hit>>()};
    product_specification const spec2{
      node_name{std::nullopt, "creator2"_id}, empty_string{}, make_type_id<std::vector<hit>>()};

    local1.bind(cell_coordinate{*spill1}, product_locator::from(spec1, gate2_stage));
    local2.bind(cell_coordinate{*spill2}, product_locator::from(spec2, gate2_stage));

    CHECK(local1.token() != local2.token());
    CHECK(local1.token().product != local2.token().product);
  }

  TEST_CASE("Association with UNQUALIFIED creator and empty suffix binds correctly",
            "[references][gate2]")
  {
    auto apa = data_cell_index::job()->make_child("spill", 1)->make_child("apa", 2);

    product_specification const wire_spec{
      node_name{std::nullopt, "wires"_id}, empty_string{}, make_type_id<std::vector<wire>>()};
    product_specification const hit_spec{
      node_name{std::nullopt, "hits"_id}, empty_string{}, make_type_id<std::vector<hit>>()};

    std::vector<wire> const wires{{.channel = 10}, {.channel = 11}};
    auto const wires_h = make_handle(wires, *apa, wire_spec);

    association<wire, hit> assns;
    assns.add(ref_to(wires_h, 0), local<hit>(0));
    assns.add(ref_to(wires_h, 1), local<hit>(1));

    // Bind with local references having UNQUALIFIED creator and empty suffix
    assns.bind_local(
      [](local_reference const&) -> element_token {
        throw std::logic_error("No local left references expected");
      },
      [&](local_reference const& l) {
        return element_token{
          cell_coordinate{*apa}, product_locator::from(hit_spec, gate2_stage), l.element};
      });

    CHECK(assns.fully_bound());
    CHECK(assns.rows()[0].left.token().product.creator.plugin() == std::nullopt);
    CHECK(assns.rows()[0].left.token().product.suffix.empty());
    CHECK(assns.rows()[0].right.token().product.creator.plugin() == std::nullopt);
    CHECK(assns.rows()[0].right.token().product.suffix.empty());
    CHECK(assns.rows()[0].right.token().element == 0);
    CHECK(assns.rows()[1].right.token().element == 1);
  }

  TEST_CASE("Product locator with UNQUALIFIED creator and empty suffix formats correctly",
            "[references][gate2]")
  {
    auto apa = data_cell_index::job()->make_child("spill", 1)->make_child("apa", 2);

    product_specification const spec{
      node_name{std::nullopt, "creator"_id}, empty_string{}, make_type_id<std::vector<hit>>()};

    auto loc = product_locator::from(spec, gate2_stage);

    CHECK(loc.creator.plugin() == std::nullopt);
    CHECK(loc.suffix.empty());
    CHECK(loc.stage == gate2_stage);

    // Format: algorithm@stage (plugin absent, suffix empty)
    CHECK(loc.to_string() == "creator/@reco");
  }

  TEST_CASE("Hash of product locator with UNQUALIFIED creator and empty suffix is consistent",
            "[references][gate2]")
  {
    product_specification const spec{
      node_name{std::nullopt, "creator"_id}, empty_string{}, make_type_id<std::vector<hit>>()};

    auto loc1 = product_locator::from(spec, gate2_stage);
    auto loc2 = product_locator::from(spec, gate2_stage);

    // Same specification and stage -> same locator -> same hash
    CHECK(hash_value(loc1) == hash_value(loc2));

    // Different stage -> different hash
    identifier const other_stage{"other"};
    auto loc3 = product_locator::from(spec, other_stage);
    CHECK(hash_value(loc1) != hash_value(loc3));

    // Different algorithm -> different hash
    product_specification const other_spec{
      node_name{std::nullopt, "other"_id}, empty_string{}, make_type_id<std::vector<hit>>()};
    auto loc4 = product_locator::from(other_spec, gate2_stage);
    CHECK(hash_value(loc1) != hash_value(loc4));
  }

  TEST_CASE("Empty suffix token hashes match independent of plugin presence", "[references][gate2]")
  {
    auto apa = data_cell_index::job()->make_child("spill", 1)->make_child("apa", 2);

    product_specification const unqualified_spec{
      node_name{std::nullopt, "creator"_id}, empty_string{}, make_type_id<std::vector<hit>>()};
    product_specification const qualified_spec{
      node_name{"plugin"_id, "creator"_id}, empty_string{}, make_type_id<std::vector<hit>>()};

    std::vector<hit> const hits{{.peak = 1.0}};
    auto const h_unq = make_handle(hits, *apa, unqualified_spec);
    auto const h_q = make_handle(hits, *apa, qualified_spec);

    auto r_unq = ref_to(h_unq, 0);
    auto r_q = ref_to(h_q, 0);

    // Different plugins -> different locators
    CHECK(r_unq.token().product.creator.plugin() == std::nullopt);
    CHECK(r_q.token().product.creator.plugin().has_value());

    // Different hashes due to plugin
    CHECK(hash_value(r_unq.token()) != hash_value(r_q.token()));

    // But same suffix (empty) -> same suffix hash
    CHECK(r_unq.token().product.suffix.hash() == r_q.token().product.suffix.hash());
    CHECK(r_unq.token().product.suffix.empty());
    CHECK(r_q.token().product.suffix.empty());
  }

} // namespace gate2_tests

TEST_CASE("A data cell coordinate is recovered from its text", "[references]")
{
  auto const job = data_cell_index::job();
  auto const apa = job->make_child("spill", 12)->make_child("apa", 0);

  for (auto const* index : {job.get(), apa->parent().get(), apa.get()}) {
    cell_coordinate const coordinate{*index};
    CAPTURE(coordinate.to_string());
    CHECK(cell_coordinate::parse(coordinate.to_string()) == coordinate);
  }
  CHECK(cell_coordinate::parse("job").is_job());
  CHECK(cell_coordinate::parse("job/spill:12/apa:0").matches(*apa));

  for (auto const* text : {"",
                           "spill:1",
                           "job/",
                           "job/spill",
                           "job/spill:",
                           "job/spill:x",
                           "job/spill:1x",
                           "job/spill:-1",
                           "job/:1",
                           "job/1spill:1",
                           "job/spill:1/",
                           "jobs/spill:1",
                           "job spill:1"}) {
    CAPTURE(text);
    CHECK_THROWS_WITH(cell_coordinate::parse(text),
                      ContainsSubstring("Invalid data cell coordinate"));
  }
  CHECK_THROWS_AS(cell_coordinate::parse("job/spill:1/"), std::invalid_argument);
}
