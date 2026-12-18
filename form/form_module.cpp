#include "form/association_products.hpp"
#include "form/product_with_name.hpp"
#include "phlex/configuration.hpp"
#include "phlex/model/association_columns.hpp"
#include "phlex/model/product_store.hpp"
#include "phlex/model/products.hpp"
#include "phlex/module.hpp"

// FORM headers - these need to be available via CMake configuration
// need to set up the build system to find these headers
#include "core/cell_index.hpp"
#include "core/technology.hpp"
#include "form/cell_conversion.hpp"
#include "form/config.hpp"
#include "form/form_writer.hpp"

#include <algorithm>
#include <cassert>
#include <deque>
#include <exception>
#include <format>
#include <iostream>
#include <memory>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

  // Add an output's products, rejecting duplicate (product, file, technology) entries.
  void add_output(form::experimental::config::item_config& output_cfg,
                  phlex::configuration const& output,
                  std::string const& output_name)
  {
    auto const output_file = output.get<std::string>("output_file", "output.root");
    auto const tech_string = output.get<std::string>("technology", "ROOT_TTREE");
    auto const technology = form::technology::from_string(tech_string);
    // TODO: Phlex should provide the products to be written before the algorithm runs.
    auto const products = output.get<std::vector<std::string>>("products");

    std::cout << "  output '" << output_name << "': " << output_file << " (" << tech_string
              << ")\n";

    for (auto const& product : products) {
      auto const& items = output_cfg.get_items();
      if (std::ranges::any_of(items, [&](auto const& item) {
            return item.product_name == product && item.file_name == output_file &&
                   item.technology == technology;
          })) {
        throw std::runtime_error(
          std::format("form_module: product '{}' is configured more than once for output file "
                      "'{}' ({})",
                      product,
                      output_file,
                      tech_string));
      }
      output_cfg.add_item(product, output_file, technology);
    }
  }

  // Support single-output and nested multi-output configurations.
  form::experimental::config::item_config output_config(phlex::configuration const& config)
  {
    form::experimental::config::item_config output_cfg;

    auto const outputs = config.get_if_present<phlex::configuration>("outputs");
    if (!outputs) {
      add_output(output_cfg, config, "default");
      return output_cfg;
    }

    auto const keys = config.keys();
    for (auto const* key : {"output_file", "technology", "products"}) {
      if (std::ranges::contains(keys, key)) {
        throw std::runtime_error(std::format(
          "form_module: '{}' cannot be combined with 'outputs'; configure it per output", key));
      }
    }
    auto const names = outputs->keys();
    if (names.empty()) {
      throw std::runtime_error("form_module: 'outputs' must contain at least one output");
    }
    for (auto const& name : names) {
      auto const output = outputs->get<phlex::configuration>(name);
      // Nested outputs must specify their output file.
      if (!std::ranges::contains(output.keys(), "output_file")) {
        throw std::runtime_error(
          std::format("form_module: output '{}' must specify 'output_file'", name));
      }
      add_output(output_cfg, output, name);
    }
    return output_cfg;
  }

  class form_output_module {
  public:
    explicit form_output_module(form::experimental::config::item_config const& output_cfg)
    {
      for (auto const& item : output_cfg.get_items()) {
        configured_products_.insert(item.product_name);
      }
      form::experimental::config::tech_setting_config const tech_cfg;
      form_interface_ =
        std::make_unique<form::experimental::form_writer_interface>(output_cfg, tech_cfg);
    }

    ~form_output_module()
    {
      // Phlex currently has no end-of-job hook for output modules. Finalize here as the last
      // opportunity while the interface is alive. Failures during destruction can only be logged.
      // TODO: Move finalization to an end-of-job hook when one is available.
      try {
        form_interface_->finalize();
      } catch (std::exception const& e) {
        std::cerr << "form_output_module: finalize() failed: " << e.what() << '\n';
      } catch (...) {
        std::cerr << "form_output_module: finalize() failed with an unknown exception\n";
      }
    }

    form_output_module(form_output_module const&) = delete;
    form_output_module& operator=(form_output_module const&) = delete;
    form_output_module(form_output_module&&) = delete;
    form_output_module& operator=(form_output_module&&) = delete;

    // This method is called by Phlex - signature must be: void(product_store const&)
    void save_data_products(phlex::experimental::product_store const& store)
    {
      // Check if store is empty - smart way, check store not products vector
      if (store.empty()) {
        return;
      }

      // STEP 1: Extract metadata from Phlex's product_store

      // The products of a store are written together under the node that made it, one row per
      // data cell. That name is not always the creator a product declares: several providers
      // may declare one creator. The declared creator is what a selector matches and a
      // reference records, so it is recorded with each product for a reader to advertise.
      auto const& creator = store.source();
      auto const& stage = store.stage().trans_get_string();

      auto const cell = form::experimental::to_cell_index(*store.index());

      std::cout << "\n=== form_output_module::save_data_products ===\n";
      std::cout << "Creator: " << creator.to_string() << "\n";
      std::cout << "Stage: " << stage << "\n";
      std::cout << "Data cell: " << cell.id << "\n";
      std::cout << "Number of products: " << store.size() << "\n";

      // STEP 2: Convert each Phlex product to FORM format

      // Collect all products for writing
      std::vector<form::experimental::product_with_name> products;

      // Reserve space for efficiency - avoid reallocations
      products.reserve(store.size());

      // An association is written as several containers, some of which exist only in its
      // layout. The layouts must stay where they are until the write below has finished.
      std::deque<phlex::experimental::association_layout> association_layouts;

      // Iterate through all products in the store
      for (auto const& [product_spec, product_ptr] : store) {
        // product_spec: "tracks" (from the map key)
        // product_ptr: pointer to the actual product data
        assert(product_ptr && "store should not contain null product_ptr");

        std::cout << "  Product: " << product_spec.to_string() << "\n";

        auto const first_new = products.size();

        if (auto const* association = product_ptr->as_association()) {
          // An association that is not written may hold references a file cannot represent.
          auto const label = std::string{product_spec.suffix().text()};
          if (configured_products_.contains(label)) {
            auto const& layout =
              association_layouts.emplace_back(phlex::experimental::layout_for_writing(
                *association, *store.index(), product_spec.to_string()));
            form::experimental::append_association_products(products, label, layout);
          }
        } else {
          // Create FORM product with metadata
          products.emplace_back(std::string{product_spec.suffix().text()}, // label, from map key
                                product_ptr->address(), // data,  from phlex product_base
                                &product_ptr->type()    // type, from phlex product_base
          );
        }

        for (auto& product : products | std::views::drop(first_new)) {
          product.declared_creator = product_spec.creator().to_string();
          product.product_origin = std::string{store.origin_of(*product_ptr)};
        }
      }

      // STEP 3: Send everything to FORM for persistence

      // The cell is passed once for the entire product collection.
      form_interface_->write(creator.to_string(), stage, cell, products);
      std::cout << "Wrote " << products.size() << " products to FORM\n";
    }

  private:
    std::unique_ptr<form::experimental::form_writer_interface> form_interface_;
    std::set<std::string> configured_products_;
  };

}

PHLEX_REGISTER_ALGORITHMS(m, config)
{
  std::cout << "Registering FORM output module...\n";

  std::cout << "Configuration:\n";
  auto const output_cfg = output_config(config);

  // Phlex needs an OBJECT
  // Create the FORM output module
  auto form_output = m.make<form_output_module>(output_cfg);

  // Phlex needs a MEMBER FUNCTION to call
  // Register the callback that Phlex will invoke
  form_output.output("save_data_products", &form_output_module::save_data_products);

  std::cout << "FORM output module registered successfully\n";
}
