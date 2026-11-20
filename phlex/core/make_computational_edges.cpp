#include "phlex/core/make_computational_edges.hpp"

#include "phlex/core/consumer.hpp"
#include "phlex/core/declared_output.hpp"
#include "phlex/core/filter.hpp"
#include "phlex/core/index_router.hpp"
#include "phlex/core/join_registration.hpp"
#include "phlex/core/message.hpp"
#include "phlex/core/node_catalog.hpp"
#include "phlex/core/producer_catalog.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/core/provider_node.hpp"
#include "phlex/core/source.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/utilities/bulleted_list.hpp"

#include <fmt/format.h>
#include <oneapi/tbb/flow_graph.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cassert>
#include <map>
#include <memory>
#include <ranges>
#include <set>
#include <span>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

using namespace std::string_literals;

namespace phlex::detail {
  namespace {
    std::vector<provider_node*> find_matching_providers(
      provider_nodes& providers,
      product_selector const& input_product,
      phlex::experimental::identifier const& stage)
    {
      auto query = input_product;
      if (query.stage == "CURRENT"_idq) {
        query.stage = stage;
      }
      auto pred = [&query](auto const& p) {
        return query.match(p->output_product(), p->layer(), p->stage());
      };
      auto proj = [](auto const& pair) -> provider_node* { return pair.second.get(); };

      auto candidates = providers | std::views::transform(proj) | std::views::filter(pred) |
                        std::ranges::to<std::vector>();
      // Providers of one product at one stage may coexist if they serve different layer paths.
      auto const conflict = [](provider_node const* a, provider_node const* b) {
        return a != b and (a->layer() == b->layer() or a->output_product() != b->output_product() or
                           a->stage() != b->stage());
      };
      bool const ambiguous = std::ranges::any_of(candidates, [&](auto const* a) {
        return std::ranges::any_of(candidates, [&](auto const* b) { return conflict(a, b); });
      });
      if (ambiguous) {
        auto items = candidates | std::views::transform([](provider_node* p) {
                       return fmt::format("spec: {}, layer: {}, stage: {}",
                                          p->output_product().to_string(),
                                          p->layer(),
                                          p->stage());
                     });
        throw std::runtime_error(fmt::format("Multiple explicit providers found for {}:\n{}",
                                             input_product.to_string(),
                                             bulleted_list(items)));
      }
      return candidates;
    }

    provider_bundles find_matching_implicit_providers(source_map const& sources,
                                                      product_selector const& input_product)
    {
      provider_bundles result;
      for (auto const& src : sources | std::views::values) {
        // TODO: Eventually, make it impossible to create a stage named "CURRENT"
        // so that we can remove this check.
        auto implicit_providers = src->create_providers(input_product);
        for (auto const& provider : implicit_providers) {
          if (provider.stage == "CURRENT") {
            throw std::runtime_error(fmt::format(
              "Implicit provider for product '{}' has stage 'CURRENT', which is reserved.\nThe "
              "implicit provider must provide a stage that is not 'CURRENT'.",
              input_product.to_string()));
          }
        }
        result.append_range(std::views::as_rvalue(implicit_providers));
      }
      return result;
    }

    std::pair<index_router::provider_input_ports_t, index_router::head_ports_t>
    edges_from_explicit_providers(index_router::head_ports_t const& head_ports,
                                  provider_nodes& explicit_providers,
                                  phlex::experimental::identifier const& stage)
    {
      assert(!head_ports.empty());

      index_router::provider_input_ports_t provider_input_ports;
      index_router::head_ports_t unconsumed_head_ports;
      for (auto const& [node_name, ports] : head_ports) {
        for (auto const& [input_product, port] : ports) {
          // Find the provider that has the right product name (hidden in the
          // output port) and the right family (hidden in the input port).
          auto const matched_providers =
            find_matching_providers(explicit_providers, input_product, stage);
          for (auto* matched_provider : matched_providers) {
            auto const provider_name = matched_provider->name().to_string();
            auto&& [it, _] = provider_input_ports.try_emplace(
              provider_name, input_product, matched_provider->input_port());
            // Index routing follows the provider's layer, not the selector's.
            it->second.input_product.layer = matched_provider->layer();
            spdlog::debug("Connecting provider {} to node {} (product: {})",
                          provider_name,
                          node_name,
                          input_product.to_string());
            make_edge(matched_provider->output_port(), *port);
          }
          if (matched_providers.empty()) {
            unconsumed_head_ports[node_name].push_back(
              {.input_product = input_product, .port = port});
          }
        }
      }
      return {std::move(provider_input_ports), std::move(unconsumed_head_ports)};
    }

    std::pair<index_router::provider_input_ports_t, index_router::head_ports_t>
    edges_from_implicit_providers(index_router::head_ports_t const& head_ports,
                                  provider_nodes& providers,
                                  source_map const& sources,
                                  tbb::flow::graph& g)
    {
      index_router::provider_input_ports_t provider_input_ports;
      index_router::head_ports_t unconsumed_head_ports;
      for (auto const& [node_name, ports] : head_ports) {
        for (auto const& [input_product, port] : ports) {
          // A provider that serves a layer can supply any selector whose layer ends with it.
          // The consumer filters out the cells that it does not select.
          auto existing_provider_it = std::ranges::find_if(
            provider_input_ports, [&input_product](auto const& provider_entry) {
              auto const& provider_selector = provider_entry.second.input_product;
              if (input_product.layer and
                  (not provider_selector.layer or
                   not input_product.layer->ends_with(provider_selector.layer))) {
                return false;
              }
              auto selector = input_product;
              selector.layer = {};
              auto provided = provider_selector;
              provided.layer = {};
              return selector.match(provided);
            });

          if (existing_provider_it != provider_input_ports.end()) {
            auto* provider = providers.get(existing_provider_it->first);
            assert(provider != nullptr);
            make_edge(provider->output_port(), *port);
            continue;
          }

          // If we have a source node that can produce this product, use it.
          auto bundles = find_matching_implicit_providers(sources, input_product);
          if (bundles.empty()) {
            unconsumed_head_ports[node_name].push_back(
              {.input_product = input_product, .port = port});
            continue;
          }

          // For now we require only one implicit provider.  This will change in the future.
          if (bundles.size() > 1ull) {
            auto error_msg = fmt::format(
              "Multiple implicit providers found for product '{}', required by node '{}':\n",
              input_product,
              node_name);
            throw std::runtime_error(error_msg);
          }

          auto& bundle = bundles[0];
          auto node = std::make_unique<provider_node>(g, std::move(bundle));
          auto const provider_name = node->name().to_string();
          if (provider_input_ports.contains(provider_name)) {
            throw std::runtime_error(
              fmt::format("Failed to create implicit provider for product selector '{}'\n"
                          "Implicit providers not yet supported for creators that created multiple "
                          "data products",
                          input_product));
          }
          if (providers.get(provider_name)) {
            throw std::runtime_error(
              fmt::format("Failed to create implicit provider for product selector '{}'\n"
                          "Implicit provider for this product has the name '{}' (derived from "
                          "its node name), which conflicts with an existing provider. "
                          "Providers must have unique names.",
                          input_product,
                          provider_name));
          }
          auto it =
            provider_input_ports.try_emplace(provider_name, input_product, node->input_port())
              .first;
          // Index routing follows the provider's layer, not the selector's.
          it->second.input_product.layer = node->layer();
          make_edge(node->output_port(), *port);
          providers.try_emplace(provider_name, std::move(node));
        }
      }
      return {std::move(provider_input_ports), std::move(unconsumed_head_ports)};
    }

    index_router::head_ports_t edges_within_computational_graph(
      producer_catalog const& producers,
      std::map<std::string, filter>& filters,
      std::span<consumer* const> consumers,
      phlex::experimental::identifier const& stage)
    {
      index_router::head_ports_t result;
      for (auto* node : consumers) {
        auto const node_name = node->name().to_string();
        tbb::flow::receiver<message>* collector = nullptr;
        if (auto coll_it = filters.find(node_name); coll_it != cend(filters)) {
          collector = &coll_it->second.data_port();
        }

        for (auto const& query : node->input()) {
          auto* receiver_port = collector ? collector : &node->port(query);
          auto producer_ports = producers.find_producers(query, node->name(), stage);
          if (producer_ports.empty()) {
            // Is there a way to detect mis-specified product dependencies?
            result[node_name].push_back({.input_product = query, .port = receiver_port});
            continue;
          }

          for (auto const* producer : producer_ports) {
            make_edge(*producer->output_port, *receiver_port);
          }
        }
      }
      return result;
    }

    std::map<std::string, join_registration> multilayer_ports(std::span<consumer* const> consumers)
    {
      std::map<std::string, join_registration> result;
      for (auto* node : consumers) {
        if (auto const& ports = node->index_ports(); not ports.participants.empty()) {
          result.try_emplace(node->name().to_string(), ports);
        }
      }
      return result;
    }

    void edges_to_outputs(provider_nodes& providers,
                          producer_catalog const& producers,
                          declared_outputs& outputs)
    {
      // Catalog entries describe products, but output modules receive whole stores.
      std::set<tbb::flow::sender<message>*> producer_ports;
      for (auto const& named_port : producers.values()) {
        producer_ports.insert(named_port.output_port);
      }
      for (auto const& [output_name, output_node] : outputs) {
        for (auto const& provider : providers | std::views::values) {
          make_edge(provider->output_port(), output_node->port());
        }
        for (auto* port : producer_ports) {
          make_edge(*port, output_node->port());
        }
      }
    }
  }

  std::tuple<index_router::provider_input_ports_t, std::map<std::string, join_registration>>
  make_computational_edges(node_catalog& nodes,
                           std::map<std::string, filter>& filters,
                           tbb::flow::graph& g,
                           phlex::experimental::identifier const& stage)
  {
    auto const producers = nodes.producers();
    auto const consumers = nodes.consumers();

    auto head_ports = edges_within_computational_graph(producers, filters, consumers, stage);
    if (head_ports.empty()) {
      // This can happen for jobs that only execute the driver, which is helpful for debugging
      return {};
    }

    auto [explicit_provider_input_ports, unconsumed_head_ports] =
      edges_from_explicit_providers(head_ports, nodes.providers, stage);

    auto [implicit_provider_input_ports, unmatched_head_ports] =
      edges_from_implicit_providers(unconsumed_head_ports, nodes.providers, nodes.sources, g);

    if (not unmatched_head_ports.empty()) {
      std::string error_msg{"No provider found for the following required products:\n"};
      for (auto const& [node_name, ports] : unmatched_head_ports) {
        for (auto const& [input_product, _] : ports) {
          error_msg += fmt::format(
            "  - Node '{}' requires product '{}'\n", node_name, input_product.to_string());
        }
      }
      throw std::runtime_error(error_msg);
    }

    // Make edges to outputs after both implicit and explicit providers have been registered.
    edges_to_outputs(nodes.providers, producers, nodes.outputs);

    // Combine implicit and explicit provider input ports.
    auto provider_input_ports = std::move(explicit_provider_input_ports);
    provider_input_ports.merge(std::move(implicit_provider_input_ports));

    auto multilayer_join_index_ports = multilayer_ports(consumers);

    return std::make_tuple(std::move(provider_input_ports), std::move(multilayer_join_index_ports));
  }
}
