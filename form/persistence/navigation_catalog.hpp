// Copyright (C) 2025 ...

#ifndef FORM_PERSISTENCE_NAVIGATION_CATALOG_HPP
#define FORM_PERSISTENCE_NAVIGATION_CATALOG_HPP

#include "core/cell_index.hpp"
#include "core/product_identity.hpp"
#include "core/technology.hpp"

#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

/* @file navigation_catalog.hpp
 * @brief Where a file's products live, as recorded by its product dictionaries.
 *
 * Each technology in a file has its own product dictionary. The catalog gathers them, so a reader
 * can locate a product by what identifies it rather than by job configuration, and can choose a
 * technology when more than one holds the same product.
 */
namespace form::experimental::config {
  struct tech_setting_config;
}

namespace form::detail::experimental {

  class i_storage_reader;

  /// Where a product is stored for a given technology and hierarchy.
  struct product_location {
    form::technology::id technology;
    std::string container_name;
    std::string hierarchy_key;
    std::string navigation_container;
    std::string navigation_column;

    bool operator==(product_location const&) const = default;
  };

  /// One technology's product dictionary, as its columns are read from the file.
  struct product_dictionary {
    std::vector<std::string> product_name;
    std::vector<std::string> creator;
    std::vector<std::string> stage;
    std::vector<std::string> container_name;
    std::vector<std::string> hierarchy_key;
    std::vector<std::string> navigation_container;
    std::vector<std::string> navigation_column;
    /// Absent for a file written before the column existed; otherwise one entry per product.
    std::optional<std::vector<std::string>> declared_creator{};
    /// Absent for a file written before the column existed; otherwise one entry per product.
    std::optional<std::vector<std::string>> product_origin{};
  };

  /// The technology to read a product from, given every technology in the file that holds it.
  /// RNTuple is preferred over TTree. Returns std::nullopt if `holders` is empty.
  std::optional<form::technology::id> choose_read_technology(
    std::span<form::technology::id const> holders);

  /// Catalog of products recorded in a file's dictionaries, keyed by the writer's product_identity.
  /// Complete construction with add() before querying; locations() and select() return references.
  class navigation_catalog {
  public:
    explicit navigation_catalog(std::string file_name);

    /// Adds a technology's dictionary. Throws on inconsistent column lengths, duplicate products
    /// within a hierarchy, or if the technology has already been added.
    void add(form::technology::id technology, product_dictionary const& dictionary);

    /// Records that a technology's dictionary could not be read. Its products are not located,
    /// and a product that is not found names it, since the product may have been there.
    void add_unreadable(form::technology::id technology, std::string reason);

    /// The creators of every product recorded with this label at this stage, in order of the
    /// creator each was written under.
    std::vector<product_creators> creators(std::string const& stage,
                                           std::string const& label) const;
    /// All locations of the product, unique per (technology, hierarchy); empty if none.
    std::vector<product_location> const& locations(product_identity const& key) const;

    /// The location to read the product from for cells of `hierarchy`, preferring RNTuple when
    /// several technologies hold it there. Throws if the file holds no such product there.
    product_location const& select(product_identity const& key,
                                   cell_hierarchy const& hierarchy) const;

    /// For each hierarchy holding the product, the location select() reads it from. Throws if the
    /// file holds no such product.
    std::vector<product_location> read_locations(product_identity const& key) const;

  private:
    [[noreturn]] void missing(product_identity const& key, std::string const& where) const;

    std::string file_name_;
    std::set<form::technology::id> technologies_;
    std::map<product_identity, std::vector<product_location>> locations_;
    /// Declared creators that differ from the creator the product was written under.
    std::map<product_identity, std::string> declared_creators_;
    /// Origins of imported products. Empty string means imported with unknown origin.
    std::map<product_identity, std::string> origin_;
    std::map<form::technology::id, std::string> unreadable_;
  };

  /// Reads one technology's product dictionary from a file. Throws, naming the technology, if the
  /// dictionary cannot be read.
  product_dictionary read_product_dictionary(
    i_storage_reader& storage,
    std::string const& file_name,
    form::technology::id technology,
    form::experimental::config::tech_setting_config const& settings);

  /// Builds a file's catalog from the dictionaries of the technologies its descriptor lists.
  /// Unreadable dictionaries are recorded; malformed dictionaries still cause an error.
  navigation_catalog load_navigation_catalog(
    i_storage_reader& storage,
    std::string const& file_name,
    std::vector<form::technology::id> const& technologies,
    form::experimental::config::tech_setting_config const& settings);

} // namespace form::detail::experimental

#endif // FORM_PERSISTENCE_NAVIGATION_CATALOG_HPP
