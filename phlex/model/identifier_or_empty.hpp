#ifndef PHLEX_MODEL_IDENTIFIER_OR_EMPTY_HPP
#define PHLEX_MODEL_IDENTIFIER_OR_EMPTY_HPP

// IWYU pragma: private, include "phlex/experimental/product_specification.hpp"

#include "phlex/export/model.hpp"
#include "phlex/model/identifier.hpp"

#include <compare>
#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace phlex::experimental {
  /// The explicit representation of a meaningful empty textual value (for example, an empty
  /// product suffix). It is distinct from an omitted value (`std::nullopt` in a selector) and
  /// from any named `identifier`.
  struct empty_string {
    constexpr bool operator==(empty_string const&) const noexcept = default;
    constexpr std::strong_ordering operator<=>(empty_string const&) const noexcept = default;
  };

  /// A value that is either `empty_string` or a named `identifier`.
  ///
  /// Value states:
  /// - empty: holds `empty_string`; `text()` and formatting produce `""`.
  /// - named: holds an `identifier`; `text()` and formatting produce the identifier's text.
  ///
  /// Value semantics:
  /// - Equality holds only between two empty values or two named values with equal text.
  ///   An empty value never equals a named value.
  /// - Ordering places every empty value before every named value; named values are ordered by
  ///   `identifier`'s ordering.
  /// - Hashing gives all empty values the same hash, and named values the hash of their
  ///   identifier.
  ///
  /// The default constructor produces the empty state.
  ///
  /// The lasting textual construction policy mirrors `identifier`: C strings convert implicitly,
  /// while `std::string` and `std::string_view` require explicit construction. Empty text produces
  /// `empty_string`; non-empty text is validated as an `identifier`.
  /// C strings must be non-null and null-terminated; only text before the first NUL is consumed.
  /// Length-bearing inputs retain their full length and are never routed through a C-string boundary.
  class PHLEX_EXPORT_MODEL identifier_or_empty {
  public:
    identifier_or_empty() noexcept = default;

    // NOLINTNEXTLINE(google-explicit-constructor) - Implicit conversion is intentional
    identifier_or_empty(empty_string) noexcept : value_{empty_string{}} {}

    // Not noexcept: copying an identifier copies its string, which may allocate and throw.
    // NOLINTNEXTLINE(google-explicit-constructor) - Implicit conversion is intentional
    identifier_or_empty(identifier const& id) : value_{id} {}

    // noexcept: moving an identifier is itself noexcept and never allocates.
    // NOLINTNEXTLINE(google-explicit-constructor) - Implicit conversion is intentional
    identifier_or_empty(identifier&& id) noexcept : value_{std::move(id)} {}

    explicit identifier_or_empty(std::string_view str)
    {
      if (!str.empty()) {
        value_.emplace<identifier>(str);
      }
    }

    explicit identifier_or_empty(std::string const& str) :
      identifier_or_empty(std::string_view{str})
    {
    }

    // NOLINTNEXTLINE(google-explicit-constructor) - Implicit conversion is intentional
    identifier_or_empty(char const* lit) : identifier_or_empty(std::string_view{lit}) {}

    /// True when this value holds `empty_string`.
    bool empty() const noexcept { return std::holds_alternative<empty_string>(value_); }

    /// Textual view of the value: `""` for the empty state, the identifier's text otherwise.
    std::string_view text() const noexcept
    {
      if (auto const* id = std::get_if<identifier>(&value_)) {
        return std::string_view(*id);
      }
      return {};
    }

    /// The named identifier, or nullptr when this value is empty.
    identifier const* named() const noexcept { return std::get_if<identifier>(&value_); }

    /// Hash of the value; all empty values share the hash `0`.
    std::size_t hash() const noexcept
    {
      if (auto const* id = std::get_if<identifier>(&value_)) {
        return id->hash();
      }
      return 0;
    }

    bool operator==(identifier_or_empty const& rhs) const noexcept { return value_ == rhs.value_; }

    std::strong_ordering operator<=>(identifier_or_empty const& rhs) const noexcept
    {
      if (value_.index() != rhs.value_.index()) {
        return value_.index() <=> rhs.value_.index();
      }
      if (auto const* id = std::get_if<identifier>(&value_)) {
        return *id <=> std::get<identifier>(rhs.value_);
      }
      return std::strong_ordering::equal;
    }

  private:
    // Index 0 is the empty state, so empty values order before named values.
    std::variant<empty_string, identifier> value_{empty_string{}};
  };

  inline std::string_view format_as(empty_string) { return {}; }
  inline std::string_view format_as(identifier_or_empty const& value) { return value.text(); }
  inline std::size_t hash_value(identifier_or_empty const& value) { return value.hash(); }
}

template <>
struct std::hash<phlex::experimental::identifier_or_empty> {
  std::size_t operator()(phlex::experimental::identifier_or_empty const& value) const noexcept
  {
    return value.hash();
  }
};

#endif // PHLEX_MODEL_IDENTIFIER_OR_EMPTY_HPP
