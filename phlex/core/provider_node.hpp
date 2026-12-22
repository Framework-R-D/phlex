#ifndef PHLEX_CORE_PROVIDER_NODE_HPP
#define PHLEX_CORE_PROVIDER_NODE_HPP

#include "phlex/core/message.hpp"
#include "phlex/core/node_builder.hpp"
#include "phlex/core/provider_bundle.hpp"
#include "phlex/export/core.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/model/products.hpp"

#include <oneapi/tbb/flow_graph.h>

#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <source_location>
#include <string>
#include <tuple>
#include <utility>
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
    virtual ~provider_node() = default;

    std::string origin() const;
    phlex::experimental::product_specification const& output_product() const noexcept;
    identifier const& layer() const noexcept;
    identifier const& stage() const noexcept;

    virtual tbb::flow::receiver<index_message>* input_port() = 0;
    virtual tbb::flow::sender<message>& output_port() = 0;
    std::size_t num_calls() const noexcept { return calls_.load(); }

  protected:
    provider_node(provider_origin origin,
                  experimental::product_specification output,
                  identifier layer,
                  identifier stage);
    message make_message(index_message const& input, experimental::product_ptr product);

  private:
    provider_origin origin_;
    phlex::experimental::product_specification output_;
    identifier layer_;
    identifier stage_;
    std::atomic<std::size_t> calls_;
  };

  class PHLEX_EXPORT_CORE implicit_provider_node final : public provider_node {
  public:
    implicit_provider_node(tbb::flow::graph& g,
                           provider_bundle bundle,
                           std::optional<identifier> plugin_label,
                           std::string source_name);

    tbb::flow::receiver<index_message>* input_port() override { return &provider_; }
    tbb::flow::sender<message>& output_port() override { return provider_; }

  private:
    tbb::flow::function_node<index_message, message> provider_;
  };

  template <typename... Resources>
  class explicit_provider_node final : public provider_node {
    using builder = node_builder<index_message, std::tuple<message>, std::tuple<Resources...>>;

  public:
    template <typename Function>
    explicit_provider_node(tbb::flow::graph& g,
                           std::size_t concurrency,
                           resource_catalog& resources,
                           Function algorithm,
                           provider_origin origin,
                           experimental::product_specification output,
                           identifier layer,
                           identifier stage) :
      provider_node{std::move(origin), std::move(output), std::move(layer), std::move(stage)},
      provider_{builder::make(
        g,
        concurrency,
        resources,
        std::move(algorithm),
        [this](Function const& ft, index_message const& input, auto&&... tokens) {
          return make_message(input,
                              experimental::product_for(std::invoke(ft, *input.index, tokens...)));
        })}
    {
    }

    tbb::flow::receiver<index_message>* input_port() override { return &provider_; }
    tbb::flow::sender<message>& output_port() override { return builder::output_port(provider_); }

  private:
    builder::node_t provider_;
  };

  using provider_node_ptr = std::unique_ptr<provider_node>;
  using provider_nodes = std::vector<provider_node_ptr>;
}

#endif // PHLEX_CORE_PROVIDER_NODE_HPP
