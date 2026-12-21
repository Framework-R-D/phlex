#include "phlex/core/resource/catalog.hpp"
#include "phlex/core/resource/concepts.hpp"
#include "test/resources_for_testing.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <gsl/pointers>
#include <oneapi/tbb/flow_graph.h>

#include <atomic>
#include <concepts>
#include <tuple>
#include <utility>
#include <vector>

using namespace phlex::detail;
using namespace phlex::test;

namespace {
  struct counted_unlimited_resource {
    explicit counted_unlimited_resource(int& constructions) { ++constructions; }
  };

  struct counted_serialized_resource {
    using token_type = counted_serialized_resource const*;

    explicit counted_serialized_resource(int& constructions) { ++constructions; }
  };

  struct counting_pooled_resource {
    counting_pooled_resource(int& constructions, int& calls, std::vector<int> values) :
      calls{calls}, values{std::move(values)}
    {
      ++constructions;
    }

    std::vector<int> tokens() const
    {
      ++calls;
      return values;
    }

    int& calls; // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
    std::vector<int> values;
  };

  template <typename Resource, typename IsValid>
  void verify_pooled_tokens(resource_catalog& catalog,
                            IsValid is_valid,
                            unsigned int number_of_messages = 2)
  {
    catalog.add_pooled<Resource>();
    tbb::flow::graph graph;
    std::atomic<unsigned int> valid_tokens{};
    tbb::flow::resource_limited_node<int, std::tuple<>> node{
      graph,
      tbb::flow::serial,
      std::tie(catalog.limiter_for<Resource>()),
      [&valid_tokens, is_valid](int, auto&, internal::resource_access_type_t<Resource> token) {
        if (is_valid(token)) {
          ++valid_tokens;
        }
      }};
    for (unsigned int i = 0; i < number_of_messages; ++i) {
      REQUIRE(node.try_put(static_cast<int>(i)));
    }
    graph.wait_for_all();
    CHECK(valid_tokens == number_of_messages);
  }
}

TEST_CASE("resource catalog", "[resource]")
{
  resource_catalog catalog;

  SECTION("registered resources can be looked up")
  {
    catalog.add_serialized<marker_value_token_resource>();
    CHECK_NOTHROW(catalog.limiter_for<marker_value_token_resource>());
  }

  SECTION("unlimited resources provide read-only access")
  {
    catalog.add_unlimited<integer_unlimited_resource>(42);
    auto const resource = catalog.access_for<integer_unlimited_resource>();
    STATIC_CHECK(
      std::same_as<decltype(resource), gsl::not_null<integer_unlimited_resource const*> const>);
    CHECK(resource->value == 42);
  }

  SECTION("serialized resources can provide a value")
  {
    catalog.add_serialized<value_token_resource>(42);
    CHECK_NOTHROW(catalog.limiter_for<value_token_resource>());
  }

  SECTION("pooled resources materialize a temporary token range once")
  {
    int constructions{};
    int calls{};
    catalog.add_pooled<counting_pooled_resource>(constructions, calls, std::vector{11, 29, 47});
    CHECK(constructions == 1);
    CHECK(calls == 1);
    CHECK_NOTHROW(catalog.limiter_for<counting_pooled_resource>());
    CHECK(calls == 1);
  }

  SECTION("explicit pointer handles refer to resource-owned elements")
  {
    verify_pooled_tokens<pooled_object_view_resource>(
      catalog, [](int const* token) { return token && (*token == 11 || *token == 29); });
  }

  SECTION("owning ranges and views supply copied value handles")
  {
    auto is_expected_value = [](int token) { return token == 11 || token == 29; };
    verify_pooled_tokens<pooled_object_reference_resource>(catalog, is_expected_value);
    verify_pooled_tokens<temporary_pooled_objects_resource>(catalog, is_expected_value);
    verify_pooled_tokens<filtered_pooled_resource>(catalog, is_expected_value);
  }

  SECTION("prvalue input ranges with distinct sentinels supply value handles")
  {
    verify_pooled_tokens<prvalue_pooled_objects_resource>(
      catalog, [](int token) { return token == 11 || token == 12; }, 1);
  }

  SECTION("pointer ranges supply pointer values rather than their addresses")
  {
    catalog.add_pooled<pooled_token_resource>();
    tbb::flow::graph graph;
    std::atomic<bool> received_null_token{};
    tbb::flow::resource_limited_node<int, std::tuple<>> node{
      graph,
      tbb::flow::serial,
      std::tie(catalog.limiter_for<pooled_token_resource>()),
      [&received_null_token](int, auto&, int const* token) {
        received_null_token = token == nullptr;
      }};
    REQUIRE(node.try_put(0));
    graph.wait_for_all();
    CHECK(received_null_token);
  }

  SECTION("empty pooled resources throw during registration")
  {
    int constructions{};
    int calls{};
    CHECK_THROWS_WITH(
      catalog.add_pooled<counting_pooled_resource>(constructions, calls, std::vector<int>{}),
      Catch::Matchers::ContainsSubstring("counting_pooled_resource") &&
        Catch::Matchers::ContainsSubstring("empty token pool"));
    CHECK(constructions == 1);
    CHECK(calls == 1);
    CHECK_THROWS_WITH(catalog.limiter_for<counting_pooled_resource>(),
                      Catch::Matchers::ContainsSubstring("has not been registered"));
  }

  SECTION("duplicate pooled registrations throw without constructing another resource")
  {
    int constructions{};
    int calls{};
    catalog.add_pooled<counting_pooled_resource>(constructions, calls, std::vector{11});
    CHECK(constructions == 1);
    CHECK(calls == 1);
    CHECK_THROWS_WITH(
      catalog.add_pooled<counting_pooled_resource>(constructions, calls, std::vector{29}),
      Catch::Matchers::ContainsSubstring("has already been registered"));
    CHECK(constructions == 1);
    CHECK(calls == 1);
  }

  SECTION("duplicate serialized registrations throw without constructing another resource")
  {
    int constructions = 0;
    catalog.add_serialized<counted_serialized_resource>(constructions);
    auto& limiter = catalog.limiter_for<counted_serialized_resource>();
    CHECK(constructions == 1);
    CHECK_THROWS_WITH(catalog.add_serialized<counted_serialized_resource>(constructions),
                      Catch::Matchers::ContainsSubstring("Resource of type '") &&
                        Catch::Matchers::ContainsSubstring("' has already been registered"));
    CHECK(constructions == 1);
    CHECK(&catalog.limiter_for<counted_serialized_resource>() == &limiter);
  }

  SECTION("duplicate unlimited registrations throw without constructing another resource")
  {
    int constructions = 0;
    catalog.add_unlimited<counted_unlimited_resource>(constructions);
    auto const resource = catalog.access_for<counted_unlimited_resource>();
    CHECK(constructions == 1);
    CHECK_THROWS_WITH(catalog.add_unlimited<counted_unlimited_resource>(constructions),
                      Catch::Matchers::ContainsSubstring("Resource of type '") &&
                        Catch::Matchers::ContainsSubstring("' has already been registered"));
    CHECK(constructions == 1);
    CHECK(catalog.access_for<counted_unlimited_resource>() == resource);
  }

  SECTION("missing resources throw")
  {
    CHECK_THROWS_WITH(catalog.limiter_for<marker_value_token_resource>(),
                      Catch::Matchers::ContainsSubstring("Resource of type '") &&
                        Catch::Matchers::ContainsSubstring("' has not been registered"));
    CHECK_THROWS_WITH(catalog.access_for<integer_unlimited_resource>(),
                      Catch::Matchers::ContainsSubstring("Resource of type '") &&
                        Catch::Matchers::ContainsSubstring("' has not been registered"));
    CHECK_THROWS_WITH(catalog.limiter_for<pooled_token_resource>(),
                      Catch::Matchers::ContainsSubstring("Resource of type '") &&
                        Catch::Matchers::ContainsSubstring("' has not been registered"));
  }
}
