#ifndef PHLEX_CORE_OBSERVER_NODE_HPP
#define PHLEX_CORE_OBSERVER_NODE_HPP

#include "phlex/core/concepts.hpp"
#include "phlex/core/consumer.hpp"
#include "phlex/core/declared_observer.hpp"
#include "phlex/core/fwd.hpp"
#include "phlex/core/input_arguments.hpp"
#include "phlex/core/join_registration.hpp"
#include "phlex/core/message.hpp"
#include "phlex/core/multilayer_join_node.hpp"
#include "phlex/core/node_builder.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/core/resource_api.hpp"
#include "phlex/metaprogramming/type_deduction.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/handle.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/model/product_store.hpp"
#include "phlex/phlex_core_export.hpp"
#include "phlex/utilities/simple_ptr_map.hpp"

#include <oneapi/tbb/flow_graph.h>

#include <atomic>
#include <concepts>
#include <cstddef>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace phlex::detail {

  template <typename AlgorithmBits, typename... Resources>
  class observer_node : public declared_observer {
    using function_t = AlgorithmBits::algorithm_type;
    static constexpr auto num_resources = sizeof...(Resources);
    static constexpr auto num_products = AlgorithmBits::number_inputs - num_resources;
    using input_product_types = AlgorithmBits::template input_parameters<num_products>;
    static constexpr auto num_expanded_ports = number_ports_for<input_product_types>;
    using builder =
      node_builder<messages_t<num_expanded_ports>, no_outputs_t, std::tuple<Resources...>>;
    using node_t = builder::node_t;

  public:
    static constexpr auto number_output_products = 0;

    observer_node(phlex::experimental::node_name algo_name,
                  std::size_t concurrency,
                  std::vector<std::string> predicates,
                  tbb::flow::graph& g,
                  AlgorithmBits alg,
                  product_selectors input_products,
                  resource_catalog& resources) :
      declared_observer{std::move(algo_name), std::move(predicates), std::move(input_products), g},
      join_{make_join_or_none<num_expanded_ports>(g, name().to_string(), layers())},
      observer_{builder::make(
        g,
        concurrency,
        resources,
        alg.release_algorithm(),
        [this](function_t const& ft,
               messages_t<num_expanded_ports> const& messages,
               auto&&... resource_tokens) {
          call(ft, messages, std::make_index_sequence<num_products>{}, resource_tokens...);
          ++calls_;
        })}
    {
      if constexpr (num_expanded_ports > 1ull) {
        make_edge(join_, observer_);
      }
    }

  private:
    tbb::flow::receiver<message>& port_for(product_selector const& input_product) override
    {
      return receiver_for<num_expanded_ports>(join_, input(), input_product, observer_);
    }

    tbb::flow::receiver<message>& port_for_ordinal(std::size_t input_ordinal) override
    {
      return receiver_for<num_expanded_ports>(join_, input_ordinal, observer_);
    }

    template <std::size_t... Is>
    void call(function_t const& ft,
              messages_t<num_expanded_ports> const& messages,
              std::index_sequence<Is...>,
              auto&&... resource_tokens)
    {
      std::invoke(ft, std::get<Is>(input_).retrieve(messages)..., resource_tokens...);
    }

    join_registration index_ports_for() final { return join_.index_ports(); }
    std::size_t num_calls() const final { return calls_.load(); }

    input_retriever_types<input_product_types> input_{input_arguments<input_product_types>()};
    join_or_none_t<num_expanded_ports> join_;
    node_t observer_;
    std::atomic<std::size_t> calls_;
  };
}

#endif // PHLEX_CORE_OBSERVER_NODE_HPP
