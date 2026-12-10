#ifndef PHLEX_CORE_FILTER_HPP
#define PHLEX_CORE_FILTER_HPP

#include "phlex/core/detail/filter_impl.hpp"
#include "phlex/core/fwd.hpp"
#include "phlex/core/message.hpp"
#include "phlex/phlex_core_export.hpp"

#include <oneapi/tbb/flow_graph.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace phlex::detail {
  using filter_base =
    oneapi::tbb::flow::composite_node<std::tuple<message, predicate_result>,
                                      std::tuple<oneapi::tbb::flow::continue_msg>>;

  class PHLEX_CORE_EXPORT filter : public filter_base {
    using indexer_t = oneapi::tbb::flow::indexer_node<message, predicate_result>;
    using tag_t = indexer_t::output_type;

  public:
    using filter_base::input_ports_type;
    using filter_base::output_ports_type;

    explicit filter(oneapi::tbb::flow::graph& g,
                    consumer& consumer,
                    phlex::experimental::identifier const& stage = "CURRENT"_id);
    explicit filter(oneapi::tbb::flow::graph& g,
                    declared_output& output,
                    phlex::experimental::identifier const& stage = "CURRENT"_id);

    auto& data_port() { return input_port<0>(*this); }
    oneapi::tbb::flow::receiver<message>& data_port(std::size_t input_ordinal);
    auto& predicate_port() { return input_port<1>(*this); }

  private:
    void initialize_data_ports(oneapi::tbb::flow::graph& g);
    oneapi::tbb::flow::continue_msg execute(tag_t const& tag);
    oneapi::tbb::flow::continue_msg receive(message const& msg,
                                            std::optional<std::size_t> input_ordinal = {});
    oneapi::tbb::flow::continue_msg forward(std::size_t msg_id, decision_map::accessor& decision);

    decision_map decisions_;
    data_map data_;
    indexer_t indexer_;
    oneapi::tbb::flow::function_node<tag_t> filter_;
    std::vector<oneapi::tbb::flow::receiver<message>*> downstream_ports_;
    std::vector<std::unique_ptr<oneapi::tbb::flow::function_node<message>>> collectors_;
    std::vector<oneapi::tbb::flow::receiver<message>*> data_ports_;
    std::size_t nargs_;
  };
}

#endif // PHLEX_CORE_FILTER_HPP
