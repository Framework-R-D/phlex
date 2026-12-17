#ifndef PHLEX_CORE_FOLD_HPP
#define PHLEX_CORE_FOLD_HPP

#include "phlex/core/consumer.hpp"
#include "phlex/core/message.hpp"
#include "phlex/core/producer.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/export/core.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/utilities/simple_ptr_map.hpp"

#include <oneapi/tbb/flow_graph.h>

#include <memory>
#include <string>
#include <vector>

namespace phlex::detail {
  class PHLEX_EXPORT_CORE fold : public consumer, public producer {
  public:
    fold(phlex::experimental::node_name name,
         std::vector<std::string> predicates,
         product_selectors input_products,
         tbb::flow::graph& graph,
         std::string partition_layer);
    ~fold() override;

    phlex::experimental::node_name const& name() const noexcept override
    {
      return consumer::name();
    }

    phlex::experimental::identifier const& partition_layer() const { return partition_layer_; }

  private:
    phlex::experimental::identifier partition_layer_;
  };

  using fold_ptr = std::unique_ptr<fold>;
  using fold_map = simple_ptr_map<fold_ptr>;
}

#endif // PHLEX_CORE_FOLD_HPP
