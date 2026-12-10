#ifndef PHLEX_CORE_CONSUMER_HPP
#define PHLEX_CORE_CONSUMER_HPP

#include "phlex/core/fwd.hpp"
#include "phlex/core/input_arguments.hpp"
#include "phlex/core/join_registration.hpp"
#include "phlex/core/message.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/phlex_core_export.hpp"

#include <oneapi/tbb/flow_graph.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace phlex::detail {
  enum class require_layers : char { multi_input_only, always };
  class PHLEX_CORE_EXPORT consumer {
    using layer_check_node_t = tbb::flow::multifunction_node<message, message_tuple<1UZ>>;

  public:
    consumer(phlex::experimental::node_name name,
             std::vector<std::string> predicates,
             product_selectors input_products,
             tbb::flow::graph& graph,
             require_layers layers_required);
    virtual ~consumer();

    phlex::experimental::node_name const& name() const noexcept;
    std::vector<std::string> const& when() const noexcept;

    product_selectors const& input() const noexcept;
    std::vector<phlex::experimental::identifier> const& layers() const noexcept;
    tbb::flow::receiver<message>& port(product_selector const& input_product);
    tbb::flow::receiver<message>& port(std::size_t input_ordinal,
                                       tbb::flow::receiver<message>& next);
    tbb::flow::receiver<message>& port_at(std::size_t input_ordinal);

    join_registration index_ports();
    virtual std::size_t num_calls() const = 0;

  protected:
    template <typename InputParameterTuple>
    auto input_arguments()
    {
      return form_input_arguments<InputParameterTuple>(input_products_);
    }

  private:
    virtual tbb::flow::receiver<message>& port_for(product_selector const& input_product) = 0;
    virtual tbb::flow::receiver<message>& port_for_ordinal(std::size_t input_ordinal);
    tbb::flow::receiver<message>& checked_port(std::size_t input_ordinal,
                                               tbb::flow::receiver<message>& next);
    virtual join_registration index_ports_for() = 0;
    phlex::experimental::node_name name_;
    std::vector<std::string> predicates_;
    std::reference_wrapper<tbb::flow::graph> graph_;
    product_selectors input_products_;
    std::vector<phlex::experimental::identifier> layers_;
    // Configured during router finalization, before execution; unset leaves name-only filtering.
    std::vector<std::optional<std::unordered_set<std::size_t>>> accepted_cells_;
    std::vector<std::unique_ptr<layer_check_node_t>> layer_checkers_;
  };
}

#endif // PHLEX_CORE_CONSUMER_HPP
