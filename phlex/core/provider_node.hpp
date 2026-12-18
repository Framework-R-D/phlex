#ifndef PHLEX_CORE_PROVIDER_NODE_HPP
#define PHLEX_CORE_PROVIDER_NODE_HPP

#include "phlex/core/message.hpp"
#include "phlex/core/provider_bundle.hpp"
#include "phlex/experimental/provider_function.hpp"
#include "phlex/export/core.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/product_specification.hpp"

#include <oneapi/tbb/flow_graph.h>

#include <atomic>
#include <cstddef>
#include <memory>
#include <optional>
#include <source_location>
#include <string>
#include <vector>

namespace phlex::detail {
  struct PHLEX_EXPORT_CORE provider_origin {
    std::optional<identifier> plugin_label;
    std::string source_name;
    std::source_location location;

    std::string to_string() const;
  };

  class PHLEX_EXPORT_CORE provider_node {
  public:
    provider_node(tbb::flow::graph& g,
                  provider_bundle bundle,
                  std::optional<identifier> plugin_label,
                  std::string source_name = {});

    std::string origin() const;
    phlex::experimental::product_specification const& output_product() const noexcept;
    identifier const& layer() const noexcept;
    identifier const& stage() const noexcept;

    tbb::flow::receiver<index_message>* input_port() { return &provider_; }
    tbb::flow::sender<message>& output_port() { return provider_; }
    std::size_t num_calls() const { return calls_.load(); }

  private:
    provider_origin origin_;
    phlex::experimental::product_specification output_;
    identifier layer_;
    identifier stage_;
    tbb::flow::function_node<index_message, message> provider_;
    std::atomic<std::size_t> calls_;
  };

  using provider_node_ptr = std::unique_ptr<provider_node>;
  using provider_nodes = std::vector<provider_node_ptr>;
}

#endif // PHLEX_CORE_PROVIDER_NODE_HPP
