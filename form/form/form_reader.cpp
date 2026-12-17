// Copyright (C) 2025 ...

#include "form_reader.hpp"

#include "core/cell_index.hpp"
#include "form/config.hpp"
#include "form/product_with_name.hpp"
#include "persistence/ipersistence_reader.hpp"

#include <string>
#include <typeinfo>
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

  std::vector<std::string> form_reader_interface::indices(std::string const& creator,
                                                          std::string const& stage,
                                                          std::string const& product_name)
  {
    return pers_reader_->list_indices(creator, stage, product_name);
  }

  form::detail::experimental::input_contents form_reader_interface::products()
  {
    return pers_reader_->list_products();
  }
}
