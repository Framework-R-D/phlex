#include "phlex/metaprogramming/type_deduction.hpp"

#include <concepts>
#include <tuple>
#include <type_traits>
#include <utility>

using namespace phlex::detail;

namespace {
  int transform [[maybe_unused]] (double&) { return 1; };
  void observe [[maybe_unused]] (int) {}
  // NOLINTBEGIN(modernize-redundant-void-arg)
  // Using 'void' as an explicit input parameter is discouraged.  However, here we are
  // testing whether the framework can accurately return the correct number of parameters
  // when 'void' has been specified by a user.
  void only_void_param [[maybe_unused]] (void) {}
  // NOLINTEND(modernize-redundant-void-arg)
  std::tuple<> still_no_output [[maybe_unused]] () { return {}; }
  std::tuple<int, double> two_output_objects [[maybe_unused]] (int, double) { return {}; }
  auto const closure [[maybe_unused]] = [](int) -> double { return 2.; };
}

int main()
{
  static_assert(std::is_same<return_type<decltype(transform)>, int>{});
  static_assert(std::is_same<return_type<decltype(observe)>, void>{});
  static_assert(std::is_same<return_type<decltype(only_void_param)>, void>{});
  static_assert(std::is_same<return_type<decltype(still_no_output)>, std::tuple<>>{});
  static_assert(std::is_same<return_type<decltype(two_output_objects)>, std::tuple<int, double>>{});
  static_assert(std::is_same<return_type<decltype(closure)>, double>{});

  static_assert(number_parameters<decltype(transform)> == 1);
  static_assert(number_parameters<decltype(observe)> == 1);
  static_assert(number_parameters<decltype(only_void_param)> == 0);
  static_assert(number_parameters<decltype(still_no_output)> == 0);
  static_assert(number_parameters<decltype(two_output_objects)> == 2);

  static_assert(number_output_objects<decltype(transform)> == 1);
  static_assert(number_output_objects<decltype(observe)> == 0);
  static_assert(number_output_objects<decltype(only_void_param)> == 0);
  static_assert(number_output_objects<decltype(still_no_output)> == 0);
  static_assert(number_output_objects<decltype(two_output_objects)> == 2);

  static_assert(std::same_as<skip_first_type<std::pair<int, double>>, std::tuple<double>>);
  static_assert(std::same_as<skip_first_type<std::tuple<int, double>>, std::tuple<double>>);
  static_assert(
    std::same_as<skip_first_type<std::tuple<int, double, char>>, std::tuple<double, char>>);
  static_assert(std::same_as<skip_first_type<std::pair<int, std::tuple<double, char>>>,
                             std::tuple<std::tuple<double, char>>>);
  static_assert(std::tuple_size_v<skip_first_type<std::pair<int, double>>> == 1);
  static_assert(std::tuple_size_v<skip_first_type<std::tuple<int, double>>> == 1);
  static_assert(std::tuple_size_v<skip_first_type<std::tuple<int, double, char>>> == 2);
  static_assert(std::tuple_size_v<skip_first_type<std::pair<int, std::tuple<double, char>>>> == 1);
}
