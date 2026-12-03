#include "core/technology.hpp"
#include "form/cell_conversion.hpp"
#include "form/config.hpp"
#include "form/form_reader.hpp"
#include "form/form_source_type_registry.hpp"
#include "form/product_with_name.hpp"
#include "phlex/concurrency.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/core/provider_node.hpp"
#include "phlex/core/source.hpp"
#include "phlex/model/algorithm_name.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/fwd.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/index_generator.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/model/products.hpp"
#include "phlex/source.hpp"

#include <boost/core/demangle.hpp>

#include <cassert>
#include <cstddef>
#include <exception>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <typeindex>
#include <utility>
#include <vector>

namespace {

  phlex::data_cell_index_ptr parse_index_string(std::string const& index_string)
  {
    if (index_string == "[]") {
      return phlex::data_cell_index::job();
    }

    if (index_string.size() < 2 || index_string.front() != '[' || index_string.back() != ']') {
      throw std::runtime_error("Unsupported FORM index format: " + index_string);
    }

    auto current = phlex::data_cell_index::job();
    std::string const body = index_string.substr(1, index_string.size() - 2);
    std::stringstream ss{body};
    std::string component;
    while (std::getline(ss, component, ',')) {
      auto const first = component.find_first_not_of(' ');
      if (first == std::string::npos) {
        continue;
      }
      auto const trimmed = component.substr(first, component.find_last_not_of(' ') - first + 1);
      auto const colon = trimmed.find(':');
      if (colon == std::string::npos || colon == 0 || colon == trimmed.size() - 1) {
        throw std::runtime_error("Unsupported FORM index component: " + trimmed);
      }
      std::string const layer = trimmed.substr(0, colon);
      std::string const number_str = trimmed.substr(colon + 1);
      std::size_t number = 0;
      try {
        std::size_t pos = 0;
        number = std::stoull(number_str, &pos);
        if (pos != number_str.size()) {
          throw std::runtime_error("Unsupported FORM index component: " + trimmed);
        }
      } catch (std::exception const&) {
        throw std::runtime_error("Unsupported FORM index component: " + trimmed);
      }
      current = current->make_child(layer, number);
    }
    return current;
  }

  class form_input_source : public phlex::source {
  public:
    form_input_source(form::experimental::config::item_config const& input_cfg,
                      form::experimental::config::tech_setting_config const& tech_cfg,
                      std::string actual_creator,
                      phlex::experimental::algorithm_name advertised_creator,
                      std::string stage,
                      std::vector<std::string> const& products) :
      reader_(std::make_shared<form::experimental::form_reader_interface>(input_cfg, tech_cfg)),
      actual_creator_(std::move(actual_creator)),
      advertised_creator_(std::move(advertised_creator)),
      stage_(std::move(stage)),
      products_(products)
    {
      // Ensure all builtin types are registered for dynamic dispatch
      form::experimental::ensure_builtin_form_product_types_registered();
    }

    phlex::provider_bundles create_providers(phlex::product_selector const& selector) override
    {
      using namespace phlex::experimental;
      phlex::provider_bundles bundles;

      auto const product_type = selector.type.exact_type();
      auto const* selected_entry = form::experimental::find_form_product_type(product_type);
      if (selected_entry == nullptr || selected_entry->cpp_type == nullptr) {
        return bundles;
      }

      for (auto const& name : products_) {
        product_specification spec{advertised_creator_, suffix_t{name}, selector.type};

        // Read and provide products at the configured stage.
        identifier const selector_layer = selector.layer;
        identifier const product_stage{stage_};

        if (!selector.match(spec, selector_layer, product_stage)) {
          continue;
        }

        reader_->prime(actual_creator_, stage_, name, *selected_entry->cpp_type);

        auto provider_func =
          [this, name, product_type](
            phlex::data_cell_index const& id) -> phlex::experimental::product_ptr {
          return this->read_product_from_form(actual_creator_, name, id, product_type);
        };

        bundles.push_back(
          phlex::provider_bundle{.provider_function = provider_func,
                                 .max_concurrency = phlex::concurrency::serial,
                                 .spec = std::move(spec),
                                 .layer = std::string(selector_layer.trans_get_string()),
                                 .stage = stage_});
      }

      return bundles;
    }

    // Keep index-based cell enumeration for now. Navigation-based payload reads do not require
    // navigation-based cell enumeration; the latter can be considered separately as the current
    // Phlex read workflow does not use form_source::indices() yet.
    // Clang-tidy misdiagnoses the coroutine's generated promise_type access.
    // NOLINTNEXTLINE(readability-static-accessed-through-instance)
    phlex::index_generator indices() override
    {
      if (products_.empty()) {
        co_return;
      }

      for (auto const& index_string :
           reader_->indices(actual_creator_, stage_, products_.front())) {
        co_yield parse_index_string(index_string);
      }
    }

    phlex::experimental::product_ptr read_product_from_form(std::string const& creator,
                                                            std::string const& product_name,
                                                            phlex::data_cell_index const& index,
                                                            std::type_index product_type)
    {
      form::experimental::form_source_type_entry const* entry =
        form::experimental::find_form_product_type(product_type);
      if (entry && entry->cpp_type && entry->product_from_data_fn) {
        form::experimental::product_with_name pb{
          .label = product_name, .data = nullptr, .type = entry->cpp_type};
        auto const cell = form::experimental::to_cell_index(index);
        reader_->read(creator, stage_, cell, pb);
        return entry->product_from_data_fn(pb.data, product_name, cell.id);
      }
      throw std::runtime_error("Unsupported FORM product type: " +
                               boost::core::demangle(product_type.name()));
    }

  private:
    std::shared_ptr<form::experimental::form_reader_interface> reader_;
    std::string actual_creator_;
    phlex::experimental::algorithm_name advertised_creator_;
    std::string stage_;
    std::vector<std::string> products_;
  };
}

PHLEX_REGISTER_SOURCE(s, config)
{
  std::cout << "Registering FORM input source...\n";

  auto const input_file = config.get<std::string>("input_file");
  auto const creator_text = config.get<std::string>("creator");
  // Parse the creator once, here, where its parameter name is known.
  auto const advertised_creator = [&creator_text] {
    try {
      return phlex::experimental::algorithm_name{creator_text};
    } catch (std::invalid_argument const& e) {
      throw std::invalid_argument{std::string{"Invalid parameter 'creator': "} + e.what()};
    }
  }();
  auto const module_label = config.get<std::string>("module_label", "form_source");
  auto const products = config.get<std::vector<std::string>>("products");
  auto const stage = config.get<std::string>("stage");

  std::string actual_creator = creator_text;
  auto const algorithm = config.get_if_present<std::string>("algorithm");
  auto const plugin = config.get_if_present<std::string>("plugin");
  if (algorithm && plugin && !algorithm->empty() && !plugin->empty()) {
    actual_creator = *plugin + ":" + *algorithm;
  }

  form::experimental::config::item_config input_cfg;
  form::experimental::config::tech_setting_config const tech_cfg;
  for (auto const& name : products) {
    // Technology is determined from the input file's descriptor (read-path).
    input_cfg.add_item(name, input_file, form::technology::id{});
  }

  // Register the source object with Phlex
  s.add_source<form_input_source>(
    module_label, input_cfg, tech_cfg, actual_creator, advertised_creator, stage, products);

  std::cout << "FORM input source registered successfully\n";
}
