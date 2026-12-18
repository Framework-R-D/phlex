// Copyright (C) 2025 ...

// Phlex plugin that provides wires and finds hits on them, recording which wire each hit
// came from in an association. FORM output jobs write the hits and the association.

#include "association_example.hpp"
#include "form/association_source_type.hpp"
#include "phlex/configuration.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/core/reference_resolution.hpp"
#include "phlex/core/resolved_association.hpp"
#include "phlex/model/association.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/handle.hpp"
#include "phlex/model/reference_token.hpp"
#include "phlex/model/type_id.hpp"
#include "phlex/module.hpp"
#include "phlex/source.hpp"

#include <atomic>
#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace phlex;
using namespace phlex::experimental;

namespace {
  using wire_hits_t = association<int, double, double>;
  using resolved_hits_t = resolved_association_side<int, double, association_side::right, double>;
  using resolved_wires_t = resolved_association_side<int, double, association_side::left, double>;

  std::tuple<std::vector<double>, wire_hits_t> find_hits(handle<std::vector<int>> wires)
  {
    auto example = form::test::example_for(wires.data_cell_index().number());
    if (*wires != example.wires) {
      throw std::runtime_error("association_example: the wires differ from the example at " +
                               wires.data_cell_index().to_string());
    }
    wire_hits_t wire_hits;
    for (std::size_t pair = 0; pair != example.weights.size(); ++pair) {
      wire_hits.add(ref_to(wires, example.wire_of_pair[pair]),
                    local<double>(example.hit_of_pair[pair]),
                    example.weights[pair]);
    }
    return {std::move(example.hits), std::move(wire_hits)};
  }

  // Relates the wires as a whole to each hit, which a file cannot represent.
  std::tuple<std::vector<double>, association<std::vector<int>, double>> find_hits_on_all_wires(
    handle<std::vector<int>> wires)
  {
    auto example = form::test::example_for(wires.data_cell_index().number());
    association<std::vector<int>, double> wire_hits;
    for (std::size_t hit = 0; hit != example.hits.size(); ++hit) {
      wire_hits.add(ref_to(wires), local<double>(hit));
    }
    return {std::move(example.hits), std::move(wire_hits)};
  }

  // Counts what a reading job checked. The summary is printed only at the end of the job, so
  // a test that expects it fails if a data cell was skipped or a check threw.
  class pair_checker {
  public:
    explicit pair_checker(std::string what) : what_{std::move(what)} {}
    pair_checker(pair_checker const&) = delete;
    pair_checker& operator=(pair_checker const&) = delete;
    ~pair_checker()
    {
      std::cout << "association_example: " << what_ << " in " << spills_ << " spills, " << pairs_
                << " pairs\n";
    }

    // Follows both sides of the association to the wires and hits it refers to.
    void check_resolved(handle<std::vector<int>> wires,
                        resolved_association<int, double, double> const& wire_hits)
    {
      auto const example = form::test::example_for(wires.data_cell_index().number());
      auto const where = " at " + wires.data_cell_index().to_string();
      require(*wires == example.wires, "the wires differ from the example" + where);
      require(wire_hits.size() == example.weights.size(), "the number of pairs is wrong" + where);
      for (std::size_t pair = 0; pair != wire_hits.size(); ++pair) {
        auto const& row = wire_hits.rows()[pair];
        require(*row.left == example.wires[example.wire_of_pair[pair]],
                "a pair leads to the wrong wire" + where);
        require(row.left.get() == &(*wires)[example.wire_of_pair[pair]],
                "a pair does not lead into the wire collection" + where);
        require(*row.right == example.hits[example.hit_of_pair[pair]],
                "a pair leads to the wrong hit" + where);
        require(*row.data == example.weights[pair], "a pair has the wrong payload" + where);
      }
      count(wire_hits.size());
    }

    // Reads the payload and the identities without the products the association refers to.
    void check_unresolved(handle<wire_hits_t> wire_hits)
    {
      auto const& cell = wire_hits.data_cell_index();
      auto const example = form::test::example_for(cell.number());
      auto const where = " at " + cell.to_string();
      require(wire_hits->size() == example.weights.size(), "the number of pairs is wrong" + where);
      std::size_t pair = 0;
      for (auto const& row : *wire_hits) {
        auto const& wire = row.left.token();
        auto const& hit = row.right.token();
        require(wire.product.to_string() == "provide_wires/wires@test" and
                  hit.product.to_string() == "hit_finder:find_hits/hits@test",
                "a pair names the wrong products" + where);
        require(wire.cell.matches(cell) and hit.cell.matches(cell),
                "a pair names the wrong data cell" + where);
        require(wire.element == example.wire_of_pair[pair] and
                  hit.element == example.hit_of_pair[pair],
                "a pair names the wrong elements" + where);
        require(row.data == example.weights[pair], "a pair has the wrong payload" + where);
        ++pair;
      }
      count(pair);
    }

    void check_hits(handle<std::vector<double>> hits, resolved_hits_t const& wire_hits)
    {
      auto const& cell = hits.data_cell_index();
      auto const example = form::test::example_for(cell.number());
      auto const where = " at " + cell.to_string();
      require(wire_hits.size() == example.weights.size(), "the number of pairs is wrong" + where);
      for (std::size_t pair = 0; pair != wire_hits.size(); ++pair) {
        auto const& row = wire_hits.rows()[pair];
        auto const hit_index = example.hit_of_pair[pair];
        require(row.target.get() == &hits->at(hit_index) and *row.target == example.hits[hit_index],
                "a pair leads to the wrong hit" + where);
        require(row.left_token.product.to_string() == "provide_wires/wires@test" and
                  row.left_token.cell.matches(cell) and
                  row.left_token.element == example.wire_of_pair[pair],
                "a pair lost its unresolved wire identity" + where);
        require(row.right_token.product.to_string() == "hit_finder:find_hits/hits@test" and
                  row.right_token.cell.matches(cell) and row.right_token.element == hit_index,
                "a pair names the wrong hit identity" + where);
        require(*row.data == example.weights[pair], "a pair has the wrong payload" + where);
      }
      count(wire_hits.size());
    }

  private:
    static void require(bool const condition, std::string const& what)
    {
      if (not condition) {
        throw std::runtime_error("association_example: " + what);
      }
    }

    void count(std::size_t const pairs)
    {
      ++spills_;
      pairs_ += pairs;
    }

    std::string what_;
    std::atomic<std::size_t> spills_{0};
    std::atomic<std::size_t> pairs_{0};
  };
}

PHLEX_REGISTER_PROVIDERS(s)
{
  s.provide(
     "provide_wires",
     [](data_cell_index const& spill) { return form::test::example_for(spill.number()).wires; })
    .output_product("provide_wires", "wires", "spill");
}

PHLEX_REGISTER_ALGORITHMS(m, config)
{
  auto const mode = config.get<std::string>("mode", "find_hits");

  if (mode.starts_with("check_")) {
    // A file holds an association as plain containers, so the reading source must be told
    // which association type to build from them.
    form::experimental::register_form_association_type<wire_hits_t>();
  }

  if (mode == "check_resolved") {
    // The file is read by C++ type, and the parameter type of a resolved association does
    // not say whether a target is a collection, so the target selectors state their types.
    m.make<pair_checker>("followed both sides")
      .observe("check_wire_hits", &pair_checker::check_resolved, concurrency::serial)
      .input_family(
        product_selector{.layer = "spill", .suffix = "wires"},
        resolve<wire_hits_t>(
          {.layer = "spill", .suffix = "wire_hits"},
          {.layer = "spill", .suffix = "wires", .type = make_type_id<std::vector<int>>()},
          {.layer = "spill", .suffix = "hits", .type = make_type_id<std::vector<double>>()}));
    return;
  }
  if (mode == "check_hits") {
    m.make<pair_checker>("followed the hit side")
      .observe("check_wire_hits", &pair_checker::check_hits, concurrency::serial)
      .input_family(
        product_selector{.layer = "spill", .suffix = "hits"},
        resolve<wire_hits_t, association_side::right>(
          {.layer = "spill", .suffix = "wire_hits"},
          {.layer = "spill", .suffix = "hits", .type = make_type_id<std::vector<double>>()}));
    return;
  }
  if (mode == "check_wires_missing") {
    m.observe(
       "check_wire_hits",
       [](resolved_wires_t const&) {
         throw std::runtime_error("association_example: unexpectedly reached wire consumer");
       },
       concurrency::serial)
      .input_family(resolve<wire_hits_t, association_side::left>(
        {.layer = "spill", .suffix = "wire_hits"},
        {.layer = "spill", .suffix = "wires", .type = make_type_id<std::vector<int>>()}));
    return;
  }
  if (mode == "check_untyped_targets") {
    m.make<pair_checker>("followed both sides")
      .observe("check_wire_hits", &pair_checker::check_resolved, concurrency::serial)
      .input_family(product_selector{.layer = "spill", .suffix = "wires"},
                    resolve<wire_hits_t>({.layer = "spill", .suffix = "wire_hits"},
                                         {.layer = "spill", .suffix = "wires"},
                                         {.layer = "spill", .suffix = "hits"}));
    return;
  }
  if (mode == "check_unresolved") {
    m.make<pair_checker>("read payloads and identities")
      .observe("check_wire_hits", &pair_checker::check_unresolved, concurrency::serial)
      .input_family(product_selector{.layer = "spill", .suffix = "wire_hits"});
    return;
  }
  if (mode == "whole_wires") {
    m.transform("find_hits", find_hits_on_all_wires, concurrency::unlimited)
      .input_family(product_selector{.layer = "spill", .suffix = "wires"})
      .output_product_suffixes("hits", "wire_hits");
    return;
  }
  if (mode != "find_hits") {
    throw std::runtime_error("association_example: unknown mode '" + mode + "'");
  }
  m.transform("find_hits", find_hits, concurrency::unlimited)
    .input_family(product_selector{.layer = "spill", .suffix = "wires"})
    .output_product_suffixes("hits", "wire_hits");
}
