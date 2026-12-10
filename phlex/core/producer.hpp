#ifndef PHLEX_CORE_PRODUCER_HPP
#define PHLEX_CORE_PRODUCER_HPP

#include "phlex/core/message.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/phlex_core_export.hpp"

#include <oneapi/tbb/flow_graph.h>

#include <optional>

namespace phlex::detail {
  class PHLEX_CORE_EXPORT producer {
  public:
    virtual ~producer() = default;

    virtual phlex::experimental::node_name const& name() const noexcept = 0;
    virtual tbb::flow::sender<message>& output_port() = 0;
    virtual phlex::experimental::product_specifications const& output() const = 0;
    // Unknown output domains must not be inferred from a consumer's requested layer.
    virtual std::optional<phlex::experimental::identifier> output_layer() const
    {
      return std::nullopt;
    }
  };
}

#endif // PHLEX_CORE_PRODUCER_HPP
