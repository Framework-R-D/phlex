#include "form/association_products.hpp"
#include "form/cell_conversion.hpp"
#include "form/config.hpp"
#include "form/form_reader.hpp"
#include "form/form_source_type_registry.hpp"
#include "form/product_with_name.hpp"
#include "phlex/concurrency.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/core/provider_node.hpp"
#include "phlex/core/source.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/fwd.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/index_generator.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/model/products.hpp"
#include "phlex/source.hpp"

#include <boost/core/demangle.hpp>

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <exception>
#include <iostream>
#include <memory>
#include <optional>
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

  // The creator a product has in the input file and the creator it is advertised under.
  struct product_origin {
    std::string actual_creator;
    phlex::experimental::node_name advertised_creator;
    std::string origin{};
  };

  class form_input_source : public phlex::source {
  public:
    form_input_source(std::string module_label,
                      std::string const& input_file,
                      form::experimental::config::tech_setting_config const& tech_cfg,
                      std::optional<product_origin> configured_origin,
                      std::string stage,
                      std::vector<std::string> const& products) :
      reader_(std::make_shared<form::experimental::form_reader_interface>(
        std::vector<std::string>{input_file}, tech_cfg)),
      module_label_(std::move(module_label)),
      input_file_(input_file),
      configured_origin_(std::move(configured_origin)),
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

      if (!selector.type.has_exact_type()) {
        reject_untyped(selector);
        return bundles;
      }

      auto const product_type = selector.type.exact_type();
      // Copied, because the registry may change before the provider runs.
      auto const entry = [product_type]() -> std::optional<form_source_type_entry> {
        if (auto const* found = form::experimental::find_form_product_type(product_type);
            found != nullptr && found->cpp_type != nullptr) {
          return *found;
        }
        return std::nullopt;
      }();
      if (!entry) {
        return bundles;
      }

      for (auto const& name : products_) {
        if (selector.suffix && selector.suffix->text() != name) {
          continue;
        }
        auto containers = containers_of(*entry, name);
        auto const origin = origin_of(containers.front().label);
        if (!origin) {
          continue;
        }
        product_specification spec{origin->advertised_creator, suffix_t{name}, selector.type};

        // Read and provide products at the configured stage.
        identifier const selector_layer = selector.layer;
        identifier const product_stage{stage_};

        if (!selector.match(spec, selector_layer, product_stage)) {
          continue;
        }

        for (auto const& container : containers) {
          reader_->prime(origin->actual_creator, stage_, container.label, *container.type);
        }

        auto provider_func =
          [this, name, entry = *entry, creator = origin->actual_creator, origin = origin->origin](
            phlex::data_cell_index const& id) -> product_ptr {
          return this->read_product_from_form(entry, creator, name, id, origin);
        };

        // Named after the product as well as its creator, so that the source can provide
        // several products of one creator.
        auto provider_name = node_name::create(
          module_label_, sanitized(origin->advertised_creator.to_string()) + "_" + name);

        bundles.push_back(
          phlex::provider_bundle{.provider_function = provider_func,
                                 .max_concurrency = phlex::concurrency::serial,
                                 .spec = std::move(spec),
                                 .layer = std::string(selector_layer.trans_get_string()),
                                 .stage = stage_,
                                 .name = std::move(provider_name)});
      }

      return bundles;
    }

    std::string describe_stored_product(phlex::product_selector const& selector) override
    {
      auto const file = "association input file '" + input_file_ + "'";
      if (not selector.suffix) {
        return "cannot check " + file + " without a target suffix.";
      }
      auto const label = std::string{selector.suffix->text()};
      auto const stage = selector.stage ? std::string{selector.stage->trans_get_string()} : stage_;
      try {
        auto const creators = reader_->creators(stage, label);
        auto const listed = std::ranges::any_of(creators, [&selector](auto const& creator) {
          return selector.creator_match(phlex::experimental::node_name{creator.declared});
        });
        return "readable product dictionaries in " + file + (listed ? " list" : " do not list") +
               " a matching product for '" + label + "' at stage '" + stage + "'.";
      } catch (std::exception const& error) {
        return "could not inspect " + file + ": " + error.what();
      }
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

      // The type of the product is not known here, so try it as one container and then as an
      // association, which is stored under the labels of its parts.
      auto const& name = products_.front();
      auto label = name;
      auto origin = origin_of(label);
      if (!origin) {
        label = form::experimental::association_label(
          name, form::experimental::association_part::left_index);
        origin = origin_of(label);
      }
      if (!origin) {
        throw std::runtime_error("form_source: input file '" + input_file_ +
                                 "' holds no product '" + name + "' at stage '" + stage_ + "'");
      }

      for (auto const& index_string : reader_->indices(origin->actual_creator, stage_, label)) {
        co_yield parse_index_string(index_string);
      }
    }

  private:
    using form_source_type_entry = form::experimental::form_source_type_entry;
    using form_source_container = form::experimental::form_source_container;

    static std::string sanitized(std::string text)
    {
      std::ranges::replace(text, ':', '_');
      return text;
    }

    // The containers that hold the product; a product of its own type is its only container.
    static std::vector<form_source_container> containers_of(form_source_type_entry const& entry,
                                                            std::string const& name)
    {
      if (entry.is_assembled()) {
        return entry.containers_fn(name);
      }
      return {{.label = name, .type = entry.cpp_type}};
    }

    // The origin of the product stored under 'label', or nothing if the file does not hold it.
    // Without a configured creator the product is advertised under the creator the file
    // records as declared for it, so that references written against that identity find it.
    std::optional<product_origin> origin_of(std::string const& label)
    {
      auto const creators = reader_->creators(stage_, label);
      if (configured_origin_) {
        auto const found = std::ranges::find(creators,
                                             configured_origin_->actual_creator,
                                             &form::experimental::recorded_creator::written);
        auto configured = *configured_origin_;
        if (found != creators.end()) {
          configured.origin = found->origin;
        }
        return configured;
      }
      if (creators.empty()) {
        return std::nullopt;
      }
      if (creators.size() > 1) {
        std::string names;
        for (auto const& creator : creators) {
          names += (names.empty() ? "'" : ", '") + creator.written + "'";
        }
        throw std::runtime_error("form_source: input file '" + input_file_ + "' holds product '" +
                                 label + "' at stage '" + stage_ + "' from several creators (" +
                                 names + "); set 'creator' to choose one");
      }
      try {
        return product_origin{.actual_creator = creators.front().written,
                              .advertised_creator =
                                phlex::experimental::node_name{creators.front().declared},
                              .origin = creators.front().origin};
      } catch (std::invalid_argument const& e) {
        throw std::runtime_error("form_source: input file '" + input_file_ + "' records product '" +
                                 label + "' with a creator that is not a Phlex name: " + e.what());
      }
    }

    // A selector without a type cannot be served, because the file is read by C++ type. That
    // is an error only if the selector names a product this source was configured to provide.
    void reject_untyped(phlex::product_selector const& selector) const
    {
      if (!selector.suffix) {
        return;
      }
      for (auto const& name : products_) {
        if (selector.suffix->text() == name) {
          throw std::runtime_error(
            "form_source: cannot provide product '" + name + "' from '" + input_file_ +
            "' because its selector does not state a C++ type. This happens for the targets of a "
            "resolved association; set the target selector's 'type', for example "
            ".type = make_type_id<std::vector<T>>().");
        }
      }
    }

    phlex::experimental::product_ptr read_product_from_form(form_source_type_entry const& entry,
                                                            std::string const& creator,
                                                            std::string const& product_name,
                                                            phlex::data_cell_index const& index,
                                                            std::string const& origin)
    {
      auto const cell = form::experimental::to_cell_index(index);
      auto const read = [&](form_source_container const& container) -> void const* {
        form::experimental::product_with_name pb{
          .label = container.label, .data = nullptr, .type = container.type};
        reader_->read(creator, stage_, cell, pb);
        return pb.data;
      };
      auto product = [&]() -> phlex::experimental::product_ptr {
        if (entry.is_assembled()) {
          return entry.product_from_containers_fn(read, product_name, cell.id);
        }
        if (entry.product_from_data_fn) {
          return entry.product_from_data_fn(
            read({.label = product_name, .type = entry.cpp_type}), product_name, cell.id);
        }
        throw std::runtime_error("Unsupported FORM product type: " +
                                 boost::core::demangle(entry.cpp_type->name()));
      }();
      // A file written without an origin must not acquire the reader's job stamp.
      product->imported_origin = origin;
      return product;
    }

    std::shared_ptr<form::experimental::form_reader_interface> reader_;
    std::string module_label_;
    std::string input_file_;
    std::optional<product_origin> configured_origin_;
    std::string stage_;
    std::vector<std::string> products_;
  };
}

PHLEX_REGISTER_SOURCE(s, config)
{
  std::cout << "Registering FORM input source...\n";

  auto const input_file = config.get<std::string>("input_file");
  auto const module_label = config.get<std::string>("module_label", "form_source");
  auto const products = config.get<std::vector<std::string>>("products");
  auto const stage = config.get<std::string>("stage");

  // Without 'creator', each product is provided under the creator the file records for it.
  std::optional<product_origin> configured_origin;
  if (auto const creator_text = config.get_if_present<std::string>("creator")) {
    // Parse the creator once, here, where its parameter name is known.
    auto advertised_creator = [&creator_text] {
      try {
        return phlex::experimental::node_name{*creator_text};
      } catch (std::invalid_argument const& e) {
        throw std::invalid_argument{std::string{"Invalid parameter 'creator': "} + e.what()};
      }
    }();

    std::string actual_creator = *creator_text;
    auto const algorithm = config.get_if_present<std::string>("algorithm");
    auto const plugin = config.get_if_present<std::string>("plugin");
    if (algorithm && plugin && !algorithm->empty() && !plugin->empty()) {
      actual_creator = *plugin + ":" + *algorithm;
    }
    configured_origin = product_origin{.actual_creator = std::move(actual_creator),
                                       .advertised_creator = std::move(advertised_creator)};
  }

  form::experimental::config::tech_setting_config const tech_cfg;

  // Register the source object with Phlex
  s.add_source<form_input_source>(
    module_label, module_label, input_file, tech_cfg, configured_origin, stage, products);

  std::cout << "FORM input source registered successfully\n";
}
