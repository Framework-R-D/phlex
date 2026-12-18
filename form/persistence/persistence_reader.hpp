// Copyright (C) 2025 ...

#ifndef FORM_PERSISTENCE_PERSISTENCE_READER_HPP
#define FORM_PERSISTENCE_PERSISTENCE_READER_HPP

#include "core/cell_index.hpp"
#include "core/container_naming.hpp"
#include "core/product_identity.hpp"
#include "core/technology.hpp"
#include "core/token.hpp"
#include "ipersistence_reader.hpp"
#include "navigation_catalog.hpp"
#include "navigation_rows.hpp"
#include "storage/istorage.hpp"

#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace form::detail::experimental {

  /// Supports concurrent reads after configuration. mutex_ guards the configuration and lookup
  /// caches while a call resolves its location. Loading a cache may call the storage reader with
  /// mutex_ held; payload reads, priming and index listing run outside it.
  /// Lock order: mutex_, then the storage reader's locks.
  class persistence_reader : public i_persistence_reader {
  public:
    persistence_reader();
    ~persistence_reader() override = default;
    void configure_tech_settings(
      form::experimental::config::tech_setting_config const& tech_config_settings) override;

    void configure(std::vector<std::string> const& input_files) override;

    void read(std::string const& creator,
              std::string const& stage,
              std::string const& label,
              std::string const& id,
              void const** data,
              std::type_info const& type) override;

    void read(std::string const& creator,
              std::string const& stage,
              std::string const& label,
              cell_index const& cell,
              void const** data,
              std::type_info const& type) override;

    void prime(std::string const& creator,
               std::string const& stage,
               std::string const& label,
               std::type_info const& type) override;

    std::vector<product_creators> list_creators(std::string const& stage,
                                                std::string const& label) override;
    std::vector<std::string> list_indices(std::string const& creator,
                                          std::string const& stage,
                                          std::string const& label) override;

  private:
    std::unique_ptr<token> get_token(std::string const& creator,
                                     std::string const& stage,
                                     std::string const& label,
                                     std::string const& id);

    /// Returns the input file whose catalog holds the product; throws if none or several hold it.
    /// TODO: Add support for products found in multiple files.
    std::string file_of(product_identity const& product);

    /// Returns the payload token for the given product and cell.
    token navigate(product_identity const& product, cell_index const& cell);

    /// Returns the cached navigation catalog for the file.
    navigation_catalog const& catalog_of(std::string const& file_name);

    /// Returns the cached navigation rows for the location and hierarchy.
    navigation_rows const& rows_of(std::string const& file_name,
                                   product_location const& location,
                                   cell_hierarchy const& hierarchy);

    /// Returns the storage technologies declared in the file's descriptor.
    std::vector<form::technology::id> const& technologies_of(std::string const& file_name);

    /// Returns the technology to use for the product, or throws if it cannot be determined.
    form::technology::id technology_for_product(std::string const& file_name,
                                                std::string const& label);

    std::unique_ptr<i_storage_reader> store_reader_;
    std::vector<std::string> input_files_;
    form::experimental::config::tech_setting_config tech_settings_{};
    std::map<std::string, std::vector<form::technology::id>> file_technologies_;

    /// Everything that determines the rows load_navigation_rows() returns.
    struct rows_key {
      std::string file_name;
      form::technology::id technology;
      std::string navigation_container;
      std::string navigation_column;
      cell_hierarchy hierarchy;
      auto operator<=>(rows_key const&) const = default;
    };

    std::map<std::string, navigation_catalog> catalogs_;
    std::map<rows_key, navigation_rows> rows_;

    std::mutex mutex_;
  };

} // namespace form::detail::experimental

#endif // FORM_PERSISTENCE_PERSISTENCE_READER_HPP
