#ifndef PHLEX_CORE_REFERENCE_RESOLUTION_HPP
#define PHLEX_CORE_REFERENCE_RESOLUTION_HPP

// Registration-time declaration of reference inputs, and the framework-side machinery that
// resolves them before an algorithm is dispatched.
//
// An algorithm declares a parameter `resolved_association<L, R, D> const&` and, in its
// input_family(...) clause, supplies a resolve_selector in the corresponding position:
//
//   .input_family(product_selector{.creator = "find_hits", .suffix = "hits", .layer = "apa"},
//                 resolve<association<Wire, Hit>>(
//                   product_selector{.creator = "find_hits", .suffix = "wire_hits", .layer = "apa"},
//                   product_selector{.creator = "wires", .layer = "spill"},
//                   product_selector{.creator = "find_hits", .suffix = "hits", .layer = "apa"}))
//
// The first selector names the association product; the second and third name the *target
// scope* of the left and right sides: the product each token on that side must point into.
// Each selector becomes one input port of the node, so the existing edge-making and
// multi-layer join machinery schedules the algorithm only when the association and both
// targets are available, and repeats parent-layer targets for child-layer cells.  A token
// outside the declared scope is a pre-dispatch error.

#include "phlex/core/message.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/core/resolved_association.hpp"
#include "phlex/model/association.hpp"
#include "phlex/model/handle.hpp"
#include "phlex/model/product_store.hpp"
#include "phlex/model/reference_token.hpp"
#include "phlex/model/type_id.hpp"
#include "phlex/utilities/bulleted_list.hpp"

#include <fmt/format.h>

#include <array>
#include <concepts>
#include <cstddef>
#include <memory>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace phlex {

  template <typename Assoc>
    requires experimental::is_association<Assoc>::value
  struct resolve_selector {
    using association_type = Assoc;
    using view_type = experimental::resolved_association<typename Assoc::left_type,
                                                         typename Assoc::right_type,
                                                         typename Assoc::data_type>;
    static constexpr std::size_t number_ports = 3;

    product_selector association;
    product_selector left_target;
    product_selector right_target;
  };

  template <typename Assoc, experimental::association_side Side>
    requires experimental::is_association<Assoc>::value
  struct resolve_side_selector {
    using association_type = Assoc;
    using view_type = experimental::resolved_association_side<typename Assoc::left_type,
                                                              typename Assoc::right_type,
                                                              Side,
                                                              typename Assoc::data_type>;
    static constexpr std::size_t number_ports = 2;
    static constexpr auto side = Side;

    product_selector association;
    product_selector target;
  };

  namespace detail::internal {
    template <typename T>
    struct is_resolve_selector_impl : std::false_type {};
    template <typename Assoc>
    struct is_resolve_selector_impl<resolve_selector<Assoc>> : std::true_type {};
    template <typename Assoc, experimental::association_side Side>
    struct is_resolve_selector_impl<resolve_side_selector<Assoc, Side>> : std::true_type {};

    template <typename T>
    struct is_resolved_association_param :
      experimental::is_resolved_association<std::remove_cvref_t<T>> {};
  }

  template <typename T>
  concept is_resolve_selector =
    detail::internal::is_resolve_selector_impl<std::remove_cvref_t<T>>::value;

  template <typename T>
  concept is_input_spec = is_product_selector<T> || is_resolve_selector<T>;

  // Builds the registration-time declaration for a resolved association input.
  template <typename Assoc>
    requires experimental::is_association<Assoc>::value
  resolve_selector<Assoc> resolve(product_selector association,
                                  product_selector left_target,
                                  product_selector right_target)
  {
    association.type = experimental::make_type_id<Assoc>();
    return {std::move(association), std::move(left_target), std::move(right_target)};
  }

  template <typename Assoc, experimental::association_side Side>
    requires experimental::is_association<Assoc>::value
  resolve_side_selector<Assoc, Side> resolve(product_selector association, product_selector target)
  {
    association.type = experimental::make_type_id<Assoc>();
    return {std::move(association), std::move(target)};
  }

  namespace detail {
    // Number of input ports occupied by one algorithm parameter.
    template <typename Param>
    constexpr std::size_t ports_for = [] {
      if constexpr (internal::is_resolved_association_param<Param>::value) {
        return std::remove_cvref_t<Param>::number_ports;
      } else {
        return std::size_t{1};
      }
    }();

    template <typename Params>
    struct port_layout;

    template <typename... Params>
    struct port_layout<std::tuple<Params...>> {
      static constexpr std::size_t number_parameters = sizeof...(Params);
      static constexpr std::array<std::size_t, sizeof...(Params)> counts{ports_for<Params>...};
      static constexpr std::array<std::size_t, sizeof...(Params) + 1> offsets = [] {
        std::array<std::size_t, sizeof...(Params) + 1> result{};
        for (std::size_t i = 0; i < sizeof...(Params); ++i) {
          result[i + 1] = result[i] + counts[i];
        }
        return result;
      }();
      static constexpr std::size_t number_ports = offsets[sizeof...(Params)];
    };

    template <typename Params>
    constexpr std::size_t number_ports_for = port_layout<Params>::number_ports;

    // Appends the per-port selectors of one input specification.
    template <typename Spec>
    void append_ports(product_selectors& ports, Spec&& spec)
    {
      if constexpr (is_resolve_selector<Spec>) {
        auto association = std::forward<Spec>(spec).association;
        using spec_t = std::remove_cvref_t<Spec>;
        using assoc_t = typename spec_t::association_type;
        association.type = experimental::make_type_id<assoc_t>();
        association.reference_input = true;
        auto const ordinal = ports.size();
        ports.push_back(std::move(association));
        auto append_target = [&ports, ordinal](product_selector target, std::string_view side) {
          target.reference_input = true;
          target.reference_target = reference_target_port{ordinal, side};
          ports.push_back(std::move(target));
        };
        if constexpr (spec_t::number_ports == 2) {
          append_target(std::forward<Spec>(spec).target,
                        spec_t::side == experimental::association_side::left ? "left" : "right");
        } else {
          append_target(std::forward<Spec>(spec).left_target, "left");
          append_target(std::forward<Spec>(spec).right_target, "right");
        }
      } else {
        ports.push_back(std::forward<Spec>(spec));
      }
    }

    // Sets the type of each *product* port from the corresponding algorithm parameter type.
    // Target ports retain their declarations because an endpoint type does not determine
    // the container representation; the association's concept is always framework-owned.
    template <typename Params, typename Container>
    void populate_port_types(Container& ports)
    {
      [&ports]<std::size_t... Is>(std::index_sequence<Is...>) {
        using layout = port_layout<Params>;
        (
          [&ports]<std::size_t I>() {
            using param_t = std::tuple_element_t<I, Params>;
            if constexpr (internal::is_resolved_association_param<param_t>::value) {
              using assoc_t = typename std::remove_cvref_t<param_t>::association_type;
              ports.at(layout::offsets[I]).type = experimental::make_type_id<assoc_t>();
            } else {
              ports.at(layout::offsets[I]).type = experimental::make_type_id<param_t>();
            }
          }.template operator()<Is>(),
          ...);
      }(std::make_index_sequence<std::tuple_size_v<Params>>{});
    }

    template <std::size_t K, typename Messages>
    message const& message_at(Messages const& messages)
    {
      if constexpr (std::same_as<std::remove_cvref_t<Messages>, message>) {
        static_assert(K == 0, "A single message can only be accessed at offset 0.");
        return messages;
      } else {
        return std::get<K>(messages);
      }
    }

    // Locates the unique product in the message's store that satisfies 'query'.
    inline experimental::product_specification const* unique_match(product_selector const& query,
                                                                   message const& msg)
    {
      namespace views = std::ranges::views;
      auto const& store = msg.store;
      auto all_products = std::ranges::subrange(store->begin(), store->end()) | views::keys;
      auto matches = all_products |
                     views::filter([&query](auto const& spec) { return query.match(spec); }) |
                     views::transform([](auto const& spec) { return gsl::make_not_null(&spec); }) |
                     std::ranges::to<std::vector>();
      if (matches.empty()) {
        throw std::runtime_error(fmt::format(
          "No products found matching the query {}\n Store (id {} from {}) contains:\n{}",
          query,
          store->index()->to_string(),
          store->source().to_string(),
          bulleted_list(all_products, /*indent=*/4)));
      }
      if (matches.size() > 1) {
        throw std::runtime_error(fmt::format(
          "Multiple products found matching the query {}:\n{}",
          query,
          bulleted_list(matches | views::transform([](auto spec) -> auto const& { return *spec; }),
                        /*indent=*/4)));
      }
      return matches.front();
    }

    inline experimental::product_specification const* unique_reference_match(
      product_selector const& query, message const& msg)
    {
      auto const* selected = unique_match(query, msg);
      for (auto const& entry : *msg.store) {
        auto const& spec = entry.first;
        if (std::addressof(spec) != selected and spec.creator() == selected->creator() and
            spec.suffix() == selected->suffix()) {
          throw std::runtime_error(
            fmt::format("Multiple products share the reference locator {} in cell {} (stage {}).",
                        selected->to_string(),
                        msg.store->index()->to_string(),
                        msg.store->stage()));
        }
      }
      return selected;
    }

    // One resolution target: the store (cell) and the product specification matched in it.
    struct resolution_target {
      message const* msg;
      experimental::product_specification const* spec;

      bool identifies(experimental::element_token const& token) const
      {
        auto const& store = *msg->store;
        return spec->creator() == token.product.creator and
               spec->suffix() == token.product.suffix and store.stage() == token.product.stage and
               token.cell.matches(*store.index());
      }
    };

    // Resolves one token of referenced type T against its declared target.  For an element
    // reference the target must be a std::vector<T>; for a whole-product reference it must
    // be a T.
    template <typename T>
    T const* resolve_token(experimental::element_token const& token,
                           resolution_target const& target,
                           std::string_view side,
                           product_selector const& association_query,
                           std::optional<experimental::reference_guard> const& guard = {})
    {
      if (not target.identifies(token)) {
        throw std::runtime_error(fmt::format(
          "While resolving association {}: {} reference {} does not point into the declared "
          "{} target {} (cell {}, stage {}).",
          association_query,
          side,
          token.to_string(),
          side,
          target.spec->to_string(),
          target.msg->store->index()->to_string(),
          target.msg->store->stage()));
      }
      auto const& store = *target.msg->store;
      if (guard and store.origin_of(*target.spec) != guard->origin) {
        throw std::runtime_error(fmt::format("While resolving association {}: {} target {} has an "
                                             "origin mismatch (expected '{}', got '{}').",
                                             association_query,
                                             side,
                                             token.to_string(),
                                             guard->origin,
                                             store.origin_of(*target.spec)));
      }
      if (token.element) {
        if constexpr (std::same_as<T, bool>) {
          throw std::runtime_error("Element references to std::vector<bool> are unsupported.");
        } else {
          auto const& collection = store.get_product<std::vector<T>>(target.spec);
          if (guard and collection.size() != guard->size) {
            throw std::runtime_error(
              fmt::format("While resolving association {}: {} target {} has a collection size "
                          "mismatch (expected {}, got {}).",
                          association_query,
                          side,
                          token.to_string(),
                          guard->size,
                          collection.size()));
          }
          if (*token.element >= collection.size()) {
            throw std::runtime_error(fmt::format(
              "While resolving association {}: {} reference {} is out of range (size {}).",
              association_query,
              side,
              token.to_string(),
              collection.size()));
          }
          return std::addressof(collection[*token.element]);
        }
      }
      return std::addressof(store.get_product<T>(target.spec));
    }

    inline void validate_resolution_scope(std::span<resolution_target const> targets,
                                          product_selector const& association_query)
    {
      for (std::size_t i = 0; i < targets.size(); ++i) {
        for (std::size_t j = i + 1; j < targets.size(); ++j) {
          auto const& a = targets[i];
          auto const& b = targets[j];
          if (a.msg->store != b.msg->store and
              experimental::cell_coordinate{*a.msg->store->index()} ==
                experimental::cell_coordinate{*b.msg->store->index()} and
              a.msg->store->stage() == b.msg->store->stage() and
              a.spec->creator() == b.spec->creator() and a.spec->suffix() == b.spec->suffix()) {
            throw std::runtime_error(
              fmt::format("Multiple stores share the reference locator {} in cell {} (stage {}).",
                          a.spec->to_string(),
                          a.msg->store->index()->to_string(),
                          a.msg->store->stage()));
          }
        }
      }

      auto const& association_cell = *targets.front().msg->store->index();
      for (auto const& target : targets.subspan(1)) {
        auto const& target_cell = *target.msg->store->index();
        if (not experimental::cell_coordinate{target_cell}.is_ancestor_or_self_of(
              association_cell)) {
          throw std::runtime_error(fmt::format(
            "Association {} requires same-cell or ancestor-cell targets; received cell {}.",
            association_query,
            target_cell.to_string()));
        }
      }
    }

    template <typename Row>
    void require_bound(Row const& row, product_selector const& association_query)
    {
      if (row.left.is_local() or row.right.is_local()) {
        throw std::runtime_error(
          fmt::format("Association {} contains unbound local references; it was not "
                      "finalized by the framework before being consumed.",
                      association_query));
      }
    }

    template <typename Assoc, std::size_t Offset>
    struct association_retriever {
      using left_t = Assoc::left_type;
      using right_t = Assoc::right_type;
      using selector_type = resolve_selector<Assoc>;
      using view_t = selector_type::view_type;

      selector_type selector;

      template <typename Messages>
      view_t retrieve(Messages const& messages) const
      {
        auto const& assoc_msg = message_at<Offset>(messages);
        auto const* assoc_spec = unique_reference_match(selector.association, assoc_msg);
        auto const& assoc = assoc_msg.store->template get_product<Assoc>(assoc_spec);

        auto const& left_msg = message_at<Offset + 1>(messages);
        auto const& right_msg = message_at<Offset + 2>(messages);
        resolution_target const left{&left_msg,
                                     unique_reference_match(selector.left_target, left_msg)};
        resolution_target const right{&right_msg,
                                      unique_reference_match(selector.right_target, right_msg)};
        std::array<resolution_target, 3> const targets{{{&assoc_msg, assoc_spec}, left, right}};
        validate_resolution_scope(targets, selector.association);

        view_t view{gsl::make_not_null(&assoc)};
        for (auto const& row : assoc.rows()) {
          require_bound(row, selector.association);
          auto const& lt = row.left.token();
          auto const& rt = row.right.token();
          view.add({.left_token = lt,
                    .right_token = rt,
                    .left = gsl::make_not_null(resolve_token<left_t>(
                      lt, left, "left", selector.association, row.left.guard())),
                    .right = gsl::make_not_null(resolve_token<right_t>(
                      rt, right, "right", selector.association, row.right.guard())),
                    .data = gsl::make_not_null(std::addressof(row.data))});
        }
        return view;
      }
    };

    template <typename Assoc, std::size_t Offset, experimental::association_side Side>
    struct association_side_retriever {
      using selector_type = resolve_side_selector<Assoc, Side>;
      using view_t = selector_type::view_type;

      selector_type selector;

      template <typename Messages>
      view_t retrieve(Messages const& messages) const
      {
        auto const& assoc_msg = message_at<Offset>(messages);
        auto const* assoc_spec = unique_reference_match(selector.association, assoc_msg);
        auto const& assoc = assoc_msg.store->template get_product<Assoc>(assoc_spec);
        auto const& target_msg = message_at<Offset + 1>(messages);
        resolution_target const target{&target_msg,
                                       unique_reference_match(selector.target, target_msg)};
        std::array<resolution_target, 2> const targets{{{&assoc_msg, assoc_spec}, target}};
        validate_resolution_scope(targets, selector.association);

        constexpr bool is_left = Side == experimental::association_side::left;
        view_t view{gsl::make_not_null(&assoc)};
        for (auto const& row : assoc.rows()) {
          require_bound(row, selector.association);
          auto const& left = row.left.token();
          auto const& right = row.right.token();
          auto const* element = resolve_token<typename view_t::target_type>(
            is_left ? left : right,
            target,
            is_left ? "left" : "right",
            selector.association,
            is_left ? row.left.guard() : row.right.guard());
          view.add({.left_token = left,
                    .right_token = right,
                    .target = gsl::make_not_null(element),
                    .data = gsl::make_not_null(std::addressof(row.data))});
        }
        return view;
      }
    };
  }
}

#endif // PHLEX_CORE_REFERENCE_RESOLUTION_HPP
