#include "phlex/core/provider_node.hpp"

#include "phlex/core/message.hpp"
#include "phlex/model/product_store.hpp"
#include "phlex/model/products.hpp"

#include <gsl/pointers>
#include <oneapi/tbb/flow_graph.h>
#include <spdlog/spdlog.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <utility>

namespace phlex::detail {
  provider_node::provider_node(tbb::flow::graph& g, provider_bundle bundle) :
    provider_node{bundle.name.value_or(bundle.spec.creator()), // copied before the spec is moved
                  bundle.max_concurrency.value,
                  g,
                  std::move(bundle.provider_function),
                  std::move(bundle.spec), // safe: brace-init arguments are evaluated left-to-right
                  phlex::experimental::identifier{bundle.layer},
                  phlex::experimental::identifier{bundle.stage}}
  {
  }

  provider_node::provider_node(phlex::experimental::node_name algo_name,
                               std::size_t concurrency,
                               tbb::flow::graph& g,
                               phlex::experimental::provider_function provider_func,
                               phlex::experimental::product_specification output_spec,
                               phlex::experimental::identifier output_layer,
                               phlex::experimental::identifier stage) :
    name_{std::move(algo_name)},
    output_{std::move(output_spec)},
    layer_{std::move(output_layer)},
    stage_{std::move(stage)},
    provider_{g,
              concurrency,
              [this, ft = std::move(provider_func)](index_message const& index_msg) -> message {
                auto const& index = index_msg.index;

                auto new_product = std::invoke(ft, *index);
                ++calls_;

                // The constructor argument 1uz specifies how many slots to reserve in the
                // underlying product container.  For providers, only one data product is
                // produced per input index.
                products new_products{1uz};
                new_products.add(output_, std::move(new_product));
                auto store =
                  std::make_shared<phlex::experimental::product_store>(index,
                                                                       gsl::not_null{&name_},
                                                                       gsl::not_null{&stage_},
                                                                       std::move(new_products),
                                                                       index_msg.origin);

                return {.store = std::move(store), .id = index_msg.msg_id};
              }}
  {
    spdlog::debug("Created provider node {} making output {} ϵ {}",
                  name().to_string(),
                  output_.to_string(),
                  layer_);
  }

  phlex::experimental::node_name const& provider_node::name() const noexcept { return name_; }

  phlex::experimental::product_specification const& provider_node::output_product() const noexcept
  {
    return output_;
  }

  phlex::experimental::identifier const& provider_node::layer() const noexcept { return layer_; }

  phlex::experimental::identifier const& provider_node::stage() const noexcept { return stage_; }

}
