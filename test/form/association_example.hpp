// Copyright (C) 2025 ...

#ifndef TEST_FORM_ASSOCIATION_EXAMPLE_HPP
#define TEST_FORM_ASSOCIATION_EXAMPLE_HPP

// A wire-to-hit association that the writing job and its checks both compute.
//
// The wires and hits are plain numbers so that no ROOT dictionary is needed beyond those of
// the standard containers.

#include <cstddef>
#include <vector>

namespace form::test {

  struct association_example {
    std::vector<int> wires;
    std::vector<double> hits;
    // One entry per pair: the wire, the hit, and the weight of the pairing.
    std::vector<unsigned long long> wire_of_pair;
    std::vector<unsigned long long> hit_of_pair;
    std::vector<double> weights;
  };

  // Spill 'spill' has spill + 1 wires, and wire i has i % 3 hits. The first spill therefore
  // has no pairs, and elsewhere a pair's wire index differs from its hit index.
  inline association_example example_for(std::size_t const spill)
  {
    association_example result;
    for (std::size_t wire = 0; wire <= spill; ++wire) {
      result.wires.push_back(static_cast<int>(100 * spill + wire));
      for (std::size_t n = 0; n != wire % 3; ++n) {
        result.wire_of_pair.push_back(wire);
        result.hit_of_pair.push_back(result.hits.size());
        result.weights.push_back(0.25 * static_cast<double>(n + 1));
        result.hits.push_back(static_cast<double>(10 * wire + n));
      }
    }
    return result;
  }

  inline constexpr std::size_t association_example_spills = 4;
}

#endif // TEST_FORM_ASSOCIATION_EXAMPLE_HPP
