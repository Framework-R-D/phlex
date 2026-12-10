#include "phlex/core/consumer.hpp"

#include "phlex/core/join_registration.hpp"
#include "phlex/core/message.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/utilities/bulleted_list.hpp"

#include <fmt/format.h>
#include <oneapi/tbb/flow_graph.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {
  std::vector<phlex::experimental::identifier> layers_from(phlex::product_selectors const& queries)
  {
    std::vector<phlex::experimental::identifier> result;
    result.reserve(queries.size());
    for (auto const& query : queries) {
      if (query.layer) {
        result.push_back(query.layer);
      }
    }
    return result;
  }

  void validate_layers(phlex::detail::require_layers layers_required,
                       phlex::product_selectors const& inputs,
                       phlex::experimental::node_name const& algo)
  {
    using namespace phlex::detail;
    if (layers_required == require_layers::multi_input_only && inputs.size() <= 1) {
      return;
    }
    std::vector<std::string> err_selectors{};
    for (auto const& p : inputs) {
      if (!p.layer) {
        err_selectors.push_back(p.to_string());
      }
    }
    if (!err_selectors.empty()) {
      std::string const error =
        fmt::format("Must specify layers in the product selectors for node {}:\n"
                    "  (Only invalid selectors are listed)\n{}",
                    algo.to_string(),
                    bulleted_list(err_selectors));
      throw std::runtime_error(error);
    }
  }
}

namespace phlex::detail {
  consumer::consumer(phlex::experimental::node_name name,
                     std::vector<std::string> predicates,
                     product_selectors input_products,
                     tbb::flow::graph& graph,
                     require_layers layers_required) :
    name_{std::move(name)},
    predicates_{std::move(predicates)},
    graph_{graph},
    input_products_{std::move(input_products)},
    layers_{layers_from(input_products_)},
    accepted_cells_(input_products_.size())
  {
    validate_layers(layers_required, input_products_, this->name());
  }

  consumer::~consumer() = default;

  phlex::experimental::node_name const& consumer::name() const noexcept { return name_; }

  std::vector<std::string> const& consumer::when() const noexcept { return predicates_; }

  tbb::flow::receiver<message>& consumer::port(product_selector const& input_product)
  {
    auto& next = port_for(input_product);
    if (not input_product.layer) {
      return next;
    }
    return checked_port(port_index_for(input_products_, input_product), next);
  }

  tbb::flow::receiver<message>& consumer::port_at(std::size_t const input_ordinal)
  {
    (void)input_products_.at(input_ordinal);
    return checked_port(input_ordinal, port_for_ordinal(input_ordinal));
  }

  tbb::flow::receiver<message>& consumer::port(std::size_t const input_ordinal,
                                               tbb::flow::receiver<message>& next)
  {
    (void)input_products_.at(input_ordinal);
    return checked_port(input_ordinal, next);
  }

  tbb::flow::receiver<message>& consumer::port_for_ordinal(std::size_t const input_ordinal)
  {
    auto const& query = input_products_.at(input_ordinal);
    if (std::ranges::count(input_products_, query) != 1) {
      throw std::runtime_error(fmt::format(
        "Consumer '{}' must implement ordinal routing for repeated input selector '{}'.",
        name_.to_string(),
        query.to_string()));
    }
    return port_for(query);
  }

  tbb::flow::receiver<message>& consumer::checked_port(std::size_t const input_ordinal,
                                                       tbb::flow::receiver<message>& next)
  {
    if (input_products_[input_ordinal].layer) {
      auto& layer_check = layer_checkers_.emplace_back(std::make_unique<layer_check_node_t>(
        graph_, tbb::flow::unlimited, [this, input_ordinal](message const& msg, auto& output) {
          auto const& accepted = accepted_cells_[input_ordinal];
          if (msg.store->layer_name() == layers_[input_ordinal] and
              (not accepted or accepted->contains(msg.store->index()->layer_hash()))) {
            std::get<0>(output).try_put(msg);
          }
        }));
      make_edge(tbb::flow::output_port<0>(*layer_check), next);
      return *layer_check;
    }
    // else
    return next;
  }

  join_registration consumer::index_ports()
  {
    auto result = index_ports_for();
    for (auto& participant : result.participants) {
      if (participant.input_ordinal) {
        participant.accept_cells = [this, input_ordinal = *participant.input_ordinal](
                                     std::unordered_set<std::size_t> cells) {
          accepted_cells_[input_ordinal] = std::move(cells);
        };
      }
    }
    return result;
  }

  product_selectors const& consumer::input() const noexcept { return input_products_; }
  std::vector<phlex::experimental::identifier> const& consumer::layers() const noexcept
  {
    return layers_;
  }
}
