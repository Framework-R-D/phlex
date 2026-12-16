// Copyright (C) 2025 ...

#include "association_products.hpp"

#include "form/product_with_name.hpp"
#include "phlex/model/association_columns.hpp"

#include <string>
#include <string_view>
#include <typeinfo>
#include <utility>
#include <vector>

namespace form::experimental {

  std::string association_label(std::string_view const label, association_part const part)
  {
    auto const suffix = [part]() -> std::string_view {
      switch (part) {
      case association_part::left_index:
        return "_left";
      case association_part::right_index:
        return "_right";
      case association_part::payload:
        return "_data";
      case association_part::targets:
        return "_targets";
      }
      std::unreachable();
    }();
    return std::string{label}.append(suffix);
  }

  void append_association_products(std::vector<product_with_name>& products,
                                   std::string const& label,
                                   phlex::experimental::association_layout const& layout)
  {
    auto const add =
      [&](association_part const part, void const* data, std::type_info const& type) {
        products.push_back({.label = association_label(label, part),
                            .data = data,
                            .type = &type,
                            .configured_as = label});
      };
    add(association_part::left_index, layout.left.get(), typeid(*layout.left));
    add(association_part::right_index, layout.right.get(), typeid(*layout.right));
    if (layout.payload.address != nullptr) {
      add(association_part::payload, layout.payload.address, *layout.payload.type);
    }
    add(association_part::targets, &layout.targets, typeid(layout.targets));
  }
}
