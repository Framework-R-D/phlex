// Copyright (C) 2025 ...

#include "cell_conversion.hpp"

#include "core/cell_index.hpp"
#include "phlex/model/data_cell_index.hpp"

#include <algorithm>
#include <cstdint>

namespace form::experimental {

  form::detail::experimental::cell_index to_cell_index(phlex::data_cell_index const& index)
  {
    form::detail::experimental::cell_index cell;
    cell.id = index.to_string();

    // The job root has no parent and is not a data layer.
    for (auto const* node = &index; node->has_parent(); node = node->parent().get()) {
      cell.hierarchy.layer_names.push_back(node->layer_name().trans_get_string());
      cell.layer_values.push_back(static_cast<std::uint64_t>(node->number()));
    }
    // Reverse to outermost-first layer order.
    std::ranges::reverse(cell.hierarchy.layer_names);
    std::ranges::reverse(cell.layer_values);

    return cell;
  }

}
