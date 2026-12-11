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
#include "phlex/model/node_name.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/model/type_id.hpp"
#include "phlex/utilities/bulleted_list.hpp"

#include <fmt/format.h>
#include <oneapi/tbb/flow_graph.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <iterator>
#include <map>
#include <memory>
#include <ranges>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

using namespace std::string_literals;

namespace phlex::detail {
  namespace {
    provider_node* find_matching_provider(provider_nodes& providers,
                                          product_selector const& input_product,
                                          phlex::experimental::identifier const& stage)
    {
      auto query = input_product;
      if (query.stage == "CURRENT"_idq) {
        query.stage = stage;
      }
      auto pred = [&query](auto const& p) {
        if (!query.match(p->output_product(), p->layer(), p->stage())) {
          return false;
        }
        auto const& provider_type = p->output_product().type();
        return !query.type.has_exact_type() || !provider_type.has_exact_type() ||
               query.type.exact_compare(provider_type);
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

    struct implicit_candidate {
      std::string_view source_name;
      provider_bundle bundle;

      std::string description() const
      {
        return fmt::format("source '{}', spec: {}, layer: {}, stage: {}",
                           source_name,
                           bundle.spec.to_string(),
                           bundle.layer,
                           bundle.stage);
      }
    };

    std::vector<implicit_candidate> find_matching_implicit_providers(
      source_map const& sources, product_selector const& input_product)
    {
      std::vector<implicit_candidate> result;
      for (auto const& [source_name, src] : sources) {
        // TODO: Eventually, make it impossible to create a stage named "CURRENT"
        // so that we can remove this check.
        auto implicit_providers = src->create_providers(input_product);
        auto const first_from_source = result.size();
        for (auto& provider : implicit_providers) {
          if (provider.stage == "CURRENT") {
            throw std::runtime_error(fmt::format(
              "Implicit provider for product '{}' has stage 'CURRENT', which is reserved.\nThe "
              "implicit provider must provide a stage that is not 'CURRENT'.",
              input_product.to_string()));
          }
          if (!provider.spec.type().has_exact_type()) {
            throw std::runtime_error(fmt::format(
              "Source '{}' returned an implicit provider for '{}' with a missing exact C++ type",
              source_name,
              provider.spec.to_string()));
          }
          if (!input_product.match(provider.spec,
                                   experimental::identifier{provider.layer},
                                   experimental::identifier{provider.stage})) {
            throw std::runtime_error(fmt::format(
              "Source '{}' returned an implicit provider for '{}' (layer: {}, stage: {}) that "
              "does not match {}",
              source_name,
              provider.spec.to_string(),
              provider.layer,
              provider.stage,
              input_product));
          }
          if (input_product.type.has_exact_type() &&
              !input_product.type.exact_compare(provider.spec.type())) {
            throw std::runtime_error(fmt::format(
              "Source '{}' returned an exact C++ type mismatch for '{}': requested '{}', "
              "advertised '{}'",
              source_name,
              provider.spec.to_string(),
              input_product.type.exact_name(),
              provider.spec.type().exact_name()));
          }
          auto previous = result | std::views::drop(first_from_source);
          if (std::ranges::any_of(previous, [&provider](implicit_candidate const& c) {
                return c.bundle.layer == provider.layer && c.bundle.stage == provider.stage &&
                       c.bundle.spec == provider.spec &&
                       c.bundle.spec.type().exact_compare(provider.spec.type());
              })) {
            throw std::runtime_error(fmt::format(
              "Source '{}' returned a duplicate implicit candidate for {}: spec: {}, layer: {}, "
              "stage: {}",
              source_name,
              input_product,
              provider.spec.to_string(),
              provider.layer,
              provider.stage));
          }
          result.emplace_back(source_name, std::move(provider));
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
      for (auto const& [node_name, ports] : head_ports) {
        for (auto const& [input_product, port] : ports) {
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
            make_edge(matched_provider->output_port(), *port);
          } else {
            unconsumed_head_ports[node_name].push_back(
              {.input_product = input_product, .port = port});
          }
        }
      }
      return {std::move(provider_input_ports), std::move(unconsumed_head_ports)};
    }

    struct selected_provider {
      std::string_view source_name;
      provider_node* node;
      std::size_t concurrency;
    };

    provider_node* find_shared_provider(std::span<selected_provider const> selected_providers,
                                        std::string_view source_name,
                                        provider_bundle const& bundle)
    {
      for (auto const& [selected_source, provider, concurrency] : selected_providers) {
        if (selected_source != source_name || provider->output_product() != bundle.spec ||
            provider->layer() != experimental::identifier{bundle.layer} ||
            provider->stage() != experimental::identifier{bundle.stage}) {
          continue;
        }
        auto const& selected_type = provider->output_product().type();
        if (!selected_type.exact_compare(bundle.spec.type())) {
          // Non-aggregate classes lack a structural type_id (valid() is false), so two
          // distinct non-aggregate types compare structurally equal without conflicting.
          if (!selected_type.valid()) {
            continue;
          }
          throw std::runtime_error(
            fmt::format("Source '{}' advertised inconsistent exact C++ types for '{}': '{}' and "
                        "'{}'",
                        source_name,
                        bundle.spec.to_string(),
                        selected_type.exact_name(),
                        bundle.spec.type().exact_name()));
        }
        if (concurrency != bundle.max_concurrency.value) {
          throw std::runtime_error(
            fmt::format("Source '{}' advertised inconsistent concurrency for '{}' across queries",
                        source_name,
                        bundle.spec.to_string()));
        }
        return provider;
      }
      return nullptr;
    }

    std::pair<index_router::provider_input_ports_t, index_router::head_ports_t>
    edges_from_implicit_providers(index_router::head_ports_t const& head_ports,
                                  provider_nodes& providers,
                                  source_map const& sources,
                                  tbb::flow::graph& g,
                                  experimental::identifier const& stage)
    {
      index_router::provider_input_ports_t provider_input_ports;
      index_router::head_ports_t unconsumed_head_ports;
      std::vector<selected_provider> selected_providers;
      std::size_t next_provider_id = 0;
      for (auto const& [node_name, ports] : head_ports) {
        for (auto const& [input_product, port] : ports) {
          auto query = input_product;
          if (query.stage == "CURRENT"_idq) {
            query.stage = stage;
          }
          auto bundles = find_matching_implicit_providers(sources, query);
          if (bundles.empty()) {
            unconsumed_head_ports[node_name].push_back(
              {.input_product = input_product, .port = port});
            continue;
          }

          // For now we require only one implicit provider.  This will change in the future.
          if (bundles.size() > 1ull) {
            auto candidates = bundles | std::views::transform(&implicit_candidate::description);
            auto error_msg = fmt::format(
              "Multiple implicit providers found for product '{}', required by node '{}':\n{}",
              input_product,
              node_name,
              bulleted_list(candidates));
            throw std::runtime_error(error_msg);
          }

          auto& [source_name, bundle] = bundles[0];
          if (auto* shared_provider =
                find_shared_provider(selected_providers, source_name, bundle)) {
            make_edge(shared_provider->output_port(), *port);
            continue;
          }
          auto provider_name = bundle.spec.creator().to_string();
          // The execution name need not be the creator; keep the specification intact.
          while (providers.get(provider_name)) {
            provider_name = fmt::format("implicit_provider_{}", next_provider_id++);
          }
          auto node = std::make_unique<provider_node>(experimental::node_name{provider_name},
                                                      bundle.max_concurrency.value,
                                                      g,
                                                      std::move(bundle.provider_function),
                                                      std::move(bundle.spec),
                                                      experimental::identifier{bundle.layer},
                                                      experimental::identifier{bundle.stage});
          auto it =
            provider_input_ports.try_emplace(provider_name, input_product, node->input_port())
              .first;
          // Rewrite the stored layer if it's empty
          if (!input_product.layer) {
            it->second.input_product.layer = node->layer();
          }
          make_edge(node->output_port(), *port);
          selected_providers.push_back({.source_name = source_name,
                                        .node = node.get(),
                                        .concurrency = bundle.max_concurrency.value});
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

    bool has_same_output_product(provider_node const& a, provider_node const& b)
    {
      auto const& spec_a = a.output_product();
      auto const& spec_b = b.output_product();
      if (spec_a.creator() != spec_b.creator() || spec_a.suffix() != spec_b.suffix() ||
          a.layer() != b.layer() || a.stage() != b.stage()) {
        return false;
      }
      if (spec_a.type().has_exact_type() && spec_b.type().has_exact_type()) {
        return spec_a.type().exact_compare(spec_b.type());
      }
      return spec_a.type() == spec_b.type();
    }

    void check_distinguishable_providers(provider_nodes const& providers)
    {
      for (auto it = providers.begin(); it != providers.end(); ++it) {
        for (auto other = std::next(it); other != providers.end(); ++other) {
          if (has_same_output_product(*it->second, *other->second)) {
            auto const& spec = it->second->output_product();
            auto const type_name = spec.type().has_exact_type() ? spec.type().exact_name()
                                                                : fmt::format("{}", spec.type());
            throw std::runtime_error(
              fmt::format("Providers '{}' and '{}' produce indistinguishable output products: "
                          "spec: {}, type: '{}', layer: {}, stage: {}",
                          it->first,
                          other->first,
                          spec.to_string(),
                          type_name,
                          it->second->layer(),
                          it->second->stage()));
          }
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
      check_distinguishable_providers(nodes.providers);
      // This can happen for jobs that only execute the driver, which is helpful for debugging
      return {};
    }

    auto [explicit_provider_input_ports, unconsumed_head_ports] =
      edges_from_explicit_providers(head_ports, nodes.providers, stage);

    auto [implicit_provider_input_ports, unmatched_head_ports] = edges_from_implicit_providers(
      unconsumed_head_ports, nodes.providers, nodes.sources, g, stage);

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

    check_distinguishable_providers(nodes.providers);

    // Make edges to outputs after both implicit and explicit providers have been registered.
    edges_to_outputs(nodes.providers, producers, nodes.outputs);

    // Combine implicit and explicit provider input ports.
    auto provider_input_ports = std::move(explicit_provider_input_ports);
    provider_input_ports.merge(std::move(implicit_provider_input_ports));

    auto multilayer_join_index_ports = multilayer_ports(consumers);

    return std::make_tuple(std::move(provider_input_ports), std::move(multilayer_join_index_ports));
  }
}
