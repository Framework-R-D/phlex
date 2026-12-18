// Copyright (C) 2025 ...

// Reads back what form_association_write.jsonnet wrote and compares it with the example.
// It reads each container by name and type, as a reader without the Phlex association type
// would, so it also shows that the payload is readable on its own.
//
// usage: form_association_check <file> <creator> <stage>

#include "association_example.hpp"
#include "core/cell_index.hpp"
#include "form/association_products.hpp"
#include "form/cell_conversion.hpp"
#include "form/config.hpp"
#include "form/form_reader.hpp"
#include "form/product_with_name.hpp"
#include "phlex/model/association_columns.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/reference_token.hpp"

#include <cstddef>
#include <exception>
#include <format>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <vector>

using form::experimental::association_label;
using form::experimental::association_part;

namespace {
  class checker {
  public:
    void check(bool const condition, std::string const& what)
    {
      if (not condition) {
        std::cerr << "FAILED: " << what << '\n';
        ++failures_;
      }
    }
    int failures() const { return failures_; }

  private:
    int failures_{0};
  };

  struct file_reader {
    form::experimental::form_reader_interface reader;
    std::string creator;
    std::string stage;

    template <typename T>
    std::unique_ptr<T const> read(form::detail::experimental::cell_index const& cell,
                                  std::string const& label)
    {
      form::experimental::product_with_name product{
        .label = label, .data = nullptr, .type = &typeid(T)};
      reader.read(creator, stage, cell, product);
      if (product.data == nullptr) {
        throw std::runtime_error(std::format("'{}' was not read at {}", label, cell.id));
      }
      return std::unique_ptr<T const>{static_cast<T const*>(product.data)};
    }
  };
}

int main(int const argc, char const* const* const argv)
{
  if (argc != 4) {
    std::cerr << "usage: form_association_check <file> <creator> <stage>\n";
    return 2;
  }

  try {
    file_reader file{.reader = {{argv[1]}, form::experimental::config::tech_setting_config{}},
                     .creator = argv[2],
                     .stage = argv[3]};
    checker checks;
    using indices_t = std::vector<unsigned long long>;
    auto const hit_creators = file.reader.creators(file.stage, "hits");
    if (hit_creators.size() != 1 || hit_creators.front().origin.empty()) {
      throw std::runtime_error("expected a single named producing job for hits");
    }
    auto const& origin = hit_creators.front().origin;

    for (std::size_t n = 0; n != form::test::association_example_spills; ++n) {
      auto const spill = phlex::data_cell_index::job()->make_child("spill", n);
      auto const cell = form::experimental::to_cell_index(*spill);
      auto const at = std::format(" at {}", cell.id);
      auto const expected = form::test::example_for(n);

      checks.check(*file.read<std::vector<double>>(cell, "hits") == expected.hits, "hits" + at);
      checks.check(
        *file.read<indices_t>(cell, association_label("wire_hits", association_part::left_index)) ==
          expected.wire_of_pair,
        "wire index of each pair" + at);
      checks.check(*file.read<indices_t>(
                     cell, association_label("wire_hits", association_part::right_index)) ==
                     expected.hit_of_pair,
                   "hit index of each pair" + at);
      checks.check(*file.read<std::vector<double>>(
                     cell, association_label("wire_hits", association_part::payload)) ==
                     expected.weights,
                   "payload of each pair" + at);

      // A target's data cell is written as a reference coordinate, which names every layer
      // from the job down, unlike the cell identifier FORM uses for navigation.
      auto const target_cell = phlex::experimental::cell_coordinate{*spill}.to_string();
      std::vector<std::string> expected_targets{
        std::string{phlex::experimental::association_layout::version}};
      if (not expected.weights.empty()) {
        expected_targets.insert(expected_targets.end(),
                                {"provide_wires",
                                 "wires",
                                 file.stage,
                                 target_cell,
                                 origin,
                                 std::to_string(expected.wires.size()),
                                 file.creator,
                                 "hits",
                                 file.stage,
                                 target_cell,
                                 origin,
                                 std::to_string(expected.hits.size())});
      }
      auto const targets = file.read<std::vector<std::string>>(
        cell, association_label("wire_hits", association_part::targets));
      checks.check(*targets == expected_targets, "description of the targets" + at);
      if (*targets != expected_targets) {
        for (auto const& entry : *targets) {
          std::cerr << "  read: '" << entry << "'\n";
        }
      }
    }

    if (checks.failures() == 0) {
      std::cout << "form_association_check: all checks passed\n";
      return 0;
    }
    return 1;
  } catch (std::exception const& e) {
    std::cerr << "form_association_check: " << e.what() << '\n';
    return 1;
  }
}
