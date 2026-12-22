// Copyright (C) 2025 ...

#ifndef FORM_PERSISTENCE_IPERSISTENCE_READER_HPP
#define FORM_PERSISTENCE_IPERSISTENCE_READER_HPP

#include "core/product_identity.hpp"
#include "core/technology.hpp"

#include <compare>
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

  /// A location where a product is stored.
  struct stored_location {
    form::technology::id technology;
    std::string hierarchy_key;

    auto operator<=>(stored_location const&) const = default;
  };

  /// A product one input file holds, as that file's product dictionaries record it.
  struct stored_product {
    std::string file_name;
    product_identity identity;
    /// Ordered by technology, then hierarchy key.
    std::vector<stored_location> locations;

    bool operator==(stored_product const&) const = default;
  };

  /// A product dictionary that could not be read, so its contents are unknown. A planned technology
  /// that received no products has no dictionary written, so it is reported here too.
  struct unreadable_dictionary {
    std::string file_name;
    form::technology::id technology;
    std::string reason;

    bool operator==(unreadable_dictionary const&) const = default;
  };

  /// Products recorded in readable dictionaries and dictionaries that could not be read.
  struct input_contents {
    /// One entry per (file, product), ordered by configured file order and product identity.
    /// A product recorded in multiple files has one entry per file.
    std::vector<stored_product> products;
    /// Dictionaries that could not be read; their products are not represented in `products`.
    std::vector<unreadable_dictionary> unreadable;
  };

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

    virtual std::vector<std::string> list_indices(std::string const& creator,
                                                  std::string const& stage,
                                                  std::string const& label) = 0;

    /// Lists the products recorded in the input files. Product types are not currently recorded in
    /// files. Throws if an input file is not a readable FORM file or if a product dictionary is
    /// malformed.
    virtual input_contents list_products() = 0;
  };

  std::unique_ptr<i_persistence_reader> create_persistence_reader();

} // namespace form::detail::experimental

#endif // FORM_PERSISTENCE_IPERSISTENCE_READER_HPP
