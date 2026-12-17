#ifndef PHLEX_CORE_PREDICATE_HPP
#define PHLEX_CORE_PREDICATE_HPP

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
  struct predicate_result;

  class PHLEX_EXPORT_CORE predicate : public consumer {
  public:
    predicate(phlex::experimental::node_name name,
              std::vector<std::string> predicates,
              product_selectors input_products,
              tbb::flow::graph& graph);
    ~predicate() override;

    virtual tbb::flow::sender<predicate_result>& sender() = 0;
  };

  using predicate_ptr = std::unique_ptr<predicate>;
  using predicate_map = simple_ptr_map<predicate_ptr>;
}

#endif // PHLEX_CORE_PREDICATE_HPP
