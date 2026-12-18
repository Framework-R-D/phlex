// Copyright (C) 2025 ...

#ifndef FORM_FORM_ASSOCIATION_SOURCE_TYPE_HPP
#define FORM_FORM_ASSOCIATION_SOURCE_TYPE_HPP

#include "form/association_products.hpp"
#include "form/form_source_type_registry.hpp"
#include "phlex/model/association.hpp"
#include "phlex/model/association_columns.hpp"
#include "phlex/model/products.hpp"

#include <memory>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <vector>

/* @file association_source_type.hpp
 * @brief Lets form_source provide a Phlex association from the containers it was written as.
 */

namespace form::experimental {

  namespace detail {
    // Takes ownership of a container that a form_source_read_container_fn returned.
    template <typename T>
    std::unique_ptr<T const> read_container(form_source_read_container_fn const& read,
                                            std::string const& label,
                                            std::string const& index_str)
    {
      auto const* data = read({.label = label, .type = &typeid(T)});
      if (data == nullptr) {
        throw std::runtime_error("form: Failed to retrieve container [" + label + "] for " +
                                 index_str);
      }
      return std::unique_ptr<T const>{static_cast<T const*>(data)};
    }
  }

  // Registers 'Association', a phlex::experimental::association<L, R, D>, so that form_source
  // can provide it. A file holds no association object, only the containers form_module wrote,
  // and the source is asked for a product by its C++ type; hence one registration per type.
  template <typename Association>
    requires phlex::experimental::is_association<Association>::value
  void register_form_association_type()
  {
    using indices_t = std::vector<phlex::experimental::reference_column::element_index>;
    using targets_t = std::vector<std::string>;
    using payloads_t = std::vector<typename Association::payload_type>;

    auto containers = [](std::string const& product_name) {
      std::vector<form_source_container> result{
        {.label = association_label(product_name, association_part::left_index),
         .type = &typeid(indices_t)},
        {.label = association_label(product_name, association_part::right_index),
         .type = &typeid(indices_t)},
        {.label = association_label(product_name, association_part::targets),
         .type = &typeid(targets_t)}};
      if constexpr (Association::has_payload) {
        result.push_back({.label = association_label(product_name, association_part::payload),
                          .type = &typeid(payloads_t)});
      }
      return result;
    };

    auto assemble = [](form_source_read_container_fn const& read,
                       std::string const& product_name,
                       std::string const& index_str) -> phlex::experimental::product_ptr {
      auto const label = [&product_name](association_part const part) {
        return association_label(product_name, part);
      };
      auto const targets =
        detail::read_container<targets_t>(read, label(association_part::targets), index_str);
      auto const left =
        detail::read_container<indices_t>(read, label(association_part::left_index), index_str);
      auto const right =
        detail::read_container<indices_t>(read, label(association_part::right_index), index_str);
      auto const name = product_name + " at " + index_str;
      if constexpr (Association::has_payload) {
        auto const payloads =
          detail::read_container<payloads_t>(read, label(association_part::payload), index_str);
        return phlex::experimental::product_for(
          Association::from_stored(*targets, *left, *right, *payloads, name));
      } else {
        return phlex::experimental::product_for(
          Association::from_stored(*targets, *left, *right, name));
      }
    };

    register_form_assembled_product_type(typeid(Association), containers, assemble);
  }

} // namespace form::experimental

#endif // FORM_FORM_ASSOCIATION_SOURCE_TYPE_HPP
