// Copyright (C) 2025 ...

#ifndef FORM_PERSISTENCE_NAVIGATION_NAMING_HPP
#define FORM_PERSISTENCE_NAVIGATION_NAMING_HPP

#include "core/cell_index.hpp"
#include "core/container_naming.hpp"
#include "core/technology.hpp"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

/* @file navigation_naming.hpp
 * @brief Naming helpers for FORM's navigation containers.
 */
namespace form::detail::experimental {

  /// Prefix for FORM navigation container names.
  inline constexpr std::string_view navigation_prefix = "nav_";

  /// Return a physical name for the layer at `position` when the framework left it unnamed.
  inline std::string unnamed_layer_name(std::size_t position)
  {
    return "layer" + std::to_string(position);
  }

  /// Return the physical name of the layer at `position` in a hierarchy.
  inline std::string layer_column_name(std::string_view layer_name, std::size_t position)
  {
    return layer_name.empty() ? unnamed_layer_name(position) : sanitize_name(layer_name);
  }

  /// Flatten a hierarchy for use in a container name.
  // Layer names are currently joined with '_' to form the hierarchy key. A more explicit and
  // unambiguous representation may be introduced through a future FORM layout version evolution.
  inline std::string hierarchy_key(cell_hierarchy const& hierarchy)
  {
    if (hierarchy.layer_names.empty()) {
      return "job";
    }

    std::string key;
    for (std::size_t position = 0; position < hierarchy.layer_names.size(); ++position) {
      if (!key.empty()) {
        key += '_';
      }
      key += layer_column_name(hierarchy.layer_names[position], position);
    }
    return key;
  }

  /// Return the navigation-table column name for the (creator, stage) stream.
  inline std::string navigation_row_column(std::string_view creator, std::string_view stage)
  {
    return sanitize_name(build_stream_name(creator, stage)) + "_row";
  }

  /// Return the navigation-table name for a hierarchy and technology.
  inline std::string navigation_table_name(cell_hierarchy const& hierarchy,
                                           form::technology::id tech)
  {
    std::string name{navigation_prefix};
    name += form::technology::on_disk_token(tech);
    name += "_cells_";
    name += hierarchy_key(hierarchy);
    return name;
  }

  /// Shared product-dictionary column names by writer and reader to keep the schema consistent.
  inline constexpr std::string_view dictionary_product_name_column = "product_name";
  inline constexpr std::string_view dictionary_creator_column = "creator";
  inline constexpr std::string_view dictionary_stage_column = "stage";
  inline constexpr std::string_view dictionary_container_name_column = "container_name";
  inline constexpr std::string_view dictionary_hierarchy_key_column = "hierarchy_key";
  inline constexpr std::string_view dictionary_navigation_container_column = "navigation_container";
  inline constexpr std::string_view dictionary_navigation_column_column = "navigation_column";
  /// The creator a product is identified by outside FORM. Files written before this column
  /// existed lack it; a reader then takes the creator column's value.
  inline constexpr std::string_view dictionary_declared_creator_column = "declared_creator";

  /// The producing job's stamp. Empty string means the origin is unknown.
  /// This column is optional; files written before it existed are still readable (origin is
  /// unknown for all products in those files).
  inline constexpr std::string_view dictionary_product_origin_column = "product_origin";

  /// Every product-dictionary column, in the order the writer creates them.
  inline constexpr std::array<std::string_view, 9> product_dictionary_columns{
    dictionary_product_name_column,
    dictionary_creator_column,
    dictionary_stage_column,
    dictionary_container_name_column,
    dictionary_hierarchy_key_column,
    dictionary_navigation_container_column,
    dictionary_navigation_column_column,
    dictionary_declared_creator_column,
    dictionary_product_origin_column};

  /// Return the product-dictionary name for a technology.
  inline std::string navigation_dictionary_name(form::technology::id tech)
  {
    std::string name{navigation_prefix};
    name += form::technology::on_disk_token(tech);
    name += "_products";
    return name;
  }

} // namespace form::detail::experimental

#endif // FORM_PERSISTENCE_NAVIGATION_NAMING_HPP
