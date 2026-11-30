#include "phlex/core/framework_graph.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/core/resource/catalog.hpp"
#include "phlex/core/resource/concepts.hpp"
#include "phlex/core/resource/dependencies.hpp"
#include "phlex/core/resource_api.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/utilities/sleep_for.hpp"
#include "phlex/utilities/thread_counter.hpp"

// Public provider of mp_list; include-cleaner sees only Boost's ignored detail declaration.
#include <boost/mp11/list.hpp> // IWYU pragma: keep
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <gsl/pointers>
#include <oneapi/tbb/flow_graph.h>

#include <array>
#include <atomic>
// Provides chrono literals used below but attributed to a transitive include by include-cleaner.
#include <chrono> // IWYU pragma: keep
#include <concepts>
#include <memory>
#include <ranges>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace phlex;
using namespace phlex::detail;
using namespace std::chrono_literals;

namespace {
  struct catch2_resource {
    using token_type = catch2_resource;
  };

  struct pointer_resource {
    using token_type = pointer_resource const*;
  };

  struct unlimited_resource_type {
    explicit unlimited_resource_type(int v) : value{v} {}

    int value;
  };

  struct default_unlimited_resource {};

  struct counted_unlimited_resource {
    explicit counted_unlimited_resource(int& constructions) { ++constructions; }
  };

  struct counted_serialized_resource {
    using token_type = counted_serialized_resource const*;

    explicit counted_serialized_resource(int& constructions) { ++constructions; }
  };

  struct invalid_serialized_resource {
    using token_type = int*;
  };

  struct value_token_resource {
    using token_type = value_token_resource;

    explicit value_token_resource(int v) : value{v} {}

    int value;
  };

  struct custom_token_resource {
    using token_type = int;

    static int token() { return 42; }
  };

  struct const_member_token_resource {
    using token_type = int;

    // No state is necessary for this test, so we suppress the clang-tidy warning.
    // NOLINTNEXTLINE(readability-convert-member-functions-to-static)
    int token() const { return 24; }
  };

  // A malformed pooled declaration must not fall back to unlimited registration.
  struct mutable_tokens_unlimited_resource {
    void tokens() {}
  };

  // A mutable-only tokens() declaration makes this resource invalid.
  struct mutable_tokens_serialized_resource {
    using token_type = mutable_tokens_serialized_resource const*;

    void tokens() {}
  };

  struct pooled_token_resource {
    static auto tokens() { return std::array<int*, 1>{}; }
  };

  struct pooled_view_resource {
    static auto tokens() { return std::span<int const>{}; }
  };

  struct pooled_object_view_resource {
    std::array<int, 2> values{11, 29};

    auto tokens() const
    {
      return values | std::views::transform([](int const& value) { return &value; });
    }
  };

  struct pooled_object_reference_resource {
    std::vector<int> values{11, 29};

    std::vector<int> const& tokens() const { return values; }
  };

  struct temporary_pooled_objects_resource {
    static std::vector<int> tokens() { return {11, 29}; }
  };

  struct filtered_pooled_resource {
    std::array<int, 3> values{11, 0, 29};

    auto tokens() const
    {
      return values | std::views::filter([](int value) { return value != 0; });
    }
  };

  struct proxy_pooled_objects_resource {
    std::vector<bool> values{true, false};

    auto tokens() const { return std::views::all(values); }
  };

  struct prvalue_pooled_objects_resource {
    static auto tokens() { return std::views::iota(11) | std::views::take(2); }
  };

  struct counting_pooled_resource {
    counting_pooled_resource(int& calls, std::vector<int> values) :
      calls{calls}, values{std::move(values)}
    {
    }

    std::vector<int> tokens() const
    {
      ++calls;
      return values;
    }

    int& calls; // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
    std::vector<int> values;
  };

  struct invalid_pooled_range_resource {
    static int tokens() { return 42; }
  };

  struct noncopyable_pooled_token_resource {
    static auto tokens() { return std::array<std::unique_ptr<int>, 1>{}; }
  };

  struct nonassignable_pooled_token_resource {
    struct token {
      // NOLINTNEXTLINE(readability-identifier-naming, cppcoreguidelines-avoid-const-or-ref-data-members)
      int const value;
    };

    static auto tokens() { return std::array<token, 1>{{{42}}}; }
  };

  using mixed_dependencies = resource_dependencies<catch2_resource, unlimited_resource_type>;
  using reversed_dependencies = resource_dependencies<unlimited_resource_type, catch2_resource>;
  using serialized_dependencies = resource_dependencies<catch2_resource, catch2_resource>;
  using pooled_dependencies = resource_dependencies<pooled_token_resource, unlimited_resource_type>;

  template <typename T>
  concept graph_accepts_unlimited =
    requires(framework_graph& graph) { graph.template add_unlimited_resource<T>(); };

  template <typename T>
  concept graph_accepts_serialized =
    requires(framework_graph& graph) { graph.template add_serialized_resource<T>(); };

  template <typename T>
  concept catalog_accepts_unlimited =
    requires(resource_catalog& catalog) { catalog.template add_unlimited<T>(); };

  template <typename T>
  concept catalog_accepts_serialized =
    requires(resource_catalog& catalog) { catalog.template add_serialized<T>(); };

  template <typename T>
  concept graph_accepts_pooled =
    requires(framework_graph& graph) { graph.template add_pooled_resource<T>(); };

  template <typename T>
  concept catalog_accepts_pooled =
    requires(resource_catalog& catalog) { catalog.template add_pooled<T>(); };

  static_assert(graph_accepts_unlimited<default_unlimited_resource>);
  static_assert(not graph_accepts_serialized<default_unlimited_resource>);
  static_assert(catalog_accepts_unlimited<default_unlimited_resource>);
  static_assert(not catalog_accepts_serialized<default_unlimited_resource>);

  static_assert(not graph_accepts_unlimited<pointer_resource>);
  static_assert(graph_accepts_serialized<pointer_resource>);
  static_assert(not catalog_accepts_unlimited<pointer_resource>);
  static_assert(catalog_accepts_serialized<pointer_resource>);

  static_assert(not graph_accepts_unlimited<custom_token_resource>);
  static_assert(graph_accepts_serialized<custom_token_resource>);
  static_assert(not catalog_accepts_unlimited<custom_token_resource>);
  static_assert(catalog_accepts_serialized<custom_token_resource>);

  static_assert(not graph_accepts_unlimited<const_member_token_resource>);
  static_assert(graph_accepts_serialized<const_member_token_resource>);
  static_assert(not catalog_accepts_unlimited<const_member_token_resource>);
  static_assert(catalog_accepts_serialized<const_member_token_resource>);

  static_assert(not graph_accepts_unlimited<mutable_tokens_unlimited_resource>);
  static_assert(not graph_accepts_serialized<mutable_tokens_unlimited_resource>);
  static_assert(not catalog_accepts_unlimited<mutable_tokens_unlimited_resource>);
  static_assert(not catalog_accepts_serialized<mutable_tokens_unlimited_resource>);

  static_assert(not graph_accepts_unlimited<mutable_tokens_serialized_resource>);
  static_assert(not graph_accepts_serialized<mutable_tokens_serialized_resource>);
  static_assert(not catalog_accepts_unlimited<mutable_tokens_serialized_resource>);
  static_assert(not catalog_accepts_serialized<mutable_tokens_serialized_resource>);

  static_assert(not graph_accepts_unlimited<pooled_token_resource>);
  static_assert(not graph_accepts_serialized<pooled_token_resource>);
  static_assert(graph_accepts_pooled<pooled_token_resource>);
  static_assert(not catalog_accepts_unlimited<pooled_token_resource>);
  static_assert(not catalog_accepts_serialized<pooled_token_resource>);
  static_assert(catalog_accepts_pooled<pooled_token_resource>);

  static_assert(not graph_accepts_unlimited<invalid_serialized_resource>);
  static_assert(not graph_accepts_serialized<invalid_serialized_resource>);
  static_assert(not catalog_accepts_unlimited<invalid_serialized_resource>);
  static_assert(not catalog_accepts_serialized<invalid_serialized_resource>);

  // Unlimited resources.
  static_assert(unlimited_resource<unlimited_resource_type>);
  static_assert(not serialized_resource<unlimited_resource_type>);
  static_assert(std::same_as<internal::resource_access_type_t<unlimited_resource_type>,
                             unlimited_resource_type const*>);

  // Pointer-token serialized resources.
  static_assert(not unlimited_resource<catch2_resource>);
  static_assert(serialized_resource<catch2_resource>);
  static_assert(not pooled_resource<catch2_resource>);
  static_assert(std::same_as<internal::resource_access_type_t<catch2_resource>, catch2_resource>);
  static_assert(
    std::same_as<decltype(std::declval<resource_catalog const&>().limiter_for<catch2_resource>()),
                 tbb::flow::resource_limiter<catch2_resource>&>);

  // Value-token serialized resources.
  static_assert(serialized_resource<value_token_resource>);
  static_assert(
    std::same_as<internal::resource_access_type_t<value_token_resource>, value_token_resource>);
  static_assert(std::same_as<decltype(std::declval<resource_catalog const&>()
                                        .limiter_for<value_token_resource>()),
                             tbb::flow::resource_limiter<value_token_resource>&>);

  // Custom-token serialized resources.
  static_assert(serialized_resource<custom_token_resource>);
  static_assert(std::same_as<decltype(std::declval<resource_catalog const&>()
                                        .limiter_for<custom_token_resource>()),
                             tbb::flow::resource_limiter<int>&>);

  // Invalid token types.
  static_assert(not resource_token_constructible<invalid_serialized_resource>);
  static_assert(not serialized_resource<invalid_serialized_resource>);

  // Pooled handles are inferred from range values, not range references.
  static_assert(pooled_resource<pooled_token_resource>);
  static_assert(pooled_resource_registration<pooled_token_resource>);
  static_assert(not serialized_resource<pooled_token_resource>);
  static_assert(pooled_resource<pooled_view_resource>);
  static_assert(pooled_resource_registration<pooled_view_resource>);
  static_assert(not pooled_resource_registration<pooled_view_resource const>);
  static_assert(not pooled_resource_registration<pooled_view_resource, int>);
  static_assert(not serialized_resource<pooled_view_resource>);

  static_assert(pooled_resource<pooled_object_view_resource>);
  static_assert(graph_accepts_pooled<pooled_object_view_resource>);
  static_assert(catalog_accepts_pooled<pooled_object_view_resource>);
  static_assert(pooled_resource<pooled_object_reference_resource>);
  static_assert(pooled_resource<temporary_pooled_objects_resource>);
  static_assert(graph_accepts_pooled<temporary_pooled_objects_resource>);
  static_assert(catalog_accepts_pooled<temporary_pooled_objects_resource>);
  static_assert(not serialized_resource<temporary_pooled_objects_resource>);
  static_assert(pooled_resource<filtered_pooled_resource>);
  static_assert(pooled_resource<proxy_pooled_objects_resource>);
  static_assert(pooled_resource<prvalue_pooled_objects_resource>);
  static_assert(
    std::same_as<internal::resource_access_type_t<pooled_object_view_resource>, int const*>);
  static_assert(
    std::same_as<internal::resource_access_type_t<pooled_object_reference_resource>, int>);
  static_assert(
    std::same_as<internal::resource_access_type_t<proxy_pooled_objects_resource>, bool>);

  // Malformed token ranges are neither pooled nor eligible for serialized fallback.
  static_assert(not pooled_resource<invalid_pooled_range_resource>);
  static_assert(not unlimited_resource<invalid_pooled_range_resource>);
  static_assert(not graph_accepts_unlimited<invalid_pooled_range_resource>);
  static_assert(not serialized_resource<invalid_pooled_range_resource>);
  static_assert(not graph_accepts_serialized<invalid_pooled_range_resource>);
  static_assert(not catalog_accepts_serialized<invalid_pooled_range_resource>);
  static_assert(not pooled_resource<noncopyable_pooled_token_resource>);
  static_assert(not serialized_resource<noncopyable_pooled_token_resource>);
  static_assert(not pooled_resource<nonassignable_pooled_token_resource>);
  static_assert(not serialized_resource<nonassignable_pooled_token_resource>);
  static_assert(not pooled_resource<mutable_tokens_serialized_resource>);
  static_assert(not serialized_resource<mutable_tokens_serialized_resource>);

  // Resource dependency partitioning.
  static_assert(mixed_dependencies::has_limited_resources);
  static_assert(
    std::same_as<mixed_dependencies::limited_resources, boost::mp11::mp_list<catch2_resource>>);
  static_assert(std::same_as<mixed_dependencies::unlimited_resources,
                             boost::mp11::mp_list<unlimited_resource_type>>);
  static_assert(std::same_as<mixed_dependencies::limited_resource_indices, std::index_sequence<0>>);
  static_assert(
    std::same_as<mixed_dependencies::unlimited_resource_indices, std::index_sequence<1>>);

  static_assert(reversed_dependencies::has_limited_resources);
  static_assert(
    std::same_as<reversed_dependencies::limited_resource_indices, std::index_sequence<1>>);
  static_assert(
    std::same_as<reversed_dependencies::unlimited_resource_indices, std::index_sequence<0>>);

  static_assert(serialized_dependencies::has_limited_resources);
  static_assert(
    std::same_as<serialized_dependencies::limited_resource_indices, std::index_sequence<0, 1>>);
  static_assert(
    std::same_as<serialized_dependencies::unlimited_resource_indices, std::index_sequence<>>);
  static_assert(not resource_dependencies<unlimited_resource_type>::has_limited_resources);
  static_assert(not resource_dependencies<>::has_limited_resources);

  static_assert(pooled_dependencies::has_limited_resources);
  static_assert(std::same_as<pooled_dependencies::limited_resources,
                             boost::mp11::mp_list<pooled_token_resource>>);
  static_assert(
    std::same_as<pooled_dependencies::limited_resource_indices, std::index_sequence<0>>);
  static_assert(std::same_as<internal::resource_access_type_t<pooled_token_resource>, int*>);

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

TEST_CASE("registering a pointer resource with the graph", "[graph][resource]")
{
  auto g = framework_graph::with_default_driver("test");
  g.add_serialized_resource<pointer_resource>();

  g.provide(
     "number_maker", [](data_cell_index const&) { return 42; }, concurrency::unlimited)
    .output_product("number_maker", "", "job");

  auto counter = thread_counter::counter_type{};
  // Catch2 assertions are not thread-safe, so each observer records its
  // observation and the expectations are checked after the graph completes.
  std::atomic<unsigned int> expected_numbers_seen{};
  auto verify_number = [&counter, &expected_numbers_seen](int const num, pointer_resource const*) {
    // Both observers share one resource token and must not run concurrently.
    thread_counter const throw_if_more_than_one_thread{counter};
    if (num == 42) {
      ++expected_numbers_seen;
    }
    spin_for(1ms);
  };

  product_selector const number_selector{.creator = "number_maker", .layer = "job"};
  g.observe("verify1", verify_number, concurrency::unlimited)
    .input_family(number_selector, resource<pointer_resource>{});
  g.observe("verify2", verify_number, concurrency::unlimited)
    .input_family(number_selector, resource<pointer_resource>{});

  g.execute();

  CHECK(g.execution_count("verify1") == 1);
  CHECK(g.execution_count("verify2") == 1);
  // One observation per observer, each of the expected number.
  CHECK(expected_numbers_seen == 2u);
}

TEST_CASE("resource catalog", "[resource]")
{
  resource_catalog catalog;

  SECTION("registered resources can be looked up")
  {
    catalog.add_serialized<catch2_resource>();
    CHECK_NOTHROW(catalog.limiter_for<catch2_resource>());
  }

  SECTION("unlimited resources provide read-only access")
  {
    catalog.add_unlimited<unlimited_resource_type>(42);
    auto const resource = catalog.access_for<unlimited_resource_type>();
    STATIC_CHECK(
      std::same_as<decltype(resource), gsl::not_null<unlimited_resource_type const*> const>);
    CHECK(resource->value == 42);
  }

  SECTION("serialized resources can provide a value")
  {
    catalog.add_serialized<value_token_resource>(42);
    CHECK_NOTHROW(catalog.limiter_for<value_token_resource>());
  }

  SECTION("pooled resources materialize a temporary token range once")
  {
    int calls{};
    catalog.add_pooled<counting_pooled_resource>(calls, std::vector{11, 29, 47});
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
    int calls{};
    CHECK_THROWS_WITH(catalog.add_pooled<counting_pooled_resource>(calls, std::vector<int>{}),
                      Catch::Matchers::ContainsSubstring("counting_pooled_resource") &&
                        Catch::Matchers::ContainsSubstring("empty token pool"));
    CHECK(calls == 1);
    CHECK_THROWS_WITH(catalog.limiter_for<counting_pooled_resource>(),
                      Catch::Matchers::ContainsSubstring("has not been registered"));
  }

  SECTION("duplicate pooled registrations throw without constructing another resource")
  {
    int calls{};
    catalog.add_pooled<counting_pooled_resource>(calls, std::vector{11});
    CHECK_THROWS_WITH(catalog.add_pooled<counting_pooled_resource>(calls, std::vector{29}),
                      Catch::Matchers::ContainsSubstring("has already been registered"));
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
    CHECK_THROWS_WITH(catalog.limiter_for<catch2_resource>(),
                      Catch::Matchers::ContainsSubstring("Resource of type '") &&
                        Catch::Matchers::ContainsSubstring("' has not been registered"));
    CHECK_THROWS_WITH(catalog.access_for<unlimited_resource_type>(),
                      Catch::Matchers::ContainsSubstring("Resource of type '") &&
                        Catch::Matchers::ContainsSubstring("' has not been registered"));
    CHECK_THROWS_WITH(catalog.limiter_for<pooled_token_resource>(),
                      Catch::Matchers::ContainsSubstring("Resource of type '") &&
                        Catch::Matchers::ContainsSubstring("' has not been registered"));
  }
}
