#include "phlex/metaprogramming/delegate.hpp"

#include <catch2/catch_test_macros.hpp>

#include <concepts>
#include <functional>
#include <memory>
#include <tuple>
#include <utility>

using namespace phlex::detail;

namespace {
  struct input_type {
    int value;
  };

  struct output_type {
    int value;
    auto operator<=>(output_type const&) const = default;
  };

  output_type double_value(input_type const& input) { return {input.value * 2}; }

  template <typename F>
  auto algorithm_bits_for(F function)
  {
    return algorithm_bits{std::shared_ptr<void>{}, std::move(function)};
  }
}

TEST_CASE("algorithm_bits share delegated signatures and retain callable state", "[algorithm_bits]")
{
  struct bound_transform {
    int factor;
    // We are purposely not marking these member functions as const to test that algorithm_bits can
    // handle non-const member functions.
    // NOLINTBEGIN(readability-make-member-function-const)
    output_type apply(input_type const& input) { return {input.value * factor}; }
    output_type apply_noexcept(input_type const& input) noexcept { return {input.value * factor}; }
    // NOLINTEND(readability-make-member-function-const)
    output_type apply_const(input_type const& input) const { return {input.value * factor}; }
    output_type apply_const_noexcept(input_type const& input) const noexcept
    {
      return {input.value * factor};
    }
  };

  auto first = algorithm_bits_for([](input_type const& input) { return output_type{input.value}; });
  auto second = algorithm_bits_for(
    [factor = 3](input_type const& input) { return output_type{input.value * factor}; });
  auto free_function = algorithm_bits_for(double_value);
  auto object = std::make_shared<bound_transform>(4);
  auto member = algorithm_bits{object, &bound_transform::apply};
  auto const_member = algorithm_bits{object, &bound_transform::apply_const};
  auto noexcept_member = algorithm_bits{object, &bound_transform::apply_noexcept};
  auto const_noexcept_member = algorithm_bits{object, &bound_transform::apply_const_noexcept};

  STATIC_CHECK(std::same_as<decltype(first), decltype(second)>);
  STATIC_CHECK(std::same_as<decltype(first), decltype(free_function)>);
  STATIC_CHECK(std::same_as<decltype(first), decltype(member)>);
  STATIC_CHECK(std::same_as<decltype(first), decltype(const_member)>);
  STATIC_CHECK(std::same_as<decltype(first), decltype(noexcept_member)>);
  STATIC_CHECK(std::same_as<decltype(first), decltype(const_noexcept_member)>);
  STATIC_CHECK(
    std::same_as<decltype(first)::algorithm_type, std::function<output_type(input_type const&)>>);
  STATIC_CHECK(decltype(first)::number_inputs == 1u);
  STATIC_CHECK(decltype(first)::number_outputs == 1u);
  STATIC_CHECK(std::same_as<decltype(first)::input_parameters<1>, std::tuple<input_type const&>>);

  auto first_callable = first.release_algorithm();
  CHECK(first_callable(input_type{5}) == output_type{5});
  auto second_callable = second.release_algorithm();
  CHECK(second_callable(input_type{5}) == output_type{15});
  auto free_callable = free_function.release_algorithm();
  CHECK(free_callable(input_type{5}) == output_type{10});
  auto member_callable = member.release_algorithm();
  CHECK(member_callable(input_type{5}) == output_type{20});
  auto const_member_callable = const_member.release_algorithm();
  CHECK(const_member_callable(input_type{5}) == output_type{20});
  auto noexcept_member_callable = noexcept_member.release_algorithm();
  CHECK(noexcept_member_callable(input_type{5}) == output_type{20});
  auto const_noexcept_member_callable = const_noexcept_member.release_algorithm();
  CHECK(const_noexcept_member_callable(input_type{5}) == output_type{20});
}

TEST_CASE("algorithm_bits retain bound objects until the released callable is destroyed",
          "[algorithm_bits]")
{
  struct bound_transform {
    int factor;
    output_type apply(input_type const& input) const { return {input.value * factor}; }
  };

  auto object = std::make_shared<bound_transform>(4);
  std::weak_ptr<bound_transform> const weak_object = object;
  {
    auto bits = algorithm_bits{object, &bound_transform::apply};
    object.reset();
    REQUIRE_FALSE(weak_object.expired());

    auto callable = bits.release_algorithm();
    REQUIRE_FALSE(weak_object.expired());
    CHECK(callable(input_type{5}) == output_type{20});
  }
  CHECK(weak_object.expired());
}
