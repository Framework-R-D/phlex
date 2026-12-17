// Copyright (C) 2025 ...

#ifndef FORM_FORM_FORM_READER_HPP
#define FORM_FORM_FORM_READER_HPP

#include "form/config.hpp"
#include "form/product_with_name.hpp"
#include "persistence/ipersistence_reader.hpp"

#include <memory>
#include <string>
#include <typeinfo>
#include <vector>

namespace form::detail::experimental {
  struct cell_index;
}

namespace form::experimental {

  class form_reader_interface {
  public:
    form_reader_interface(std::vector<std::string> const& input_files,
                          config::tech_setting_config const& tech_config);
    ~form_reader_interface() = default;

    /// Reads the product using the legacy index-based lookup.
    void read(std::string const& creator,
              std::string const& stage,
              std::string const& segment_id,
              product_with_name& product);

    /// Reads the product using the navigation-based lookup.
    void read(std::string const& creator,
              std::string const& stage,
              form::detail::experimental::cell_index const& cell,
              product_with_name& product);

    void prime(std::string const& creator,
               std::string const& stage,
               std::string const& product_name,
               std::type_info const& type);

    std::vector<std::string> indices(std::string const& creator,
                                     std::string const& stage,
                                     std::string const& product_name);

    /// List every product the input files hold; see i_persistence_reader::list_products().
    form::detail::experimental::input_contents products();

  private:
    std::unique_ptr<form::detail::experimental::i_persistence_reader> pers_reader_;
  };
}

#endif // FORM_FORM_FORM_READER_HPP
