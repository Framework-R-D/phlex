#ifndef PHLEX_CORE_MULTILAYER_JOIN_NODE_HPP
#define PHLEX_CORE_MULTILAYER_JOIN_NODE_HPP

#include "phlex/core/detail/repeater_node.hpp"
#include "phlex/core/join_registration.hpp"
#include "phlex/core/message.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/utilities/sized_tuple.hpp"

#include <oneapi/tbb/flow_graph.h>

#include <cassert>
#include <cstddef>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace phlex::detail {
  template <typename Input>
  using multilayer_join_node_base_t = tbb::flow::composite_node<Input, std::tuple<Input>>;

  // A multilayer_join_node is a TBB composite flow-graph node that collects one message
  // from each of its N input streams and forwards the complete tuple downstream once all
  // N messages for the same data unit have arrived.
  //
  // Each input stream is associated with a named hierarchy layer.  When two or more
  // inputs belong to *different* layers a repeater_node is inserted in front of each
  // stream so that a product originating at a parent layer is repeated for every
  // child-layer data unit, allowing the underlying join_node to see a matching message on
  // every port.  When all inputs share the same layer, repeaters are unnecessary and the
  // join_node is used directly.
  //
  // Schematic with N inputs spanning multiple distinct layers:
  //
  //      data[0] ───┐
  //     flush[0] ───┤ repeater[0] ──┐
  //     index[0] ───┘               │
  //                ⋮                ├──► join_node ──► message tuple
  //    data[N-1] ───┐               │
  //   flush[N-1] ───┤ repeater[N-1] ┘
  //   index[N-1] ───┘
  //
  // When all inputs share the same layer the repeaters are omitted:
  //
  //     data[0] ──┐
  //               ├──► join_node ──► message tuple
  //   data[N-1] ──┘

  template <std::size_t NInputs>
    requires(NInputs > 1)
  class multilayer_join_node : public multilayer_join_node_base_t<message_tuple<NInputs>> {
    using base_t = multilayer_join_node_base_t<message_tuple<NInputs>>;
    using input_t = base_t::input_ports_type;
    using output_t = base_t::output_ports_type;

    using args_t = message_tuple<NInputs>;

    template <std::size_t... Is>
    static auto make_join(tbb::flow::graph& g, std::index_sequence<Is...>)
    {
      // tag_matching causes TBB to group messages by the value returned by
      // message_matcher, which extracts the message ID.  Messages with the same ID across
      // all ports are forwarded together as one tuple, ensuring that each output contains
      // exactly the messages that belong to the same data unit.
      return tbb::flow::join_node<args_t, tbb::flow::tag_matching>{
        g, type_t<message_matcher, Is>{}...};
    }

  public:
    multilayer_join_node(tbb::flow::graph& g,
                         std::string node_name,
                         std::vector<phlex::experimental::identifier> layer_names) :
      base_t{g},
      join_{make_join(g, std::make_index_sequence<NInputs>{})},
      name_{std::move(node_name)},
      layers_{std::move(layer_names)}
    {
      assert(NInputs == layers_.size());
      // Collapse to the set of distinct layer names.  More than one distinct layer means
      // at least one input crosses a layer boundary and therefore every input stream
      // needs a repeater_node.
      std::set const collapsed_layers(layers_.begin(), layers_.end());

      // Add repeaters only if the inputs span more than one distinct layer.
      if (collapsed_layers.size() > 1) {
        repeaters_.reserve(NInputs);
        for (auto const& layer : layers_) {
          repeaters_.push_back(std::make_unique<internal::repeater_node>(g, name_, layer));
        }
      }

      auto set_ports = [this]<std::size_t... Is>(std::index_sequence<Is...>) {
        if (repeaters_.empty()) {
          // No repeating behavior necessary if all specified layer names are the same
          // Just use TBB's join_node.
          this->set_external_ports(input_t{input_port<Is>(join_)...}, output_t{join_});
        } else {
          this->set_external_ports(input_t{repeaters_[Is]->data_port()...}, output_t{join_});
          // Connect repeaters to join
          (make_edge(*repeaters_[Is], input_port<Is>(join_)), ...);
        }
      };

      set_ports(std::make_index_sequence<NInputs>{});
    }

    // Register the product-driven invocation domain and each repeater's receivers.
    // No participants are needed when all inputs share the same layer.
    join_registration index_ports()
    {
      join_registration result{.input_layers = layers_, .participants = {}};
      auto register_inputs = [this, &result]<std::size_t... Is>(std::index_sequence<Is...>) {
        if (repeaters_.empty()) {
          (result.inputs.push_back(
             {.data_port = &input_port<Is>(join_), .invocation_port = &input_port<Is>(join_)}),
           ...);
        } else {
          (result.inputs.push_back({.data_port = &repeaters_[Is]->data_port(),
                                    .invocation_port = &input_port<Is>(join_),
                                    .repeater = &tbb::flow::output_port<0>(*repeaters_[Is])}),
           ...);
        }
      };
      register_inputs(std::make_index_sequence<NInputs>{});
      result.participants.reserve(repeaters_.size());
      for (std::size_t i = 0; i != repeaters_.size(); ++i) {
        result.participants.push_back({.layer = layers_[i],
                                       .index_port = &repeaters_[i]->index_port(),
                                       .completion_port = &repeaters_[i]->flush_port(),
                                       .input_ordinal = i});
      }
      return result;
    }

  private:
    std::vector<std::unique_ptr<internal::repeater_node>> repeaters_;
    tbb::flow::join_node<args_t, tbb::flow::tag_matching> join_;
    // Immutable after construction; tbb::flow::join_node is already non-movable.
    // NOLINTBEGIN(cppcoreguidelines-avoid-const-or-ref-data-members)
    std::string const name_;
    std::vector<phlex::experimental::identifier> const layers_;
    // NOLINTEND(cppcoreguidelines-avoid-const-or-ref-data-members)
  };

  namespace internal {
    // Stateless placeholder used instead of multilayer_join_node when a node has only a
    // single input (no joining is required).
    struct no_join {
      static join_registration index_ports() { return {}; }
    };

    // Maps the number of inputs to the appropriate join type: a real multilayer_join_node
    // for N > 1, or the no_join sentinel for N == 1.
    template <std::size_t N>
    struct pre_node {
      using type = multilayer_join_node<N>;
    };

    template <>
    struct pre_node<1ull> {
      using type = no_join;
    };
  }

  // Resolves to multilayer_join_node<N> for N > 1 and to no_join for N == 1.
  template <std::size_t N>
  using join_or_none_t = internal::pre_node<N>::type;

  // Constructs a multilayer_join_node when N > 1, or a no_join when N == 1.
  template <std::size_t N>
  join_or_none_t<N> make_join_or_none(tbb::flow::graph& g,
                                      std::string const& node_name,
                                      std::vector<phlex::experimental::identifier> const& layers)
  {
    if constexpr (N > 1ull) {
      return multilayer_join_node<N>{g, node_name, layers};
    } else {
      return internal::no_join{};
    }
  }

  // Translates a runtime port index into a reference to the corresponding compile-time
  // input port by recursively incrementing the compile-time parameter I until it matches
  // the runtime index.
  template <std::size_t I, std::size_t N>
  tbb::flow::receiver<message>& receiver_for(multilayer_join_node<N>& join, std::size_t const index)
  {
    if constexpr (I < N) {
      if (I != index) {
        return receiver_for<I + 1ull, N>(join, index);
      }
      return input_port<I>(join);
    }
    throw std::runtime_error("Should never get here");
  }

  namespace internal {
    // Looks up the port index for the given input product query, then returns a reference to
    // the corresponding input port of the join node.  Only valid for N > 1.
    template <std::size_t N>
    tbb::flow::receiver<message>& receiver_for(join_or_none_t<N>& join,
                                               product_selectors const& input_products,
                                               product_selector const& input_product)
    {
      static_assert(N > 1ull, "receiver_for should not be called for N=1");
      auto const index = port_index_for(input_products, input_product);
      return receiver_for<0ull, N>(join, index);
    }
  }

  template <std::size_t N, typename Node>
  tbb::flow::receiver<message>& receiver_for(join_or_none_t<N>& join,
                                             std::size_t const input_ordinal,
                                             Node& node)
  {
    if constexpr (N == 1ull) {
      if (input_ordinal != 0u) {
        throw std::out_of_range("Input port index out of range");
      }
      return node;
    } else {
      return receiver_for<0ull, N>(join, input_ordinal);
    }
  }

  // Returns the receiver for the input port that corresponds to the given input product query.
  // For N == 1 there is only one port so the node itself is returned; for N > 1 the port is
  // looked up by query within the join.
  template <std::size_t N, typename Node>
  tbb::flow::receiver<message>& receiver_for(join_or_none_t<N>& join,
                                             product_selectors const& input_products,
                                             product_selector const& input_product,
                                             Node& node)
  {
    if constexpr (N == 1ull) {
      return node;
    } else {
      return internal::receiver_for<N>(join, input_products, input_product);
    }
  }
}

#endif // PHLEX_CORE_MULTILAYER_JOIN_NODE_HPP
