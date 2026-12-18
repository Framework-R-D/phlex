#ifndef PHLEX_CORE_BIND_LOCAL_REFERENCES_HPP
#define PHLEX_CORE_BIND_LOCAL_REFERENCES_HPP

// Post-dispatch binding of local references.
//
// When an algorithm returns an association containing local references (references to
// elements of the algorithm's own output products), the framework binds them to concrete
// element_tokens before the products are published.  The binding needs only information the
// framework already has: the data-cell index of the new store, the stage, and the
// product_specification of each output product.

#include "phlex/metaprogramming/type_deduction.hpp"
#include "phlex/model/association.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/model/reference_token.hpp"
#include "phlex/phlex_core_export.hpp"

#include <boost/core/demangle.hpp>
#include <fmt/format.h>

#include <concepts>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <type_traits>
#include <typeinfo>
#include <utility>
#include <vector>

namespace phlex::detail {

  // Information about the output products of one algorithm invocation.
  struct output_binding_context {
    data_cell_index const& index;
    phlex::experimental::identifier const& stage;
    phlex::experimental::product_specifications const& specs;
    job_origin_ptr origin{};
  };

  namespace internal {
    template <typename T>
    struct is_vector_of : std::false_type {};
    template <typename T, typename A>
    struct is_vector_of<std::vector<T, A>> : std::true_type {
      using value_type = T;
    };

    // Index of the output slot (position in the return tuple) whose element type is T.
    template <typename T, typename... Outputs>
    constexpr std::optional<std::size_t> unique_slot_for_element(
      phlex::experimental::local_reference const& local)
    {
      std::optional<std::size_t> found;
      std::size_t count = 0;
      std::size_t i = 0;
      (
        [&]<typename O>() {
          using o = std::remove_cvref_t<O>;
          bool const matches = local.element
                                 ? std::same_as<o, std::vector<T>> and not std::same_as<T, bool>
                                 : std::same_as<o, T>;
          if (matches) {
            found = i;
            ++count;
          }
          ++i;
        }.template operator()<Outputs>(),
        ...);
      return count == 1 ? found : std::nullopt;
    }

    template <typename T, typename OutputTuple>
    struct slot_finder;

    template <typename T, typename... Outputs>
    struct slot_finder<T, std::tuple<Outputs...>> {
      static constexpr std::optional<std::size_t> find(
        phlex::experimental::local_reference const& local)
      {
        return unique_slot_for_element<T, std::remove_cvref_t<Outputs>...>(local);
      }
    };

    // How an output object can serve as the target of a local reference of referenced type T.
    enum class target_kind : char { element_collection, whole_product, incompatible };

    template <typename T, typename Output>
    consteval target_kind kind_of()
    {
      using o = std::remove_cvref_t<Output>;
      if constexpr (std::same_as<o, std::vector<T>> and not std::same_as<T, bool>) {
        return target_kind::element_collection;
      } else if constexpr (std::same_as<o, T>) {
        return target_kind::whole_product;
      } else {
        return target_kind::incompatible;
      }
    }

    template <typename Output>
    std::size_t size_of(Output const& output)
    {
      if constexpr (is_vector_of<std::remove_cvref_t<Output>>::value) {
        return output.size();
      } else {
        return 0;
      }
    }

    // Non-template run-time check so that each failure path is compiled and tested once.
    PHLEX_CORE_EXPORT void check_local_target(phlex::experimental::local_reference const& local,
                                              target_kind kind,
                                              std::size_t size,
                                              std::size_t slot,
                                              std::type_info const& referenced);

    template <typename T, typename OutputTuple>
    phlex::experimental::guarded_reference bind_one(
      phlex::experimental::local_reference const& local,
      output_binding_context const& ctx,
      OutputTuple const& outputs)
    {
      std::optional<std::size_t> slot = local.slot;
      if (not slot) {
        slot = slot_finder<T, OutputTuple>::find(local);
      }
      if (not slot) {
        throw std::runtime_error(
          fmt::format("Cannot bind local reference: the output tuple does not contain exactly "
                      "one product whose element type is {}; specify the slot explicitly.",
                      boost::core::demangle(typeid(T).name())));
      }
      if (*slot >= ctx.specs.size() or *slot >= std::tuple_size_v<OutputTuple>) {
        throw std::runtime_error(fmt::format(
          "Cannot bind local reference: slot {} exceeds the number of output products ({}).",
          *slot,
          ctx.specs.size()));
      }
      for (std::size_t i = 0; i < ctx.specs.size(); ++i) {
        if (i != *slot and ctx.specs[i].creator() == ctx.specs[*slot].creator() and
            ctx.specs[i].suffix() == ctx.specs[*slot].suffix()) {
          throw std::runtime_error(
            "Cannot bind local reference: ambiguous output product locator.");
        }
      }
      // The slot is a run-time value; look up the compile-time kind and size of that output.
      std::optional<phlex::experimental::reference_guard> guard;
      [&]<std::size_t... Is>(std::index_sequence<Is...>) {
        auto check_output = [&]<std::size_t I>() {
          if (I != *slot) {
            return;
          }
          auto const size = size_of(std::get<I>(outputs));
          check_local_target(
            local, kind_of<T, std::tuple_element_t<I, OutputTuple>>(), size, I, typeid(T));
          if (local.element && ctx.origin) {
            guard.emplace(*ctx.origin, size);
          }
        };
        (check_output.template operator()<Is>(), ...);
      }(std::make_index_sequence<std::tuple_size_v<OutputTuple>>{});

      return {.token = {phlex::experimental::cell_coordinate{ctx.index},
                        phlex::experimental::product_locator::from(ctx.specs[*slot], ctx.stage),
                        local.element},
              .guard = std::move(guard)};
    }
  }

  // Binds every local reference in every association contained in 'result' (a single value
  // or a tuple of values).  Non-association outputs are untouched.
  template <typename OutputTuple, typename Result>
  void bind_local_references(Result& result, output_binding_context const& ctx)
  {
    // View the result uniformly as a tuple so that slot validation can inspect the named
    // output object.  A single (non-tuple) result is slot 0.
    auto const as_tuple = [&result]() {
      if constexpr (is_tuple<std::remove_cvref_t<Result>>::value) {
        return std::apply([](auto const&... outs) { return std::tie(outs...); }, result);
      } else {
        return std::tie(result);
      }
    }();
    using outputs_view_t = std::remove_cvref_t<decltype(as_tuple)>;
    static_assert(std::tuple_size_v<outputs_view_t> == std::tuple_size_v<OutputTuple>,
                  "The result does not have the expected number of output products.");

    auto bind_in = [&ctx, &as_tuple]<typename Output>(Output& out) {
      using o = std::remove_cvref_t<Output>;
      if constexpr (phlex::experimental::is_association<o>::value) {
        out.bind_local(
          [&](phlex::experimental::local_reference const& l) {
            return internal::bind_one<typename o::left_type, outputs_view_t>(l, ctx, as_tuple);
          },
          [&](phlex::experimental::local_reference const& l) {
            return internal::bind_one<typename o::right_type, outputs_view_t>(l, ctx, as_tuple);
          });
      }
    };
    if constexpr (is_tuple<std::remove_cvref_t<Result>>::value) {
      std::apply([&](auto&... outs) { (bind_in(outs), ...); }, result);
    } else {
      bind_in(result);
    }
  }
}

#endif // PHLEX_CORE_BIND_LOCAL_REFERENCES_HPP
