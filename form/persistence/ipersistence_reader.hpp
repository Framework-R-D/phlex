// Copyright (C) 2025 ...

#ifndef FORM_PERSISTENCE_IPERSISTENCE_READER_HPP
#define FORM_PERSISTENCE_IPERSISTENCE_READER_HPP

#include "core/product_identity.hpp"

#include <map>
#include <memory>
#include <string>
#include <typeinfo>
#include <vector>

namespace form::experimental::config {
  struct tech_setting_config;
}

namespace form::detail::experimental {

  struct cell_index;

  /// Implementations must support concurrent calls because a single reader is shared by all product
  /// providers of a form_source, which may run in parallel.
  class i_persistence_reader {
  public:
    i_persistence_reader() = default;
    virtual ~i_persistence_reader() = default;

    virtual void configure_tech_settings(
      form::experimental::config::tech_setting_config const& tech_config_settings) = 0;

    /// Sets the input files to read. Products are located by creator, stage and label through the
    /// files' product dictionaries. Every listed file must be a readable FORM file. Paths are
    /// compared as plain strings; listing the same path twice is rejected.
    /// Current limitation: each product must be held by exactly one listed file.
    /// TODO: Extend the capability for a product held by several files, e.g. across ranges.
    virtual void configure(std::vector<std::string> const& input_files) = 0;

    /// Reads the product using the legacy index-based lookup.
    virtual void read(std::string const& creator,
                      std::string const& stage,
                      std::string const& label,
                      std::string const& id,
                      void const** data,
                      std::type_info const& type) = 0;

    /// Reads the product using navigation-based lookup.
    virtual void read(std::string const& creator,
                      std::string const& stage,
                      std::string const& label,
                      cell_index const& cell,
                      void const** data,
                      std::type_info const& type) = 0;

    virtual void prime(std::string const& creator,
                       std::string const& stage,
                       std::string const& label,
                       std::type_info const& type) = 0;

    /// The creators of every product with this label at this stage in the input files, sorted
    /// and without duplicates. A reader uses this to learn the identity a product was written
    /// with instead of being told it by job configuration.
    virtual std::vector<product_creators> list_creators(std::string const& stage,
                                                        std::string const& label) = 0;
    virtual std::vector<std::string> list_indices(std::string const& creator,
                                                  std::string const& stage,
                                                  std::string const& label) = 0;
  };

  std::unique_ptr<i_persistence_reader> create_persistence_reader();

} // namespace form::detail::experimental

#endif // FORM_PERSISTENCE_IPERSISTENCE_READER_HPP
