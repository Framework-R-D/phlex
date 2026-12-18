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

#include <boost/container_hash/hash.hpp>
#include <fmt/format.h>
#include <oneapi/tbb/flow_graph.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <map>
#include <memory>
#include <ranges>
#include <set>
#include <span>
#include <stdexcept>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace std::string_literals;

namespace phlex::detail {
  namespace {
    using message_edge = std::pair<tbb::flow::sender<message>*, tbb::flow::receiver<message>*>;
    using message_edges = std::unordered_set<message_edge, boost::hash<message_edge>>;
    using implicit_input_sources = std::map<std::pair<std::string, std::size_t>, source*>;

    void connect_once(message_edges& edges,
                      tbb::flow::sender<message>& sender,
                      tbb::flow::receiver<message>& receiver)
    {
      if (edges.emplace(&sender, &receiver).second) {
        make_edge(sender, receiver);
      }
    }

    provider_node* find_matching_provider(provider_nodes& providers,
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
      switch (candidates.size()) {
      case 0:
        return nullptr;
      case 1:
        return candidates[0];
      default:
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
    }

    std::vector<std::pair<provider_bundle, source*>> find_matching_implicit_providers(
      source_map const& sources, product_selector const& input_product)
    {
      std::vector<std::pair<provider_bundle, source*>> result;
      for (auto const& src : sources | std::views::values) {
        // TODO: Eventually, make it impossible to create a stage named "CURRENT"
        // so that we can remove this check.
        auto implicit_providers = src->create_providers(input_product);
        for (auto& provider : implicit_providers) {
          if (provider.stage == "CURRENT") {
            throw std::runtime_error(fmt::format(
              "Implicit provider for product '{}' has stage 'CURRENT', which is reserved.\nThe "
              "implicit provider must provide a stage that is not 'CURRENT'.",
              input_product.to_string()));
          }
          result.emplace_back(std::move(provider), src.get());
        }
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
      message_edges edges;
      for (auto const& [node_name, ports] : head_ports) {
        for (auto const& input : ports) {
          auto const& [input_product, port, ordinal] = input;
          // Find the provider that has the right product name (hidden in the
          // output port) and the right family (hidden in the input port).
          if (auto* matched_provider =
                find_matching_provider(explicit_providers, input_product, stage)) {
            auto const provider_name = matched_provider->name().to_string();
            auto&& [it, _] = provider_input_ports.try_emplace(
              provider_name, input_product, matched_provider->input_port());
            // Rewrite the stored layer if it's empty
            if (!input_product.layer) {
              it->second.input_product.layer = matched_provider->layer();
            }
            spdlog::debug("Connecting provider {} to node {} (product: {})",
                          provider_name,
                          node_name,
                          input_product.to_string());
            connect_once(edges, matched_provider->output_port(), *port);
          } else {
            unconsumed_head_ports[node_name].push_back(input);
          }
        }
      }
      return {std::move(provider_input_ports), std::move(unconsumed_head_ports)};
    }

    std::pair<index_router::provider_input_ports_t, index_router::head_ports_t>
    edges_from_implicit_providers(index_router::head_ports_t const& head_ports,
                                  provider_nodes& providers,
                                  source_map const& sources,
                                  tbb::flow::graph& g,
                                  implicit_input_sources& input_sources)
    {
      index_router::provider_input_ports_t provider_input_ports;
      index_router::head_ports_t unconsumed_head_ports;
      std::map<std::string, source*> provider_sources;
      message_edges edges;
      for (auto const& [node_name, ports] : head_ports) {
        for (auto const& input : ports) {
          auto const& [input_product, port, ordinal] = input;
          auto existing_provider_it = std::ranges::find_if(
            provider_input_ports, [&input_product](auto const& provider_entry) {
              return input_product.match(provider_entry.second.input_product);
            });

          if (existing_provider_it != provider_input_ports.end()) {
            auto* provider = providers.get(existing_provider_it->first);
            assert(provider != nullptr);
            connect_once(edges, provider->output_port(), *port);
            input_sources.emplace(std::pair{node_name, ordinal},
                                  provider_sources.at(existing_provider_it->first));
            continue;
          }

          // If we have a source node that can produce this product, use it.
          auto bundles = find_matching_implicit_providers(sources, input_product);
          if (bundles.empty()) {
            unconsumed_head_ports[node_name].push_back(input);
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

          auto& [bundle, src] = bundles.front();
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
          // Rewrite the stored layer if it's empty
          if (!input_product.layer) {
            it->second.input_product.layer = node->layer();
          }
          connect_once(edges, node->output_port(), *port);
          provider_sources.emplace(provider_name, src);
          input_sources.emplace(std::pair{node_name, ordinal}, src);
          providers.try_emplace(provider_name, std::move(node));
        }
      }
      return {std::move(provider_input_ports), std::move(unconsumed_head_ports)};
    }

    void validate_reference_locators(producer_catalog const& producers,
                                     provider_nodes const& providers,
                                     std::span<consumer* const> consumers,
                                     phlex::experimental::identifier const& stage)
    {
      using namespace phlex::experimental;
      for (auto const* node : consumers) {
        for (auto query : node->input()) {
          if (not query.reference_input) {
            continue;
          }
          query.type = {};
          if (query.stage == "CURRENT"_idq) {
            query.stage = stage;
          }
          std::set<std::tuple<node_name, suffix_t, identifier, identifier>> locators;
          std::vector<std::pair<product_specification, identifier>> known;
          std::vector<product_specification> unknown;
          auto add = [&](product_specification const& spec,
                         identifier const& layer,
                         identifier const& product_stage) {
            if (not query.match(spec, layer, product_stage)) {
              return;
            }
            if (not locators.emplace(spec.creator(), spec.suffix(), layer, product_stage).second) {
              throw std::runtime_error(fmt::format("Ambiguous persistent reference locator for {} "
                                                   "required by {}: {} (layer {}, stage {}).",
                                                   query,
                                                   node->name().to_string(),
                                                   spec.to_string(),
                                                   layer,
                                                   product_stage));
            }
            known.emplace_back(spec, product_stage);
          };
          for (auto const& provider : providers | std::views::values) {
            add(provider->output_product(), provider->layer(), provider->stage());
          }
          for (auto const& [suffix, output] : producers.entries()) {
            product_specification spec{output.node, suffix, output.type};
            if (output.output_layer) {
              add(spec, *output.output_layer, stage);
            } else if (query.match(spec) and (not query.stage or *query.stage == stage)) {
              unknown.push_back(std::move(spec));
            }
          }
          std::set<std::pair<node_name, suffix_t>> unknown_locators;
          for (auto const& spec : unknown) {
            if (not unknown_locators.emplace(spec.creator(), spec.suffix()).second) {
              throw std::runtime_error(
                "Ambiguous persistent reference locator in computational outputs.");
            }
            for (auto const& [other, product_stage] : known) {
              if (product_stage == stage and other.creator() == spec.creator() and
                  other.suffix() == spec.suffix()) {
                throw std::runtime_error(fmt::format(
                  "Cannot validate reference locator {}: computational output layer is unknown "
                  "and another publisher uses the same creator, suffix and stage.",
                  spec.to_string()));
              }
            }
          }
        }
      }
    }

    index_router::head_ports_t edges_within_computational_graph(
      producer_catalog const& producers,
      std::map<std::string, filter>& filters,
      std::span<consumer* const> consumers,
      phlex::experimental::identifier const& stage)
    {
      index_router::head_ports_t result;
      message_edges edges;
      for (auto* node : consumers) {
        auto const node_name = node->name().to_string();
        filter* collector = nullptr;
        if (auto coll_it = filters.find(node_name); coll_it != cend(filters)) {
          collector = &coll_it->second;
        }

        auto const& queries = node->input();
        if (collector and std::ranges::any_of(queries, &product_selector::reference_input)) {
          auto const& layers = node->layers();
          if (not std::ranges::all_of(layers,
                                      [&](auto const& layer) { return layer == layers.front(); })) {
            throw std::runtime_error(
              fmt::format("Filtered resolved inputs across data layers are not supported for {}; "
                          "resolve ancestor inputs in a predicate or unfiltered transform first.",
                          node_name));
          }
        }
        for (std::size_t input_ordinal = 0; input_ordinal != queries.size(); ++input_ordinal) {
          auto const& query = queries[input_ordinal];
          auto* receiver_port =
            collector ? &collector->data_port(input_ordinal) : &node->port_at(input_ordinal);
          auto producer_ports = producers.find_producers(query, node->name(), stage);
          if (producer_ports.empty()) {
            // Is there a way to detect mis-specified product dependencies?
            result[node_name].push_back(
              {.input_product = query, .port = receiver_port, .ordinal = input_ordinal});
            continue;
          }

          for (auto const* producer : producer_ports) {
            connect_once(edges, *producer->output_port, *receiver_port);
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

    validate_reference_locators(producers, nodes.providers, consumers, stage);

    auto head_ports = edges_within_computational_graph(producers, filters, consumers, stage);
    if (head_ports.empty()) {
      // This can happen for jobs that only execute the driver, which is helpful for debugging
      return {};
    }

    auto [explicit_provider_input_ports, unconsumed_head_ports] =
      edges_from_explicit_providers(head_ports, nodes.providers, stage);

    implicit_input_sources input_sources;
    auto [implicit_provider_input_ports, unmatched_head_ports] = edges_from_implicit_providers(
      unconsumed_head_ports, nodes.providers, nodes.sources, g, input_sources);

    validate_reference_locators(producers, nodes.providers, consumers, stage);

    if (not unmatched_head_ports.empty()) {
      std::string error_msg{"No provider found for the following required products:\n"};
      for (auto const& [node_name, ports] : unmatched_head_ports) {
        for (auto const& input : ports) {
          auto const& input_product = input.input_product;
          error_msg += fmt::format(
            "  - Node '{}' requires product '{}'\n", node_name, input_product.to_string());
          if (auto const& target = input_product.reference_target) {
            std::string provenance;
            if (auto const it = input_sources.find({node_name, target->association_ordinal});
                it != input_sources.end()) {
              auto query = input_product;
              if (query.stage == "CURRENT"_idq) {
                query.stage = stage;
              }
              provenance = it->second->describe_stored_product(query);
            }
            error_msg +=
              fmt::format("    Declared {} association target: {}\n",
                          target->side,
                          provenance.empty() ? "association input file provenance is unavailable."
                                             : provenance);
          }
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
