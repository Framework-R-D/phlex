#ifndef PHLEX_CORE_DETAIL_UNFOLD_ADAPTERS_HPP
#define PHLEX_CORE_DETAIL_UNFOLD_ADAPTERS_HPP

#include "phlex/metaprogramming/type_deduction.hpp"

#include <concepts>
#include <functional>
#include <tuple>
#include <utility>

namespace phlex::detail {

  // The callable_adapter class template exists to support functions
  // that may or may not take the object as the first argument.
  template <typename Object, typename Callable>
  class callable_adapter {
  public:
    callable_adapter(Object& obj, Callable const& callable) : obj_{obj}, callable_{callable} {}

    template <typename... Args>
    decltype(auto) operator()(Args&&... args) const
      requires(std::invocable<Callable const&, Object&, Args...> ||
               std::invocable<Callable const&, Args...>)
    {
      if constexpr (std::invocable<Callable const&, Object&, Args...>) {
        return std::invoke(callable_, obj_, std::forward<Args>(args)...);
      } else {
        return std::invoke(callable_, std::forward<Args>(args)...);
      }
    }

  private:
    // NOLINTBEGIN(cppcoreguidelines-avoid-const-or-ref-data-members)
    Object& obj_;
    Callable const& callable_;
    // NOLINTEND(cppcoreguidelines-avoid-const-or-ref-data-members)
  };

  // Wraps the unfold predicate, delegating optional object binding to callable_adapter.
  template <typename Object, typename Predicate>
  class predicate_adapter {
  public:
    predicate_adapter(Object& obj, Predicate const& predicate) : callable_{obj, predicate} {}

    template <typename... Args>
    bool operator()(Args&&... args) const
      requires std::invocable<callable_adapter<Object, Predicate> const&, Args...>
    {
      return callable_(std::forward<Args>(args)...);
    }

  private:
    callable_adapter<Object, Predicate> callable_;
  };

  // Invokes the unfold operation through callable_adapter and separates its next value from
  // the remaining return slots, packaged as a tuple of products.
  template <typename Object, typename Unfold>
  class unfold_adapter {
    using result_type = return_type<Unfold>;

  public:
    unfold_adapter(Object& obj, Unfold const& unfold) : callable_{obj, unfold} {}

    template <typename... Args>
    auto operator()(Args&&... args) const
      requires std::invocable<callable_adapter<Object, Unfold> const&, Args...>
    {
      return std::apply(
        [](auto&& next_value, auto&&... results) {
          return std::pair<std::tuple_element_t<0, result_type>, skip_first_type<result_type>>{
            std::forward<decltype(next_value)>(next_value),
            {std::forward<decltype(results)>(results)...}};
        },
        callable_(std::forward<Args>(args)...));
    }

  private:
    callable_adapter<Object, Unfold> callable_;
  };
}

#endif // PHLEX_CORE_DETAIL_UNFOLD_ADAPTERS_HPP
