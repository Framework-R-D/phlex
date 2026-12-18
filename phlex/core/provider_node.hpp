#ifndef PHLEX_CORE_PROVIDER_NODE_HPP
#define PHLEX_CORE_PROVIDER_NODE_HPP

#include "phlex/concurrency.hpp"
#include "phlex/core/message.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/phlex_core_export.hpp"
#include "phlex/utilities/simple_ptr_map.hpp"

#include <oneapi/tbb/flow_graph.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace phlex::experimental {
  // This implicit-provider construction API is experimental and may change before promotion.
  using provider_function = std::function<product_ptr(data_cell_index const&)>;
}

namespace phlex {
  /// @brief Description of one implicit provider, returned by @c source::create_providers().
  struct PHLEX_CORE_EXPORT provider_bundle {
    /// Called once per data cell of @c layer; wrap the product with
    /// @c experimental::product_for(value).
    experimental::provider_function provider_function;
    /// Maximum number of simultaneous calls of @c provider_function.
    concurrency max_concurrency;
    /// Creator, suffix and type of the product.
    experimental::product_specification spec;
    /// Data layer of the product.
    std::string layer;
    /// Stage of the product; must be a real stage name, not @c "CURRENT".
    std::string stage;
    /// Name of the provider node, which must be unique among providers.  When unset it is the
    /// product's creator, so a source that provides several products of one creator names
    /// each provider here.
    std::optional<experimental::node_name> name{};
  };

  using provider_bundles = std::vector<provider_bundle>;
}

namespace phlex::detail {
  class PHLEX_CORE_EXPORT provider_node {
  public:
    provider_node(tbb::flow::graph& g, provider_bundle bundle);

    provider_node(phlex::experimental::node_name algo_name,
                  std::size_t concurrency,
                  tbb::flow::graph& g,
                  phlex::experimental::provider_function provider_func,
                  phlex::experimental::product_specification output_spec,
                  phlex::experimental::identifier output_layer,
                  phlex::experimental::identifier stage);

    phlex::experimental::node_name const& name() const noexcept;
    phlex::experimental::product_specification const& output_product() const noexcept;
    phlex::experimental::identifier const& layer() const noexcept;
    phlex::experimental::identifier const& stage() const noexcept;

    tbb::flow::receiver<index_message>* input_port() { return &provider_; }
    tbb::flow::sender<message>& output_port() { return provider_; }
    std::size_t num_calls() const { return calls_.load(); }

  private:
    phlex::experimental::node_name name_;
    phlex::experimental::product_specification output_;
    phlex::experimental::identifier layer_;
    phlex::experimental::identifier stage_;
    tbb::flow::function_node<index_message, message> provider_;
    std::atomic<std::size_t> calls_;
  };

  using provider_node_ptr = std::unique_ptr<provider_node>;
  using provider_nodes = simple_ptr_map<provider_node_ptr>;
}

#endif // PHLEX_CORE_PROVIDER_NODE_HPP
