// Copyright (C) 2025 ...

#ifndef FORM_FORM_ASSOCIATION_PRODUCTS_HPP
#define FORM_FORM_ASSOCIATION_PRODUCTS_HPP

#include "form/product_with_name.hpp"
#include "phlex/model/association_columns.hpp"

#include <string>
#include <string_view>
#include <vector>

/* @file association_products.hpp
 * @brief The containers that one Phlex association is written as.
 */

namespace form::experimental {

  // An association has no ROOT dictionary of its own. It is written as containers of types
  // that need none: an element index per pair for each side, a description of what the
  // indices point into, and the payload values.
  enum class association_part { left_index, right_index, payload, targets };

  // The label of one container of the association whose product label is 'label'.
  std::string association_label(std::string_view label, association_part part);

  // Appends the containers of 'layout' to 'products'. They are routed to the destinations
  // configured for 'label'. The payload container is omitted for an association without a
  // payload. 'layout', and the association it describes, must outlive the write.
  void append_association_products(std::vector<product_with_name>& products,
                                   std::string const& label,
                                   phlex::experimental::association_layout const& layout);
}

#endif // FORM_FORM_ASSOCIATION_PRODUCTS_HPP
