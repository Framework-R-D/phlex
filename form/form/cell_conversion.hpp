// Copyright (C) 2025 ...

#ifndef FORM_FORM_CELL_CONVERSION_HPP
#define FORM_FORM_CELL_CONVERSION_HPP

#include "core/cell_index.hpp"
#include "phlex/model/fwd.hpp"

/* @file cell_conversion.hpp
 * @brief Conversion between Phlex and FORM cell indices at the API boundary.
 */

namespace form::experimental {

  /// Convert a Phlex data cell to FORM's cell index (outermost layer first).
  form::detail::experimental::cell_index to_cell_index(phlex::data_cell_index const& index);

}

#endif // FORM_FORM_CELL_CONVERSION_HPP
