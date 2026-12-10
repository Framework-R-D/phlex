#include "phlex/model/handle.hpp"
#include "phlex/model/type_id.hpp"

#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>
#include <fmt/format.h>

#include <array>
#include <atomic>
#include <functional>
#include <tuple>
#include <type_traits>
#include <typeindex>
#include <vector>

using phlex::experimental::make_type_id;
using phlex::experimental::type_id;

namespace {
  enum class test_enum : unsigned char { small, medium, large };

  struct test_struct {
    int a;
    char b;
    test_enum c;
    std::atomic<int> d;
  };
}

TEST_CASE("Type ID fundamental types", "[type_id]")
{
  static_assert(make_type_id<bool>().fundamental() == type_id::builtin::bool_v);
  static_assert(make_type_id<char>().fundamental() == type_id::builtin::char_v);
  static_assert(make_type_id<int>().fundamental() == type_id::builtin::int_v);
  static_assert(make_type_id<double>().fundamental() == type_id::builtin::double_v);
  static_assert(make_type_id<long>().fundamental() == type_id::builtin::long_v);
  static_assert(make_type_id<long long>().fundamental() == type_id::builtin::long_long_v);

  CHECK(make_type_id<bool>().fundamental() == type_id::builtin::bool_v);
  CHECK(make_type_id<char>().fundamental() == type_id::builtin::char_v);
  CHECK(make_type_id<int>().fundamental() == type_id::builtin::int_v);
  CHECK(make_type_id<double>().fundamental() == type_id::builtin::double_v);
  CHECK(make_type_id<long>().fundamental() == type_id::builtin::long_v);
  CHECK(make_type_id<long long>().fundamental() == type_id::builtin::long_long_v);
}

TEST_CASE("Type ID unsigned detection", "[type_id]")
{
  static_assert(not make_type_id<int>().is_unsigned());
  static_assert(make_type_id<unsigned int>().is_unsigned());
  static_assert(make_type_id<std::array<unsigned long, 5>>().is_unsigned());

  CHECK_FALSE(make_type_id<int>().is_unsigned());
  CHECK(make_type_id<unsigned int>().is_unsigned());
  CHECK(make_type_id<std::array<unsigned long, 5>>().is_unsigned());
}

TEST_CASE("Type ID list detection", "[type_id]")
{
  static_assert(not make_type_id<char>().is_list());
  static_assert(not make_type_id<int>().is_list());
  static_assert(not make_type_id<float>().is_list());
  static_assert(make_type_id<std::vector<char>>().is_list());
  static_assert(make_type_id<std::vector<int>>().is_list());
  static_assert(make_type_id<std::vector<float>>().is_list());
  static_assert(make_type_id<std::array<unsigned long, 5>>().is_list());

  CHECK_FALSE(make_type_id<char>().is_list());
  CHECK_FALSE(make_type_id<int>().is_list());
  CHECK_FALSE(make_type_id<float>().is_list());
  CHECK(make_type_id<std::vector<char>>().is_list());
  CHECK(make_type_id<std::vector<int>>().is_list());
  CHECK(make_type_id<std::vector<float>>().is_list());
  CHECK(make_type_id<std::array<unsigned long, 5>>().is_list());
}

TEST_CASE("Type ID equality and comparison", "[type_id]")
{
  static_assert(make_type_id<char>() != make_type_id<long>());
  static_assert(make_type_id<int>() == make_type_id<int const&>());

  CHECK(make_type_id<char>() != make_type_id<long>());
  CHECK(make_type_id<int>() == make_type_id<int const&>());
  CHECK(make_type_id<test_enum>() == make_type_id<std::underlying_type_t<test_enum>>());
  CHECK(make_type_id<test_struct>() > make_type_id<bool>());
}

TEST_CASE("Type ID exact type identity", "[type_id]")
{
  CHECK(make_type_id<int const&>().exact_type() == std::type_index{typeid(int)});
  CHECK(make_type_id<std::vector<int>>().exact_type() == std::type_index{typeid(std::vector<int>)});
  CHECK(make_type_id<test_enum>().exact_type() !=
        make_type_id<std::underlying_type_t<test_enum>>().exact_type());
}

TEST_CASE("Type ID children detection", "[type_id]")
{
  CHECK(make_type_id<test_struct>().has_children());
  CHECK_FALSE(make_type_id<char>().has_children());
}

TEMPLATE_TEST_CASE("Type ID handle qualifiers preserve product identity",
                   "[type_id]",
                   int,
                   std::vector<int>,
                   test_struct)
{
  using product_handle = phlex::handle<TestType>;
  auto check = []<typename HandleType>() {
    auto const product = make_type_id<TestType>();
    auto const handle = make_type_id<HandleType>();
    REQUIRE(handle.valid());
    CHECK(handle == product);
    CHECK(handle.exact_compare(product));
    CHECK(handle.is_list() == product.is_list());
    CHECK(handle.has_children() == product.has_children());
  };

  check.template operator()<product_handle>();
  check.template operator()<product_handle const>();
  check.template operator()<product_handle volatile>();
  check.template operator()<product_handle const volatile>();
  check.template operator()<product_handle&>();
  check.template operator()<product_handle const&>();
  check.template operator()<product_handle volatile&>();
  check.template operator()<product_handle const volatile&>();
  check.template operator()<product_handle&&>();
  check.template operator()<product_handle const&&>();
  check.template operator()<product_handle volatile&&>();
  check.template operator()<product_handle const volatile&&>();
}

TEST_CASE("Type ID non-handle normalization and exact identity", "[type_id]")
{
  auto const integer = make_type_id<int>();
  CHECK(make_type_id<int const*>() == integer);
  CHECK(make_type_id<int const*>().exact_compare(integer));
  CHECK(make_type_id<std::atomic<int> const&>() == integer);
  CHECK(make_type_id<std::atomic<int> const&>().exact_compare(integer));

  auto const enumeration = make_type_id<test_enum>();
  auto const underlying = make_type_id<std::underlying_type_t<test_enum>>();
  CHECK(enumeration == underlying);
  CHECK_FALSE(enumeration.exact_compare(underlying));

  auto const vector = make_type_id<std::vector<int>>();
  auto const array = make_type_id<std::array<int, 3>>();
  CHECK(vector == array);
  CHECK_FALSE(vector.exact_compare(array));

  CHECK_FALSE(make_type_id<std::tuple<int>>().valid());
  CHECK_FALSE(make_type_id<std::tuple<int> const&>().valid());
}

TEST_CASE("Type ID output type deduction", "[type_id]")
{
  std::function const test_fn = [](int a, float b) -> std::tuple<int, float> { return {a, b}; };
  phlex::detail::type_ids test_fn_out{make_type_id<int>(), make_type_id<float>()};
  CHECK(phlex::detail::make_output_type_ids<decltype(test_fn)>() == test_fn_out);
}

TEST_CASE("Type ID string formatting", "[type_id]")
{
  CHECK(fmt::format("{}", type_id{}) == "INVALID / EMPTY");
  CHECK(fmt::format("{}", make_type_id<void>()) == "void");
  CHECK(fmt::format("{}", make_type_id<bool>()) == "bool");
  CHECK(fmt::format("{}", make_type_id<char>()) == "char");
  CHECK(fmt::format("{}", make_type_id<int>()) == "int");
  CHECK(fmt::format("{}", make_type_id<short>()) == "short");
  CHECK(fmt::format("{}", make_type_id<long>()) == "long");
  CHECK(fmt::format("{}", make_type_id<long long>()) == "long long");
  CHECK(fmt::format("{}", make_type_id<float>()) == "float");
  CHECK(fmt::format("{}", make_type_id<double>()) == "double");
  CHECK(fmt::format("{}", make_type_id<long double>()) == "long double");
  CHECK(fmt::format("{}", make_type_id<std::vector<float>>()) == "LIST float");
  CHECK(fmt::format("{}", make_type_id<std::vector<unsigned int>>()) == "LIST unsigned int");
  CHECK(fmt::format("{}", make_type_id<test_struct>()) == "STRUCT {int, char, unsigned char, int}");
  CHECK(fmt::format("{}", make_type_id<std::vector<test_struct>>()) ==
        "LIST STRUCT {int, char, unsigned char, int}");
}
