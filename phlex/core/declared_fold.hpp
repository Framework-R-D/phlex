#ifndef PHLEX_CORE_DECLARED_FOLD_HPP
#define PHLEX_CORE_DECLARED_FOLD_HPP

#include "phlex/core/consumer.hpp"
#include "phlex/core/message.hpp"
#include "phlex/core/producer.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/layer_path.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/phlex_core_export.hpp"
#include "phlex/utilities/simple_ptr_map.hpp"

#include <oneapi/tbb/flow_graph.h>

#include <memory>
#include <string>
#include <vector>

namespace phlex::detail {
  class PHLEX_CORE_EXPORT declared_fold : public consumer, public producer {
  public:
    declared_fold(phlex::experimental::node_name name,
                  std::vector<std::string> predicates,
                  product_selectors input_products,
                  tbb::flow::graph& graph,
                  phlex::experimental::layer_path partition_layer);
    ~declared_fold() override;

    phlex::experimental::node_name const& name() const noexcept override
    {
      return consumer::name();
    }

    phlex::experimental::layer_path const& partition_layer() const { return partition_layer_; }

  private:
    phlex::experimental::layer_path partition_layer_;
  };

  using declared_fold_ptr = std::unique_ptr<declared_fold>;
  using declared_folds = simple_ptr_map<declared_fold_ptr>;
}

#endif // PHLEX_CORE_DECLARED_FOLD_HPP
