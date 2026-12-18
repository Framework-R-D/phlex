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

  /// The creator a stored product was written under, which is what FORM reads it by, and the
  /// creator it is identified by in Phlex. They differ for a product a provider declared.
  /// Origin is the importing job's identity if the product was imported; empty means imported
  /// with unknown origin; absent means locally produced.
  struct recorded_creator {
    std::string written;
    std::string declared;
    /// Origin is the importing job's identity if the product was imported; empty means imported
    /// with unknown origin; absent means locally produced.
    std::string origin{};
  };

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

    /// The creators of every product with this label at this stage in the input files.
    std::vector<recorded_creator> creators(std::string const& stage,
                                           std::string const& product_name);
    std::vector<std::string> indices(std::string const& creator,
                                     std::string const& stage,
                                     std::string const& product_name);

  private:
    std::unique_ptr<form::detail::experimental::i_persistence_reader> pers_reader_;
  };
}

#endif // FORM_FORM_FORM_READER_HPP
