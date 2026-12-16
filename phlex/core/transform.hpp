#ifndef PHLEX_CORE_TRANSFORM_HPP
#define PHLEX_CORE_TRANSFORM_HPP

#include "phlex/core/consumer.hpp"
#include "phlex/core/producer.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/export/core.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/utilities/simple_ptr_map.hpp"

#include <oneapi/tbb/flow_graph.h>

#include <memory>
#include <string>
#include <vector>

namespace phlex::detail {
  class PHLEX_EXPORT_CORE transform : public consumer, public producer {
  public:
    transform(phlex::experimental::node_name name,
              std::vector<std::string> predicates,
              product_selectors input_products,
              tbb::flow::graph& graph);
    ~transform() override;

    phlex::experimental::node_name const& name() const noexcept override
    {
      return consumer::name();
    }
  };

  using transform_ptr = std::unique_ptr<transform>;
  using transform_map = simple_ptr_map<transform_ptr>;
}

#endif // PHLEX_CORE_TRANSFORM_HPP
