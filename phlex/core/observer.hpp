#ifndef PHLEX_CORE_OBSERVER_HPP
#define PHLEX_CORE_OBSERVER_HPP

#include "phlex/core/consumer.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/export/core.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/utilities/simple_ptr_map.hpp"

#include <oneapi/tbb/flow_graph.h>

#include <memory>
#include <string>
#include <vector>

namespace phlex::detail {
  class PHLEX_EXPORT_CORE observer : public consumer {
  public:
    observer(phlex::experimental::node_name name,
             std::vector<std::string> predicates,
             product_selectors input_products,
             tbb::flow::graph& graph);
    ~observer() override;
  };

  using observer_ptr = std::unique_ptr<observer>;
  using observer_map = simple_ptr_map<observer_ptr>;
}

#endif // PHLEX_CORE_OBSERVER_HPP
