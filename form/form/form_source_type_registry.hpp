// Copyright (C) 2025 ...

#ifndef FORM_FORM_FORM_SOURCE_TYPE_REGISTRY_HPP
#define FORM_FORM_FORM_SOURCE_TYPE_REGISTRY_HPP

#include "phlex/model/products.hpp"

#include <functional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <typeindex>
#include <utility>
#include <vector>

namespace form::experimental {

  using form_source_product_from_data_fn = std::function<phlex::experimental::product_ptr(
    void const* data, std::string const& product_name, std::string const& index_str)>;

  // One container of a product that is stored as several.
  struct form_source_container {
    std::string label;
    std::type_info const* type{nullptr};
  };

  // Reads one container at the data cell being provided. The caller owns the object returned.
  using form_source_read_container_fn =
    std::function<void const*(form_source_container const& container)>;

  using form_source_containers_fn =
    std::function<std::vector<form_source_container>(std::string const& product_name)>;

  using form_source_product_from_containers_fn =
    std::function<phlex::experimental::product_ptr(form_source_read_container_fn const& read,
                                                   std::string const& product_name,
                                                   std::string const& index_str)>;

  // A product is read either from one container of its own type (product_from_data_fn) or
  // from several containers of other types (containers_fn and product_from_containers_fn).
  struct form_source_type_entry {
    std::type_info const* cpp_type{nullptr};
    form_source_product_from_data_fn product_from_data_fn;
    form_source_containers_fn containers_fn;
    form_source_product_from_containers_fn product_from_containers_fn;

    bool is_assembled() const { return static_cast<bool>(product_from_containers_fn); }
  };

  void register_form_product_type(std::type_info const& cpp_type,
                                  form_source_product_from_data_fn product_from_data_fn);

  // Registers a product type that is stored as the containers 'containers_fn' names, the
  // first of which stands for the product when it is looked up in a file.
  void register_form_assembled_product_type(
    std::type_info const& cpp_type,
    form_source_containers_fn containers_fn,
    form_source_product_from_containers_fn product_from_containers_fn);

  form_source_type_entry const* find_form_product_type(std::type_index product_type);
  void ensure_builtin_form_product_types_registered();

  template <typename T>
  void register_form_product_cpp_type()
  {
    using product_type_t = std::remove_cvref_t<T>;

    auto product_from_data_fn =
      [](void const* data,
         std::string const& product_name,
         std::string const& index_str) -> phlex::experimental::product_ptr {
      if (!data) {
        throw std::runtime_error("form: Failed to retrieve product [" + product_name + "] for " +
                                 index_str);
      }

      auto ptr = std::unique_ptr<product_type_t const>(static_cast<product_type_t const*>(data));
      return phlex::experimental::product_for(*ptr);
    };

    register_form_product_type(typeid(product_type_t), std::move(product_from_data_fn));
  }

  template <typename T>
  void register_form_vector_product_type()
  {
    register_form_product_cpp_type<std::vector<T>>();
  }

} // namespace form::experimental

#endif // FORM_FORM_FORM_SOURCE_TYPE_REGISTRY_HPP
