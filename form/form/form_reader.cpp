// Copyright (C) 2025 ...

#include "form_reader.hpp"

#include "core/cell_index.hpp"
#include "core/product_identity.hpp"
#include "form/config.hpp"
#include "form/product_with_name.hpp"
#include "persistence/ipersistence_reader.hpp"

#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

namespace form::experimental {

  form_reader_interface::form_reader_interface(std::vector<std::string> const& input_files,
                                               config::tech_setting_config const& tech_config) :
    pers_reader_(form::detail::experimental::create_persistence_reader())
  {
    pers_reader_->configure(input_files);
    pers_reader_->configure_tech_settings(tech_config);
  }

  void form_reader_interface::read(std::string const& creator,
                                   std::string const& stage,
                                   std::string const& segment_id,
                                   product_with_name& product)
  {
    pers_reader_->read(creator, stage, product.label, segment_id, &product.data, *product.type);
  }

  void form_reader_interface::read(std::string const& creator,
                                   std::string const& stage,
                                   form::detail::experimental::cell_index const& cell,
                                   product_with_name& product)
  {
    pers_reader_->read(creator, stage, product.label, cell, &product.data, *product.type);
  }

  void form_reader_interface::prime(std::string const& creator,
                                    std::string const& stage,
                                    std::string const& product_name,
                                    std::type_info const& type)
  {
    pers_reader_->prime(creator, stage, product_name, type);
  }

  std::vector<recorded_creator> form_reader_interface::creators(std::string const& stage,
                                                                std::string const& product_name)
  {
    std::vector<recorded_creator> result;
    for (auto& [written, declared, origin] : pers_reader_->list_creators(stage, product_name)) {
      result.push_back({.written = std::move(written),
                        .declared = std::move(declared),
                        .origin = std::move(origin)});
    }
    return result;
  }

  std::vector<std::string> form_reader_interface::indices(std::string const& creator,
                                                          std::string const& stage,
                                                          std::string const& product_name)
  {
    return pers_reader_->list_indices(creator, stage, product_name);
  }
}
