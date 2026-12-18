// Copyright (C) 2025 ...

#include "navigation_catalog.hpp"

#include "core/cell_index.hpp"
#include "core/container_naming.hpp"
#include "core/product_identity.hpp"
#include "core/technology.hpp"
#include "core/token.hpp"
#include "form/config.hpp"
#include "navigation_naming.hpp"
#include "storage/istorage.hpp"
#include "util/error.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace form::detail::experimental;

namespace {

  // Technologies in the order a reader prefers them when several hold the same product.
  constexpr std::array read_preference{form::technology::root_rntuple,
                                       form::technology::root_ttree};

  std::string describe(product_identity const& key)
  {
    return "product '" + key.label + "' from creator '" + key.creator + "' at stage '" + key.stage +
           "'";
  }

  std::string token_list(std::span<form::technology::id const> technologies)
  {
    std::string names;
    for (auto const technology : technologies) {
      if (!names.empty()) {
        names += ", ";
      }
      names += form::technology::on_disk_token(technology);
    }
    return names;
  }

}

namespace form::detail::experimental {

  std::optional<form::technology::id> choose_read_technology(
    std::span<form::technology::id const> holders)
  {
    if (holders.empty()) {
      return std::nullopt;
    }
    if (holders.size() == 1) {
      return holders.front();
    }
    auto const* const preferred =
      std::ranges::find_if(read_preference, [holders](form::technology::id const technology) {
        return std::ranges::find(holders, technology) != holders.end();
      });
    if (preferred == read_preference.end()) {
      error("no read preference among the technologies holding a product: " + token_list(holders));
    }
    return *preferred;
  }

  navigation_catalog::navigation_catalog(std::string file_name) : file_name_(std::move(file_name))
  {
  }

  void navigation_catalog::add(form::technology::id const technology,
                               product_dictionary const& dictionary)
  {
    std::string const token{form::technology::on_disk_token(technology)};
    if (!technologies_.insert(technology).second) {
      error("the product dictionary for '" + token + "' in file '" + file_name_ +
            "' was added twice");
    }

    auto const rows = dictionary.product_name.size();
    for (auto const* column : {&dictionary.creator,
                               &dictionary.stage,
                               &dictionary.container_name,
                               &dictionary.hierarchy_key,
                               &dictionary.navigation_container,
                               &dictionary.navigation_column}) {
      if (column->size() != rows) {
        error("the product dictionary for '" + token + "' in file '" + file_name_ +
              "' has columns of different lengths");
      }
    }

    auto const& declared = dictionary.declared_creator;
    if (declared && declared->size() != rows) {
      error("the product dictionary for '" + token + "' in file '" + file_name_ +
            "' has columns of different lengths");
    }

    auto const& origin = dictionary.product_origin;
    if (origin && origin->size() != rows) {
      error("the product dictionary for '" + token + "' in file '" + file_name_ +
            "' has columns of different lengths");
    }

    for (std::size_t row = 0; row != rows; ++row) {
      product_identity const key{.creator = dictionary.creator[row],
                                 .stage = dictionary.stage[row],
                                 .label = dictionary.product_name[row]};
      if (declared && (*declared)[row] != key.creator) {
        // Technologies holding the same product agree, since one writer recorded both.
        declared_creators_.insert_or_assign(key, (*declared)[row]);
      }
      if (origin) {
        auto const [it, inserted] = origin_.try_emplace(key, (*origin)[row]);
        if (not inserted and it->second != (*origin)[row]) {
          error("conflicting origins for product '" + key.label + "' in file '" + file_name_ + "'");
        }
      }
      auto& found = locations_[key];
      // One technology may hold a product for several hierarchies, but only once per hierarchy.
      auto const same_hierarchy = [&](product_location const& location) {
        return location.technology == technology &&
               location.hierarchy_key == dictionary.hierarchy_key[row];
      };
      if (std::ranges::any_of(found, same_hierarchy)) {
        error("the product dictionary for '" + token + "' in file '" + file_name_ + "' lists " +
              describe(key) + " more than once for hierarchy '" + dictionary.hierarchy_key[row] +
              "'");
      }
      found.push_back(product_location{.technology = technology,
                                       .container_name = dictionary.container_name[row],
                                       .hierarchy_key = dictionary.hierarchy_key[row],
                                       .navigation_container = dictionary.navigation_container[row],
                                       .navigation_column = dictionary.navigation_column[row]});
    }
  }

  std::vector<product_creators> navigation_catalog::creators(std::string const& stage,
                                                             std::string const& label) const
  {
    std::vector<product_creators> result;
    for (auto const& key : locations_ | std::views::keys) {
      if (key.stage == stage && key.label == label) {
        auto const declared = declared_creators_.find(key);
        auto const origin_it = origin_.find(key);
        result.push_back(
          {.written = key.creator,
           .declared = declared == declared_creators_.end() ? key.creator : declared->second,
           .origin = origin_it == origin_.end() ? std::string{} : origin_it->second});
      }
    }
    return result;
  }

  std::vector<product_location> const& navigation_catalog::locations(
    product_identity const& key) const
  {
    static std::vector<product_location> const none;
    auto const found = locations_.find(key);
    return found == locations_.end() ? none : found->second;
  }

  product_location const& navigation_catalog::select(product_identity const& key,
                                                     cell_hierarchy const& hierarchy) const
  {
    auto const wanted = hierarchy_key(hierarchy);
    auto const at_hierarchy = [&wanted](product_location const& location) {
      return location.hierarchy_key == wanted;
    };

    auto const& found = locations(key);
    std::vector<form::technology::id> holders;
    for (auto const& location : found | std::views::filter(at_hierarchy)) {
      holders.push_back(location.technology);
    }
    if (holders.empty()) {
      missing(key, " for hierarchy '" + wanted + "'");
    }

    // `holders` is not empty, so a technology is always chosen.
    auto const chosen = choose_read_technology(holders).value_or(holders.front());
    return *std::ranges::find_if(found, [&](product_location const& location) {
      return at_hierarchy(location) && location.technology == chosen;
    });
  }

  std::vector<product_location> navigation_catalog::read_locations(
    product_identity const& key) const
  {
    auto const& found = locations(key);
    if (found.empty()) {
      missing(key, "");
    }

    // Per hierarchy, keep the location of the technology select() would choose there.
    std::vector<product_location> chosen;
    for (auto const& location : found) {
      std::vector<form::technology::id> holders;
      for (auto const& other : found) {
        if (other.hierarchy_key == location.hierarchy_key) {
          holders.push_back(other.technology);
        }
      }
      if (choose_read_technology(holders) == location.technology) {
        chosen.push_back(location);
      }
    }
    return chosen;
  }

  void navigation_catalog::add_unreadable(form::technology::id const technology, std::string reason)
  {
    if (!technologies_.insert(technology).second) {
      error("the product dictionary for '" +
            std::string{form::technology::on_disk_token(technology)} + "' in file '" + file_name_ +
            "' was added twice");
    }
    unreadable_.emplace(technology, std::move(reason));
  }

  void navigation_catalog::missing(product_identity const& key, std::string const& where) const
  {
    std::string message = "file '" + file_name_ + "' holds no " + describe(key) + where;
    for (auto const& [technology, reason] : unreadable_) {
      message += "; it may be in '" + std::string{form::technology::on_disk_token(technology)} +
                 "', whose product dictionary could not be read: " + reason;
    }
    error(message);
  }

  product_dictionary read_product_dictionary(
    i_storage_reader& storage,
    std::string const& file_name,
    form::technology::id const technology,
    form::experimental::config::tech_setting_config const& settings)
  {
    auto const table = navigation_dictionary_name(technology);
    product_dictionary dictionary;
    try {
      auto const column = [&](std::string_view const name) {
        return storage.read_string_column(
          token{file_name, build_full_label(table, name), technology}, settings);
      };
      dictionary.product_name = column(dictionary_product_name_column);
      dictionary.creator = column(dictionary_creator_column);
      dictionary.stage = column(dictionary_stage_column);
      dictionary.container_name = column(dictionary_container_name_column);
      dictionary.hierarchy_key = column(dictionary_hierarchy_key_column);
      dictionary.navigation_container = column(dictionary_navigation_container_column);
      dictionary.navigation_column = column(dictionary_navigation_column_column);
      try {
        dictionary.declared_creator = column(dictionary_declared_creator_column);
      } catch (column_not_found const&) {
        // The file predates the column, so each product is identified by the creator it was
        // written under.
      }
      try {
        dictionary.product_origin = column(dictionary_product_origin_column);
      } catch (column_not_found const&) {
        // The file predates the column, so each product has unknown origin.
      }
    } catch (std::exception const& e) {
      error("file '" + file_name + "' lists '" +
            std::string{form::technology::on_disk_token(technology)} +
            "' in its descriptor, but its product dictionary '" + table +
            "' cannot be read: " + e.what());
    }
    return dictionary;
  }

  navigation_catalog load_navigation_catalog(
    i_storage_reader& storage,
    std::string const& file_name,
    std::vector<form::technology::id> const& technologies,
    form::experimental::config::tech_setting_config const& settings)
  {
    navigation_catalog catalog{file_name};
    for (auto const technology : technologies) {
      // A dictionary whose first column cannot be read is unreadable and does not prevent reading
      // other technologies. Once that column is read, any failure means it is malformed: fatal.
      try {
        storage.read_string_column(token{file_name,
                                         build_full_label(navigation_dictionary_name(technology),
                                                          dictionary_product_name_column),
                                         technology},
                                   settings);
      } catch (std::runtime_error const& e) {
        catalog.add_unreadable(technology, e.what());
        continue;
      }
      catalog.add(technology, read_product_dictionary(storage, file_name, technology, settings));
    }
    return catalog;
  }

}
