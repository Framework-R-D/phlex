// Copyright (C) 2025 ...

#ifndef FORM_PERSISTENCE_NAVIGATION_ROWS_HPP
#define FORM_PERSISTENCE_NAVIGATION_ROWS_HPP

#include "core/cell_index.hpp"
#include "navigation_catalog.hpp"
#include "storage/istorage.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

/* @file navigation_rows.hpp
 * @brief Lookup of a stream's payload row by navigation layer values.
 *
 * Built by the persistence reader from a navigation table's layer columns and one stream's row
 * column. A cell with no payload for the stream is recorded with invalid_row_id.
 */
namespace form::detail::experimental {

  /// The result of looking up a cell for one stream.
  enum class cell_presence : std::uint8_t {
    not_in_table, ///< The table has no row for the cell.
    absent,       ///< The table has the cell, but the stream wrote nothing there.
    present       ///< The stream has a payload row for the cell.
  };

  /// The outcome of looking a cell up for one stream.
  struct cell_row {
    cell_presence presence{cell_presence::not_in_table};
    /// The stream's payload row; invalid_row_id unless `presence` is `present`.
    std::uint64_t row{invalid_row_id};

    bool operator==(cell_row const&) const = default;
  };

  /// One stream's payload rows, looked up by the layer values of a cell.
  class navigation_rows {
  public:
    /// `layers` contains the layer columns, outermost first; `rows` contains this stream's payload
    /// rows. Throws if the columns have different lengths or contain duplicate cells.
    navigation_rows(std::string table_name,
                    std::vector<std::vector<std::uint64_t>> const& layers,
                    std::vector<std::uint64_t> const& rows);

    cell_row find(std::span<std::uint64_t const> layer_values) const;

    std::size_t layer_count() const;

    /// The number of cells the table records, whether or not this stream wrote them.
    std::size_t cell_count() const;

  private:
    std::string table_name_;
    std::size_t layer_count_;
    std::map<std::vector<std::uint64_t>, std::uint64_t> rows_;
  };

  /// Reads the navigation rows for the given location and hierarchy. Throws an exception
  /// identifying the table and column if a required column cannot be read.
  navigation_rows load_navigation_rows(
    i_storage_reader& storage,
    std::string const& file_name,
    product_location const& location,
    cell_hierarchy const& hierarchy,
    form::experimental::config::tech_setting_config const& settings);

} // namespace form::detail::experimental

#endif // FORM_PERSISTENCE_NAVIGATION_ROWS_HPP
