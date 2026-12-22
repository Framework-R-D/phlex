#include "phlex/core/provider_node.hpp"

#include "phlex/core/message.hpp"
#include "phlex/core/provider_bundle.hpp"
#include "phlex/identifier.hpp"
#include "phlex/model/product_store.hpp"
#include "phlex/model/products.hpp"

#include <fmt/format.h>
#include <gsl/pointers>
#include <oneapi/tbb/flow_graph.h>
#include <spdlog/spdlog.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace phlex::detail {
  provider_node::provider_node(tbb::flow::graph& g,
                               provider_bundle bundle,
                               std::optional<identifier> plugin_label,
                               std::string source_name) :
    origin_{.plugin_label = std::move(plugin_label),
            .source_name = std::move(source_name),
            .location = bundle.location},
    output_{std::move(bundle.spec)},
    layer_{std::move(bundle.layer)},
    stage_{std::move(bundle.stage)},
    provider_{
      g,
      bundle.max_concurrency.value,
      [this, ft = std::move(bundle.provider_function)](index_message const& index_msg) -> message {
        auto const [index, msg_id, _] = index_msg;

        auto new_product = std::invoke(ft, *index);
        ++calls_;

        // The constructor argument 1uz specifies how many slots to reserve in the
        // underlying product container.  For providers, only one data product is
        // produced per input index.
        products new_products{1uz};
        new_products.add(output_, std::move(new_product));
        auto store =
          std::make_shared<phlex::experimental::product_store>(index,
                                                               gsl::not_null{&output_.creator()},
                                                               gsl::not_null{&stage_},
                                                               std::move(new_products));

        return {.store = std::move(store), .id = msg_id};
      }}
  {
    spdlog::debug(
      "Created provider for {} in layer {}, stage {}", output_.to_string(), layer_, stage_);
  }

  std::string provider_node::origin() const { return origin_.to_string(); }

  std::string provider_origin::to_string() const
  {
    std::string description = source_name.empty() ? "Provider" : "Source";
    if (plugin_label) {
      description += fmt::format(" plugin '{}'", *plugin_label);
      if (!source_name.empty() && source_name != std::string_view{*plugin_label}) {
        description += fmt::format(" (source '{}')", source_name);
      }
    } else if (!source_name.empty()) {
      description += fmt::format(" '{}'", source_name);
    }
    return fmt::format("{}, source location {}:{}:{}",
                       description,
                       location.file_name(),
                       location.line(),
                       location.column());
  }

  phlex::experimental::product_specification const& provider_node::output_product() const noexcept
  {
    return output_;
  }

  identifier const& provider_node::layer() const noexcept { return layer_; }

  identifier const& provider_node::stage() const noexcept { return stage_; }
}
