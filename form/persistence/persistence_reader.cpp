// Copyright (C) 2025 ...

#include "persistence_reader.hpp"

#include "core/cell_index.hpp"
#include "core/container_naming.hpp"
#include "core/product_identity.hpp"
#include "core/technology.hpp"
#include "core/token.hpp"
#include "navigation_catalog.hpp"
#include "navigation_rows.hpp"
#include "persistence/ipersistence_reader.hpp"
#include "storage/descriptor.hpp"
#include "storage/istorage.hpp"
#include "util/error.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

using namespace form::detail::experimental;

namespace {
  // ROOT is currently the only implemented major technology for disk files.
  // TODO: When another on-disk format is implemented, use magic-byte detection to identify the file
  // format rather than assuming ROOT here.
  constexpr auto bootstrap_file_format = form::technology::major::root;
}

namespace form::detail::experimental {
  std::unique_ptr<i_persistence_reader> create_persistence_reader()
  {
    return std::make_unique<persistence_reader>();
  }
}

persistence_reader::persistence_reader() : store_reader_(create_storage_reader()) {}

void persistence_reader::configure_tech_settings(
  form::experimental::config::tech_setting_config const& tech_config_settings)
{
  std::scoped_lock const lock{mutex_};
  tech_settings_ = tech_config_settings;
}

void persistence_reader::configure(std::vector<std::string> const& input_files)
{
  std::set<std::string> seen;
  for (auto const& file_name : input_files) {
    if (!seen.insert(file_name).second) {
      error("input file '" + file_name + "' is listed more than once; list each input file once");
    }
  }
  std::scoped_lock const lock{mutex_};
  input_files_ = input_files;
}

void persistence_reader::read(std::string const& creator,
                              std::string const& stage,
                              std::string const& label,
                              std::string const& id,
                              void const** data,
                              std::type_info const& type)
{
  auto const located = [&] {
    std::scoped_lock const lock{mutex_};
    return get_token(creator, stage, label, id);
  }();
  store_reader_->read_container(*located, data, type, tech_settings_);
}

void persistence_reader::read(std::string const& creator,
                              std::string const& stage,
                              std::string const& label,
                              cell_index const& cell,
                              void const** data,
                              std::type_info const& type)
{
  auto const located = [&] {
    std::scoped_lock const lock{mutex_};
    return navigate(product_identity{.creator = creator, .stage = stage, .label = label}, cell);
  }();
  store_reader_->read_container(located, data, type, tech_settings_);
}

void persistence_reader::prime(std::string const& creator,
                               std::string const& stage,
                               std::string const& label,
                               std::type_info const& type)
{
  // Prime the locations selected by the navigation catalog.
  product_identity const product{.creator = creator, .stage = stage, .label = label};
  auto const [file_name, locations] = [&] {
    std::scoped_lock const lock{mutex_};
    auto file = file_of(product);
    auto chosen = catalog_of(file).read_locations(product);
    return std::pair{std::move(file), std::move(chosen)};
  }();
  for (auto const& location : locations) {
    store_reader_->prime(
      token{file_name, location.container_name, location.technology}, type, tech_settings_);
  }
}

std::vector<std::string> persistence_reader::list_indices(std::string const& creator,
                                                          std::string const& stage,
                                                          std::string const& label)
{
  auto const index = [&] {
    std::scoped_lock const lock{mutex_};
    auto const file_name =
      file_of(product_identity{.creator = creator, .stage = stage, .label = label});
    auto const file_technology = technology_for_product(file_name, label);
    std::string const full_label =
      build_full_label(build_row_space_name(file_technology, creator, stage), "index");
    return token{file_name, full_label, file_technology};
  }();
  return store_reader_->list_indices(index, tech_settings_);
}

input_contents persistence_reader::list_products()
{
  std::scoped_lock const lock{mutex_};
  input_contents contents;
  for (auto const& file_name : input_files_) {
    auto const& catalog = catalog_of(file_name);
    for (auto const& [identity, locations] : catalog.products()) {
      stored_product product{.file_name = file_name, .identity = identity, .locations = {}};
      product.locations.reserve(locations.size());
      for (auto const& location : locations) {
        product.locations.push_back(stored_location{.technology = location.technology,
                                                    .hierarchy_key = location.hierarchy_key});
      }
      std::ranges::sort(product.locations);
      contents.products.push_back(std::move(product));
    }
    for (auto const& [technology, reason] : catalog.unreadable()) {
      contents.unreadable.push_back(
        unreadable_dictionary{.file_name = file_name, .technology = technology, .reason = reason});
    }
  }
  return contents;
}

std::unique_ptr<token> persistence_reader::get_token(std::string const& creator,
                                                     std::string const& stage,
                                                     std::string const& label,
                                                     std::string const& id)
{
  auto const file_name =
    file_of(product_identity{.creator = creator, .stage = stage, .label = label});
  auto const file_technology = technology_for_product(file_name, label);

  std::string const row_space = build_row_space_name(file_technology, creator, stage);
  std::string const full_label = build_full_label(row_space, label);
  std::string const index_label = build_full_label(row_space, "index");

  std::uint64_t const row_id =
    store_reader_->get_index(token{file_name, index_label, file_technology}, id, tech_settings_);
  return std::make_unique<token>(file_name, full_label, file_technology, row_id);
}

std::string persistence_reader::file_of(product_identity const& product)
{
  auto const describe = [&] {
    return "product '" + product.label + "' from creator '" + product.creator + "' at stage '" +
           product.stage + "'";
  };
  if (input_files_.empty()) {
    error("no input files are configured, so FORM cannot locate " + describe());
  }

  std::vector<std::string> holders;
  for (auto const& file_name : input_files_) {
    if (!catalog_of(file_name).locations(product).empty()) {
      holders.push_back(file_name);
    }
  }
  if (holders.size() == 1) {
    return holders.front();
  }
  if (holders.empty() && input_files_.size() == 1) {
    // Let the catalog report the missing product; it also names dictionaries it could not read.
    catalog_of(input_files_.front()).read_locations(product);
  }

  auto const& listed = holders.empty() ? input_files_ : holders;
  std::string names;
  for (auto const& file_name : listed) {
    names += (names.empty() ? "'" : ", '") + file_name + "'";
  }
  error(holders.empty() ? "no input file holds " + describe() + "; searched " + names
                        : "several input files hold " + describe() + ": " + names);
}

token persistence_reader::navigate(product_identity const& product, cell_index const& cell)
{
  auto const file_name = file_of(product);
  if (!cell.consistent()) {
    error("data cell " + cell.id + " has " + std::to_string(cell.hierarchy.layer_names.size()) +
          " layer names but " + std::to_string(cell.layer_values.size()) + " layer values");
  }

  auto const& location = catalog_of(file_name).select(product, cell.hierarchy);
  auto const found = rows_of(file_name, location, cell.hierarchy).find(cell.layer_values);

  if (found.presence == cell_presence::present) {
    return token{file_name, location.container_name, location.technology, found.row};
  }
  auto const* const reason = found.presence == cell_presence::absent
                               ? "records the cell, but the product's stream wrote nothing there"
                               : "does not record the cell";
  error("Cannot read product '" + product.label + "' from creator '" + product.creator +
        "' at stage '" + product.stage + "' for data cell " + cell.id + " in file '" + file_name +
        "': navigation table '" + location.navigation_container + "' " + reason);
}

navigation_catalog const& persistence_reader::catalog_of(std::string const& file_name)
{
  if (auto const known = catalogs_.find(file_name); known != catalogs_.end()) {
    return known->second;
  }
  auto catalog =
    load_navigation_catalog(*store_reader_, file_name, technologies_of(file_name), tech_settings_);
  return catalogs_.emplace(file_name, std::move(catalog)).first->second;
}

navigation_rows const& persistence_reader::rows_of(std::string const& file_name,
                                                   product_location const& location,
                                                   cell_hierarchy const& hierarchy)
{
  rows_key key{.file_name = file_name,
               .technology = location.technology,
               .navigation_container = location.navigation_container,
               .navigation_column = location.navigation_column,
               .hierarchy = hierarchy};
  if (auto const known = rows_.find(key); known != rows_.end()) {
    return known->second;
  }
  auto rows = load_navigation_rows(*store_reader_, file_name, location, hierarchy, tech_settings_);
  return rows_.emplace(std::move(key), std::move(rows)).first->second;
}

std::vector<form::technology::id> const& persistence_reader::technologies_of(
  std::string const& file_name)
{
  if (auto const known = file_technologies_.find(file_name); known != file_technologies_.end()) {
    return known->second;
  }

  auto const entries = store_reader_->read_descriptor(file_name, bootstrap_file_format);
  if (!entries) {
    error("file '" + file_name +
          "' carries no layout descriptor, so FORM cannot tell which layout "
          "or which storage technologies it holds");
  }

  auto const version = descriptor_entry(*entries, descriptor_layout_version_key);
  if (!version) {
    error("the layout descriptor in file '" + file_name + "' does not name a layout version");
  }
  check_layout_version(*version, file_name);

  auto const technologies_text = descriptor_entry(*entries, descriptor_technologies_key);
  if (!technologies_text) {
    error("the layout descriptor in file '" + file_name + "' does not name a storage technology");
  }

  return file_technologies_.emplace(file_name, parse_technologies(*technologies_text, file_name))
    .first->second;
}

form::technology::id persistence_reader::technology_for_product(std::string const& file_name,
                                                                std::string const& label)
{
  auto const& technologies = technologies_of(file_name);
  if (technologies.size() == 1) {
    return technologies.front();
  }

  // Product-level technology selection requires the product dictionary.
  std::string names;
  for (auto const& technology : technologies) {
    if (!names.empty()) {
      names += ", ";
    }
    names += form::technology::on_disk_token(technology);
  }

  // The index-based path reads single-technology files only; navigation reads choose per product.
  error("FORM: file '" + file_name + "' contains multiple storage technologies (" + names +
        "); cannot determine the storage technology for product '" + label + "'");
}
