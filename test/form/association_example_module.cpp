// Copyright (C) 2025 ...

// Phlex plugin that provides wires and finds hits on them, recording which wire each hit
// came from in an association. FORM output jobs write the hits and the association.

#include "association_example.hpp"
#include "phlex/configuration.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/model/association.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/handle.hpp"
#include "phlex/model/reference_token.hpp"
#include "phlex/module.hpp"
#include "phlex/source.hpp"

#include <cstddef>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

using namespace phlex;
using namespace phlex::experimental;

namespace {
  using wire_hits_t = association<int, double, double>;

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
  if (config.get<bool>("whole_wires", false)) {
    m.transform("find_hits", find_hits_on_all_wires, concurrency::unlimited)
      .input_family(product_selector{.layer = "spill", .suffix = "wires"})
      .output_product_suffixes("hits", "wire_hits");
    return;
  }
  m.transform("find_hits", find_hits, concurrency::unlimited)
    .input_family(product_selector{.layer = "spill", .suffix = "wires"})
    .output_product_suffixes("hits", "wire_hits");
}
