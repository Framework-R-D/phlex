#ifndef PHLEX_CORE_PRODUCER_CATALOG_HPP
#define PHLEX_CORE_PRODUCER_CATALOG_HPP

#include "phlex/core/message.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/model/type_id.hpp"
#include "phlex/phlex_core_export.hpp"

#include <oneapi/tbb/flow_graph.h>

#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <vector>

namespace phlex::detail {
  class producer;
  using product_suffix_t = phlex::experimental::suffix_t;

  class PHLEX_CORE_EXPORT producer_catalog {
  public:
    explicit producer_catalog(std::span<producer* const> producers);

    struct named_output_port {
      phlex::experimental::node_name node;
      tbb::flow::sender<message>* output_port;
      phlex::experimental::type_id type;
      std::optional<phlex::experimental::identifier> output_layer = std::nullopt;
    };

    std::vector<named_output_port const*> find_producers(
      product_selector const& query,
      phlex::experimental::node_name const& consumer_name,
      phlex::experimental::identifier const& stage) const;
    auto values() const { return producers_ | std::views::values; }
    auto const& entries() const { return producers_; }

  private:
    std::multimap<product_suffix_t, named_output_port> producers_;
  };
}

#endif // PHLEX_CORE_PRODUCER_CATALOG_HPP
