#ifndef PHLEX_CORE_PRODUCER_CATALOG_HPP
#define PHLEX_CORE_PRODUCER_CATALOG_HPP

#include "phlex/core/message.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/export/core.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/model/type_id.hpp"

#include <oneapi/tbb/flow_graph.h>

#include <map>
#include <ranges>
#include <span>
#include <vector>

namespace phlex::detail {
  class producer;
  using product_suffix_t = phlex::experimental::suffix_t;

  class PHLEX_EXPORT_CORE producer_catalog {
  public:
    explicit producer_catalog(std::span<producer* const> producers);

    struct named_output_port {
      node_name node;
      tbb::flow::sender<message>* output_port;
      phlex::experimental::type_id type;
    };

    std::vector<named_output_port const*> find_producers(product_selector const& query,
                                                         node_name const& consumer_name,
                                                         identifier const& stage) const;
    auto values() const { return producers_ | std::views::values; }

  private:
    std::multimap<product_suffix_t, named_output_port> producers_;
  };
}

#endif // PHLEX_CORE_PRODUCER_CATALOG_HPP
