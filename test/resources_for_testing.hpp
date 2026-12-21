#ifndef TEST_RESOURCES_FOR_TESTING_HPP
#define TEST_RESOURCES_FOR_TESTING_HPP

#include <array>
#include <ranges>
#include <vector>

namespace phlex::test {
  struct unlimited_test_resource {};

  struct pointer_token_resource {
    using token_type = pointer_token_resource const*;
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

  struct integer_unlimited_resource {
    explicit integer_unlimited_resource(int v) : value{v} {}

    int value;
  };

  struct marker_value_token_resource {
    using token_type = marker_value_token_resource;
  };

  struct pooled_token_resource {
    static auto tokens() { return std::array<int*, 1>{}; }
  };

  struct pooled_resource_type {
    static std::vector<int> tokens() { return {42, 84}; }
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

  struct prvalue_pooled_objects_resource {
    static auto tokens() { return std::views::iota(11) | std::views::take(2); }
  };
}

#endif // TEST_RESOURCES_FOR_TESTING_HPP
