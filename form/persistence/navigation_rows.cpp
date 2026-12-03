// Copyright (C) 2025 ...

#include "navigation_rows.hpp"

#include "core/cell_index.hpp"
#include "core/container_naming.hpp"
#include "core/token.hpp"
#include "form/config.hpp"
#include "navigation_catalog.hpp"
#include "navigation_naming.hpp"
#include "storage/istorage.hpp"
#include "util/error.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace form::detail::experimental;

namespace {

  std::string describe(std::span<std::uint64_t const> layer_values)
  {
    std::string text{"("};
    for (auto const value : layer_values) {
      if (text.size() > 1) {
        text += ", ";
      }
      text += std::to_string(value);
    }
    return text + ")";
  }

}

namespace form::detail::experimental {

  navigation_rows::navigation_rows(std::string table_name,
                                   std::vector<std::vector<std::uint64_t>> const& layers,
                                   std::vector<std::uint64_t> const& rows) :
    table_name_(std::move(table_name)), layer_count_(layers.size())
  {
    for (auto const& layer : layers) {
      if (layer.size() != rows.size()) {
        error("navigation table '" + table_name_ + "' has columns of different lengths");
      }
    }

    for (std::size_t cell = 0; cell != rows.size(); ++cell) {
      std::vector<std::uint64_t> layer_values;
      layer_values.reserve(layer_count_);
      for (auto const& layer : layers) {
        layer_values.push_back(layer[cell]);
      }
      auto const [existing, inserted] = rows_.emplace(std::move(layer_values), rows[cell]);
      if (!inserted) {
        error("navigation table '" + table_name_ + "' lists cell " + describe(existing->first) +
              " more than once");
      }
    }
  }

  cell_row navigation_rows::find(std::span<std::uint64_t const> layer_values) const
  {
    if (layer_values.size() != layer_count_) {
      error("navigation table '" + table_name_ + "' has " + std::to_string(layer_count_) +
            " layers, but cell " + describe(layer_values) + " has " +
            std::to_string(layer_values.size()));
    }

    auto const found =
      rows_.find(std::vector<std::uint64_t>(layer_values.begin(), layer_values.end()));
    if (found == rows_.end()) {
      return cell_row{.presence = cell_presence::not_in_table};
    }
    if (found->second == invalid_row_id) {
      return cell_row{.presence = cell_presence::absent};
    }
    return cell_row{.presence = cell_presence::present, .row = found->second};
  }

  std::size_t navigation_rows::layer_count() const { return layer_count_; }

  std::size_t navigation_rows::cell_count() const { return rows_.size(); }

  navigation_rows load_navigation_rows(
    i_storage_reader& storage,
    std::string const& file_name,
    product_location const& location,
    cell_hierarchy const& hierarchy,
    form::experimental::config::tech_setting_config const& settings)
  {
    auto const& table = location.navigation_container;
    auto const column = [&](std::string const& name) {
      try {
        return storage.read_uint64_column(
          token{file_name, build_full_label(table, name), location.technology}, settings);
      } catch (std::runtime_error const& e) {
        error("navigation table '" + table + "' in file '" + file_name + "' cannot read column '" +
              name + "': " + e.what());
      }
    };

    std::vector<std::vector<std::uint64_t>> layers;
    layers.reserve(hierarchy.layer_names.size());
    for (std::size_t position = 0; position != hierarchy.layer_names.size(); ++position) {
      layers.push_back(column(layer_column_name(hierarchy.layer_names[position], position)));
    }
    return navigation_rows{table, layers, column(location.navigation_column)};
  }

}
