#include "phlex/model/association.hpp"
#include "phlex/model/association_columns.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/handle.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/model/products.hpp"
#include "phlex/model/reference_token.hpp"
#include "phlex/model/type_id.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <gsl/pointers>

#include <cstddef>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <utility>
#include <variant>
#include <vector>

using namespace phlex;
using namespace phlex::experimental;
using Catch::Matchers::ContainsSubstring;

namespace {
  struct wire {
    int channel;
  };
  struct hit {
    double peak;
  };

  using wire_hits_t = association<wire, hit, double>;
  using wire_hit_pairs_t = association<wire, hit>;
  using element_indices = std::vector<reference_column::element_index>;

  identifier const stage{"reco"};

  template <typename T>
  handle<T> make_handle(T const& product,
                        data_cell_index const& index,
                        product_specification const& spec)
  {
    return handle<T>{gsl::make_not_null(&product),
                     gsl::make_not_null(&index),
                     gsl::make_not_null(&spec),
                     gsl::make_not_null(&stage),
                     "example-job"};
  }

  // Wires in a spill and hits in one of its APAs, as the hit finder would see them.
  struct fixture {
    data_cell_index_ptr spill{data_cell_index::job()->make_child("spill", 1)};
    data_cell_index_ptr apa{spill->make_child("apa", 2)};
    std::vector<wire> wires{{.channel = 10}, {.channel = 11}, {.channel = 12}};
    std::vector<hit> hits{{.peak = 1.}, {.peak = 2.}, {.peak = 3.}, {.peak = 4.}};
    product_specification wire_spec{"readout:wires", "wires", make_type_id<std::vector<wire>>()};
    product_specification hit_spec{"find_hits", "hits", make_type_id<std::vector<hit>>()};

    handle<std::vector<wire>> wires_h() const { return make_handle(wires, *spill, wire_spec); }
    handle<std::vector<hit>> hits_h() const { return make_handle(hits, *apa, hit_spec); }
    bound_target wire_target() const
    {
      return {cell_coordinate{*spill},
              product_locator::from(wire_spec, stage),
              reference_guard{"example-job", wires.size()}};
    }
    bound_target hit_target() const
    {
      return {cell_coordinate{*apa},
              product_locator::from(hit_spec, stage),
              reference_guard{"example-job", hits.size()}};
    }
  };
}

TEST_CASE("An association stores one target per product and one index per pair", "[references]")
{
  fixture const f;
  wire_hits_t assns;
  assns.add(ref_to(f.wires_h(), 0), ref_to(f.hits_h(), 0), 0.25);
  assns.add(ref_to(f.wires_h(), 0), ref_to(f.hits_h(), 1), 0.5);
  assns.add(ref_to(f.wires_h(), 2), ref_to(f.hits_h(), 3), 0.75);

  association_columns const& columns = assns;
  REQUIRE(columns.size() == 3);
  CHECK(columns.fully_bound());

  auto const& left = columns.left_column();
  REQUIRE(left.targets().size() == 1);
  CHECK(std::get<bound_target>(left.targets().front()) == f.wire_target());
  CHECK(left.target_of() == std::vector<std::size_t>{0, 0, 0});
  CHECK(left.elements() == element_indices{0, 0, 2});

  auto const& right = columns.right_column();
  REQUIRE(right.targets().size() == 1);
  CHECK(std::get<bound_target>(right.targets().front()) == f.hit_target());
  CHECK(right.elements() == element_indices{0, 1, 3});

  SECTION("the payload column is reachable without the association's type")
  {
    auto const payload = columns.payload_column();
    REQUIRE(payload.address != nullptr);
    REQUIRE(payload.type != nullptr);
    REQUIRE(*payload.type == typeid(std::vector<double>));
    CHECK(*static_cast<std::vector<double> const*>(payload.address) ==
          std::vector{0.25, 0.5, 0.75});
  }

  SECTION("rows are assembled from the columns")
  {
    auto const rows = assns.rows();
    REQUIRE(rows.size() == 3);
    CHECK_FALSE(rows.empty());
    CHECK(rows[2].left == ref_to(f.wires_h(), 2));
    CHECK(rows[2].right == ref_to(f.hits_h(), 3));
    CHECK(rows[2].data == 0.75);
    CHECK(rows[1] == rows[1]);
    CHECK_FALSE(rows[0] == rows[1]);

    // A token taken from a temporary row is a value, so it outlives the row.
    auto const& token = assns.rows()[1].right.token();
    CHECK(token == ref_to(f.hits_h(), 1).token());

    std::size_t count = 0;
    double total = 0.;
    for (auto const& row : assns) {
      ++count;
      total += row.data;
    }
    CHECK(count == 3);
    CHECK(total == 1.5);
  }

  SECTION("a row refers to the stored payload")
  {
    auto const* stored = static_cast<std::vector<double> const*>(columns.payload_column().address);
    CHECK(&assns.rows()[1].data == &(*stored)[1]);
  }
}

TEST_CASE("An association without a payload has no payload column", "[references]")
{
  fixture const f;
  wire_hit_pairs_t pairs;
  pairs.add(ref_to(f.wires_h(), 1), ref_to(f.hits_h(), 2));

  association_columns const& columns = pairs;
  CHECK(columns.payload_column().address == nullptr);
  CHECK(columns.payload_column().type == nullptr);
  CHECK(pairs.rows()[0].left.token().element == 1);
  CHECK(&pairs.rows()[0].data == &pairs.rows()[0].data);
}

TEST_CASE("Different targets on one side are stored once each", "[references]")
{
  fixture const f;
  auto const other_apa = f.spill->make_child("apa", 3);
  auto const other_hits_h = make_handle(f.hits, *other_apa, f.hit_spec);

  wire_hit_pairs_t pairs;
  pairs.add(ref_to(f.wires_h(), 0), ref_to(f.hits_h(), 0));
  pairs.add(ref_to(f.wires_h(), 0), ref_to(other_hits_h, 1));
  pairs.add(ref_to(f.wires_h(), 1), ref_to(f.hits_h(), 2));

  auto const& right = pairs.right_column();
  CHECK(right.targets().size() == 2);
  CHECK(right.target_of() == std::vector<std::size_t>{0, 1, 0});
  CHECK(pairs.rows()[1].right == ref_to(other_hits_h, 1));
}

TEST_CASE("Whole-product and local references keep their meaning in the columns", "[references]")
{
  fixture const f;

  SECTION("whole-product reference")
  {
    association<std::vector<wire>, hit> assns;
    assns.add(ref_to(f.wires_h()), ref_to(f.hits_h(), 1));
    CHECK(assns.left_column().elements() == element_indices{reference_column::no_element});
    CHECK(assns.rows()[0].left == ref_to(f.wires_h()));
    CHECK(assns.rows()[0].left.token().is_whole_product());
  }

  SECTION("local references")
  {
    wire_hit_pairs_t pairs;
    pairs.add(ref_to(f.wires_h(), 0), local<hit>(3));
    pairs.add(ref_to(f.wires_h(), 1), local<hit>(1, 4));
    CHECK_FALSE(pairs.fully_bound());
    CHECK(pairs.right_column().is_local(0));
    CHECK(pairs.rows()[0].right == local<hit>(3));
    CHECK(pairs.rows()[1].right == local<hit>(1, 4));
    CHECK(pairs.rows()[1].right.local_target() == local_reference{.slot = 4, .element = 1});

    SECTION("binding replaces the local targets")
    {
      auto const target = f.hit_target();
      pairs.bind_local(
        [](local_reference const&) -> element_token {
          throw std::logic_error("The left side has no local references.");
        },
        [&target](local_reference const& l) {
          return guarded_reference{{target.cell, target.product, l.element}, target.guard};
        });
      REQUIRE(pairs.fully_bound());
      auto const& right = pairs.right_column();
      REQUIRE(right.targets().size() == 1);
      CHECK(std::get<bound_target>(right.targets().front()) == target);
      CHECK(right.elements() == element_indices{3, 1});
      CHECK(pairs.rows()[0].right == ref_to(f.hits_h(), 3));
    }
  }

  SECTION("the reserved element index is rejected and leaves the association unchanged")
  {
    auto token = ref_to(f.hits_h(), 0).token();
    token.element = std::numeric_limits<std::uint64_t>::max();
    wire_hits_t assns;
    assns.add(ref_to(f.wires_h(), 0), ref_to(f.hits_h(), 0), 0.25);
    CHECK_THROWS_AS(assns.add(ref_to(f.wires_h(), 1), ref<hit>::forward(token), 0.5),
                    std::length_error);
    CHECK(assns.size() == 1);
    CHECK(assns.left_column().size() == 1);
    CHECK(assns.right_column().size() == 1);
    CHECK(static_cast<std::vector<double> const*>(assns.payload_column().address)->size() == 1);
  }
}

TEST_CASE("An erased product exposes association columns", "[references]")
{
  fixture const f;
  wire_hits_t assns;
  assns.add(ref_to(f.wires_h(), 1), ref_to(f.hits_h(), 2), 0.5);

  auto const association_product = product_for(std::move(assns));
  auto const* columns = association_product->as_association();
  REQUIRE(columns != nullptr);
  CHECK(columns == association_product->address());
  CHECK(columns->left_column().elements() == element_indices{1});

  auto const other_product = product_for(std::vector<int>{1, 2, 3});
  CHECK(other_product->as_association() == nullptr);
}

TEST_CASE("An association is laid out for writing", "[references]")
{
  fixture const f;
  wire_hits_t assns;
  assns.add(ref_to(f.wires_h(), 0), ref_to(f.hits_h(), 1), 0.25);
  assns.add(ref_to(f.wires_h(), 2), ref_to(f.hits_h(), 3), 0.75);

  auto const layout = layout_for_writing(assns, *f.apa, "find_hits/wire_hits");
  CHECK(layout.targets == std::vector<std::string>{"phlex-association/2",
                                                   "readout:wires",
                                                   "wires",
                                                   "reco",
                                                   "job/spill:1",
                                                   "example-job",
                                                   "3",
                                                   "find_hits",
                                                   "hits",
                                                   "reco",
                                                   "job/spill:1/apa:2",
                                                   "example-job",
                                                   "4"});
  CHECK(layout.targets.size() == 1 + 2 * association_layout::strings_per_target);
  CHECK(layout.left.get() == &assns.left_column().elements());
  CHECK(layout.right.get() == &assns.right_column().elements());
  CHECK(layout.payload.address == assns.payload_column().address);
  REQUIRE(layout.payload.type != nullptr);
  CHECK(*layout.payload.type == typeid(std::vector<double>));

  SECTION("an empty association has no targets to describe")
  {
    wire_hits_t const empty;
    auto const empty_layout = layout_for_writing(empty, *f.apa, "find_hits/wire_hits");
    CHECK(empty_layout.targets == std::vector<std::string>{"phlex-association/2"});
    CHECK(empty_layout.left->empty());
    CHECK(empty_layout.right->empty());
  }
}

TEST_CASE("Associations that cannot be represented are not laid out for writing", "[references]")
{
  fixture const f;
  auto const* const name = "find_hits/wire_hits";

  SECTION("unbound local reference")
  {
    wire_hit_pairs_t pairs;
    pairs.add(ref_to(f.wires_h(), 0), local<hit>(0));
    CHECK_THROWS_WITH(layout_for_writing(pairs, *f.apa, name),
                      ContainsSubstring("Cannot write association find_hits/wire_hits") &&
                        ContainsSubstring("unbound local references"));
  }

  SECTION("whole-product reference")
  {
    association<std::vector<wire>, hit> assns;
    assns.add(ref_to(f.wires_h()), ref_to(f.hits_h(), 1));
    CHECK_THROWS_WITH(layout_for_writing(assns, *f.apa, name),
                      ContainsSubstring("Cannot write association find_hits/wire_hits") &&
                        ContainsSubstring("left side contains a whole-product reference"));
  }

  SECTION("two targets on one side")
  {
    product_specification const other_spec{"other_hits", "hits", make_type_id<std::vector<hit>>()};
    auto const other_hits_h = make_handle(f.hits, *f.apa, other_spec);
    wire_hit_pairs_t pairs;
    pairs.add(ref_to(f.wires_h(), 0), ref_to(f.hits_h(), 0));
    pairs.add(ref_to(f.wires_h(), 1), ref_to(other_hits_h, 1));
    CHECK_THROWS_WITH(layout_for_writing(pairs, *f.apa, name),
                      ContainsSubstring("Cannot write association find_hits/wire_hits") &&
                        ContainsSubstring("right references point into 2 different products"));
  }

  SECTION("target outside the association's cell and its ancestors")
  {
    wire_hit_pairs_t pairs;
    pairs.add(ref_to(f.wires_h(), 0), ref_to(f.hits_h(), 0));
    // The hits are in an APA, so they are a descendant-cell target for a spill association.
    CHECK_THROWS_WITH(layout_for_writing(pairs, *f.spill, name),
                      ContainsSubstring("Cannot write association find_hits/wire_hits") &&
                        ContainsSubstring("right target find_hits/hits@reco") &&
                        ContainsSubstring("job/spill:1/apa:2") &&
                        ContainsSubstring("nor one of its ancestors"));
  }

  SECTION("bare forwarded token has no origin")
  {
    wire_hit_pairs_t pairs;
    pairs.add(ref<wire>::forward(ref_to(f.wires_h(), 0).token()), ref_to(f.hits_h(), 0));
    CHECK_THROWS_WITH(layout_for_writing(pairs, *f.apa, name),
                      ContainsSubstring("left target") &&
                        ContainsSubstring("has no known producing-job origin"));
  }
}

TEST_CASE("An association is rebuilt from what was laid out for writing", "[references]")
{
  fixture const f;
  auto const* const name = "find_hits/wire_hits";
  wire_hits_t assns;
  assns.add(ref_to(f.wires_h(), 0), ref_to(f.hits_h(), 1), 0.25);
  assns.add(ref_to(f.wires_h(), 2), ref_to(f.hits_h(), 3), 0.75);
  auto const layout = layout_for_writing(assns, *f.apa, name);
  std::vector const payloads{0.25, 0.75};

  SECTION("with a payload")
  {
    auto const restored =
      wire_hits_t::from_stored(layout.targets, *layout.left, *layout.right, payloads, name);
    REQUIRE(restored.size() == assns.size());
    CHECK(restored.fully_bound());
    for (std::size_t i = 0; i != assns.size(); ++i) {
      CHECK(restored.rows()[i] == assns.rows()[i]);
    }
    CHECK(std::get<bound_target>(restored.left_column().targets().front()) == f.wire_target());
    CHECK(std::get<bound_target>(restored.right_column().targets().front()) == f.hit_target());
  }

  SECTION("without a payload")
  {
    auto const restored =
      wire_hit_pairs_t::from_stored(layout.targets, *layout.left, *layout.right, name);
    REQUIRE(restored.size() == 2);
    CHECK(restored.rows()[1].left == ref_to(f.wires_h(), 2));
    CHECK(restored.rows()[1].right == ref_to(f.hits_h(), 3));
  }

  SECTION("with no pairs")
  {
    wire_hits_t const empty;
    auto const empty_layout = layout_for_writing(empty, *f.apa, name);
    auto const restored = wire_hits_t::from_stored(empty_layout.targets, {}, {}, {}, name);
    CHECK(restored.empty());
    CHECK(restored.left_column().targets().empty());
  }

  SECTION("with a target that has an empty suffix")
  {
    product_specification const unnamed_spec{
      "find_hits", empty_string{}, make_type_id<std::vector<hit>>()};
    auto const unnamed_hits_h = make_handle(f.hits, *f.apa, unnamed_spec);
    wire_hit_pairs_t pairs;
    pairs.add(ref_to(f.wires_h(), 1), ref_to(unnamed_hits_h, 2));
    auto const pairs_layout = layout_for_writing(pairs, *f.apa, name);
    auto const restored = wire_hit_pairs_t::from_stored(
      pairs_layout.targets, *pairs_layout.left, *pairs_layout.right, name);
    CHECK(restored.rows()[0] == pairs.rows()[0]);
  }
}

TEST_CASE("Stored columns that do not describe an association are refused", "[references]")
{
  fixture const f;
  auto const* const name = "find_hits/wire_hits";
  wire_hits_t assns;
  assns.add(ref_to(f.wires_h(), 0), ref_to(f.hits_h(), 1), 0.25);
  auto const layout = layout_for_writing(assns, *f.apa, name);
  using indices = element_indices;
  auto const refused = [&](std::vector<std::string> const& targets,
                           indices left,
                           indices right,
                           std::vector<double> payloads,
                           std::string const& reason) {
    CHECK_THROWS_WITH(wire_hits_t::from_stored(
                        targets, std::move(left), std::move(right), std::move(payloads), name),
                      ContainsSubstring("Cannot read association find_hits/wire_hits") &&
                        ContainsSubstring(reason));
  };

  auto other_version = layout.targets;
  other_version.front() = "phlex-association/1";
  refused(other_version, {0}, {1}, {0.25}, "its layout is \"phlex-association/1\"");
  refused({}, {0}, {1}, {0.25}, "its layout is \"\"");

  refused(layout.targets, {0, 1}, {1}, {0.25, 0.5}, "2 left references and 1 right references");
  refused(layout.targets, {0}, {1}, {}, "0 payload values for 1 left references");
  refused(layout.targets, {}, {}, {}, "it has no pairs but describes targets");

  auto too_short = layout.targets;
  too_short.pop_back();
  refused(too_short, {0}, {1}, {0.25}, "its target description has 11 entries instead of 12");

  auto invalid_size = layout.targets;
  invalid_size.back() = "-1";
  refused(invalid_size,
          {0},
          {1},
          {0.25},
          "expected a producing-job origin and a nonnegative collection size");

  refused(layout.targets,
          {reference_column::no_element},
          {1},
          {0.25},
          "its left index column contains the value reserved for whole-product references");

  auto bad_cell = layout.targets;
  bad_cell.back() = "spill:1";
  refused(bad_cell, {0}, {1}, {0.25}, "its right target is not valid");

  auto bad_creator = layout.targets;
  bad_creator[1] = "not a name";
  refused(bad_creator, {0}, {1}, {0.25}, "its left target is not valid");
}
