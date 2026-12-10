#include "phlex/core/filter.hpp"

#include "phlex/core/consumer.hpp"
#include "phlex/core/declared_output.hpp"
#include "phlex/core/detail/filter_impl.hpp"
#include "phlex/core/message.hpp"
#include "phlex/core/product_selector.hpp"

#include <oneapi/tbb/flow_graph.h>

#include <cassert>
#include <cstddef>
#include <iterator>
#include <ranges>

using namespace phlex::detail;
using namespace oneapi::tbb;

namespace phlex::detail {
  filter::filter(flow::graph& g, consumer& consumer, phlex::experimental::identifier const& stage) :
    filter_base{g},
    decisions_{static_cast<unsigned int>(consumer.when().size())},
    data_{consumer.input(), stage},
    indexer_{g},
    filter_{g, flow::unlimited, [this](tag_t const& t) { return execute(t); }},
    nargs_{consumer.input().size()}
  {
    auto const registration = consumer.index_ports();
    if (registration.inputs.empty()) {
      downstream_ports_ = std::views::iota(std::size_t{0}, nargs_) |
                          std::views::transform([&consumer](std::size_t const input_ordinal) {
                            return &consumer.port_at(input_ordinal);
                          }) |
                          std::ranges::to<decltype(downstream_ports_)>();
      initialize_data_ports(g);
    } else {
      assert(registration.inputs.size() == nargs_);
      for (std::size_t i = 0; i != nargs_; ++i) {
        auto const& input = registration.inputs[i];
        downstream_ports_.push_back(input.invocation_port);
        auto& collector = collectors_.emplace_back(std::make_unique<flow::function_node<message>>(
          g, flow::unlimited, [this, i](message const& msg) { return receive(msg, i); }));
        if (input.repeater) {
          // Align each original input to the invocation before gating, without repeating twice.
          remove_edge(*input.repeater, *input.invocation_port);
          make_edge(*input.repeater, *collector);
          data_ports_.push_back(&consumer.port(i, *input.data_port));
        } else {
          data_ports_.push_back(&consumer.port(i, *collector));
        }
      }
    }
    make_edge(indexer_, filter_);
    set_external_ports(input_ports_type{input_port<0>(indexer_), input_port<1>(indexer_)},
                       output_ports_type{filter_});
  }

  filter::filter(flow::graph& g, declared_output& output, phlex::experimental::identifier const&) :
    filter_base{g},
    decisions_{static_cast<unsigned int>(output.when().size())},
    data_{data_map::for_output},
    indexer_{g},
    filter_{g, flow::unlimited, [this](tag_t const& t) { return execute(t); }},
    downstream_ports_{&output.port()},
    nargs_{size(downstream_ports_)}
  {
    initialize_data_ports(g);
    make_edge(indexer_, filter_);
    set_external_ports(input_ports_type{input_port<0>(indexer_), input_port<1>(indexer_)},
                       output_ports_type{filter_});
  }

  void filter::initialize_data_ports(flow::graph& g)
  {
    data_ports_.reserve(nargs_);
    for (std::size_t input_ordinal = 0; input_ordinal != nargs_; ++input_ordinal) {
      auto& collector = collectors_.emplace_back(std::make_unique<flow::function_node<message>>(
        g, flow::unlimited, [this, input_ordinal](message const& msg) {
          return receive(msg, input_ordinal);
        }));
      data_ports_.push_back(collector.get());
    }
  }

  flow::receiver<message>& filter::data_port(std::size_t const input_ordinal)
  {
    return *data_ports_.at(input_ordinal);
  }

  flow::continue_msg filter::execute(tag_t const& t)
  {
    if (t.is_a<message>()) {
      auto const& msg = t.cast_to<message>();
      return receive(msg, msg.input_ordinal);
    }
    assert(t.is_a<predicate_result>()); // Hint to static analyzers
    auto const& result = t.cast_to<predicate_result>();
    decisions_.update(result);
    if (decision_map::accessor a; decisions_.claim(a, result.msg_id)) {
      return forward(result.msg_id, a);
    }
    return {};
  }

  flow::continue_msg filter::receive(message const& msg,
                                     std::optional<std::size_t> const input_ordinal)
  {
    decision_map::accessor a;
    // Serialize data insertion with terminal rejection so late arrivals cannot recreate stores.
    decisions_.claim_for_data(a, msg.id);
    if (a->second != false_value) {
      data_.update(msg.id, msg.store, input_ordinal);
    }
    return forward(msg.id, a);
  }

  flow::continue_msg filter::forward(std::size_t const msg_id, decision_map::accessor& decision)
  {
    if (decision->second == false_value) {
      // A rejected family entry may never receive all its products.
      data_.release_data(msg_id);
      return {};
    }
    if (decision->second != true_value or not data_.is_complete(msg_id)) {
      return {};
    }
    auto const stores = data_.release_data(msg_id);
    for (auto const& [port, store] : std::views::zip(downstream_ports_, stores)) {
      port->try_put({.store = store, .id = msg_id});
    }
    // Keep rejections terminal; only accepted decisions can be erased while access is claimed.
    decisions_.erase(decision);
    return {};
  }
}
