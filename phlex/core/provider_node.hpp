#ifndef PHLEX_CORE_PROVIDER_NODE_HPP
#define PHLEX_CORE_PROVIDER_NODE_HPP

#include "phlex/core/message.hpp"
#include "phlex/core/provider_bundle.hpp"
#include "phlex/experimental/provider_function.hpp"
#include "phlex/export/core.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/utilities/simple_ptr_map.hpp"

#include <oneapi/tbb/flow_graph.h>

#include <atomic>
#include <cstddef>
#include <memory>

namespace phlex::detail {
  class PHLEX_EXPORT_CORE provider_node {
  public:
    provider_node(tbb::flow::graph& g, node_name algo_name, provider_bundle bundle);

    provider_node(node_name algo_name,
                  std::size_t concurrency,
                  tbb::flow::graph& g,
                  phlex::experimental::provider_function provider_func,
                  phlex::experimental::product_specification output_spec,
                  identifier output_layer,
                  identifier stage);

    node_name const& name() const noexcept;
    phlex::experimental::product_specification const& output_product() const noexcept;
    identifier const& layer() const noexcept;
    identifier const& stage() const noexcept;

    tbb::flow::receiver<index_message>* input_port() { return &provider_; }
    tbb::flow::sender<message>& output_port() { return provider_; }
    std::size_t num_calls() const { return calls_.load(); }

  private:
    node_name name_;
    phlex::experimental::product_specification output_;
    identifier layer_;
    identifier stage_;
    tbb::flow::function_node<index_message, message> provider_;
    std::atomic<std::size_t> calls_;
  };

  using provider_node_ptr = std::unique_ptr<provider_node>;
  using provider_nodes = simple_ptr_map<provider_node_ptr>;
}

#endif // PHLEX_CORE_PROVIDER_NODE_HPP
