#ifndef PHLEX_CORE_INPUT_ARGUMENTS_HPP
#define PHLEX_CORE_INPUT_ARGUMENTS_HPP

#include "phlex/core/message.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/core/reference_resolution.hpp"
#include "phlex/model/handle.hpp"
#include "phlex/phlex_core_export.hpp"

#include <gsl/pointers>

#include <cstddef>
#include <ranges>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

namespace phlex::detail {
  namespace internal {
    PHLEX_CORE_EXPORT gsl::not_null<phlex::experimental::product_specification const*>
    resolve_product(product_selector const& selector,
                    phlex::experimental::product_store const& store);
  }

  template <typename T, std::size_t Offset = 0>
  struct retriever {
    using handle_arg_t = internal::handle_value_type<T>;
    product_selector query;
    template <typename Messages>
    auto retrieve(Messages const& messages) const
    {
      auto const& msg = [&]() -> message const& {
        if constexpr (std::same_as<std::remove_cvref_t<Messages>, message>) {
          return messages;
        } else {
          return std::get<Offset>(messages);
        }
      }();
      return msg.store->template get_handle<handle_arg_t>(
        internal::resolve_product(query, *msg.store));
    }
  };

  template <typename Param, std::size_t Offset>
  struct retriever_for_impl {
    using type = retriever<Param, Offset>;
  };

  template <typename L, typename R, typename D, std::size_t Offset>
  struct retriever_for_impl<experimental::resolved_association<L, R, D>, Offset> {
    using type = association_retriever<experimental::association<L, R, D>, Offset>;
  };

  template <typename L,
            typename R,
            experimental::association_side Side,
            typename D,
            std::size_t Offset>
  struct retriever_for_impl<experimental::resolved_association_side<L, R, Side, D>, Offset> {
    using type = association_side_retriever<experimental::association<L, R, D>, Offset, Side>;
  };

  template <typename Param, std::size_t Offset>
  using retriever_for = retriever_for_impl<std::remove_cvref_t<Param>, Offset>::type;

  template <typename Retriever>
  Retriever make_retriever(product_selectors const& ports, std::size_t offset)
  {
    if constexpr (requires { typename Retriever::handle_arg_t; }) {
      return Retriever{ports.at(offset)};
    } else {
      using selector_type = Retriever::selector_type;
      if constexpr (selector_type::number_ports == 2) {
        return Retriever{selector_type{ports.at(offset), ports.at(offset + 1)}};
      } else {
        return Retriever{
          selector_type{ports.at(offset), ports.at(offset + 1), ports.at(offset + 2)}};
      }
    }
  }

  template <typename InputTypes, std::size_t... Is>
  auto form_input_arguments_impl(product_selectors const& args, std::index_sequence<Is...>)
  {
    using layout = port_layout<InputTypes>;
    return std::make_tuple(
      make_retriever<retriever_for<std::tuple_element_t<Is, InputTypes>, layout::offsets[Is]>>(
        args, layout::offsets[Is])...);
  }

  template <typename InputTypes>
  auto form_input_arguments(product_selectors const& args)
  {
    constexpr auto num_inputs = std::tuple_size_v<InputTypes>;
    if (args.size() != number_ports_for<InputTypes>) {
      throw std::invalid_argument("Input port count does not match the function parameter layout");
    }
    return form_input_arguments_impl<InputTypes>(args, std::make_index_sequence<num_inputs>{});
  }

  template <typename InputTypes>
  using input_retriever_types = decltype(form_input_arguments<InputTypes>({}));
}

#endif // PHLEX_CORE_INPUT_ARGUMENTS_HPP
