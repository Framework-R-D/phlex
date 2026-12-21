#ifndef PHLEX_MODEL_IDENTIFIER_HPP
#define PHLEX_MODEL_IDENTIFIER_HPP

// IWYU pragma: private, include "phlex/identifier.hpp"

#include "phlex/export/model.hpp"

#include <boost/hash2/hash_append.hpp>
#include <boost/hash2/xxhash.hpp>
#include <boost/json/fwd.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace phlex::detail {
  /// The rule enforced by `valid_identifier`, phrased to follow a subject (for example,
  /// "it" or `algorithm "x"`) in error messages.
  inline constexpr std::string_view identifier_rule{
    "must not be empty and must start with an ASCII letter and contain only ASCII letters, digits, "
    "or underscores"};

  // This implementation does not use std::regex for the validation because
  // std::regex does not support compile-time regular expressions.
  constexpr bool valid_identifier(std::string_view text) noexcept
  {
    auto const letter = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); };
    if (text.empty() || !letter(text.front())) {
      return false;
    }
    return std::ranges::all_of(
      text, [letter](char c) { return letter(c) || (c >= '0' && c <= '9') || c == '_'; });
  }
}

namespace phlex {
  /// If you're comparing to an identifier you know at compile time, you're probably not going to need
  /// to print it.
  class identifier;
  struct PHLEX_EXPORT_MODEL identifier_query {
    std::uint64_t hash;
    // This means an identifier_query can be used as a callable to check if it compares equal to an identifier
    bool operator()(identifier const& id) const noexcept;
  };

  /// A non-empty ASCII name beginning with a letter and containing only letters, digits,
  /// and underscores, together with a precomputed hash.
  /// Moved-from identifiers are only guaranteed to be safely destructible.
  class PHLEX_EXPORT_MODEL identifier {
  public:
    static constexpr std::uint64_t hash_string(std::string_view str)
    {
      // Hash quality is very important here, since comparisons are done using only the hash
      using namespace boost::hash2;
      xxhash_64 h;
      hash_append(h, {}, str);
      return h.result();
    }
    identifier() = delete;
    identifier(identifier const& other) = default;
    identifier(identifier&& other) noexcept = default;

    explicit identifier(std::string_view str);

    // This is here to allow the node API which heretofore stored names as strings to be easily transitioned
    // over to identifiers
    explicit identifier(std::string&& str);

    // char const* calls string_view
    // NOLINTNEXTLINE(google-explicit-constructor) - Implicit conversion is intentional
    identifier(char const* lit) : identifier(std::string_view(lit)) {}

    identifier& operator=(identifier const& rhs) = default;
    identifier& operator=(identifier&& rhs) noexcept = default;

    ~identifier() = default;

    // Conversion to std::string_view
    explicit operator std::string_view() const noexcept;

    bool operator==(identifier const& rhs) const noexcept;
    std::strong_ordering operator<=>(identifier const& rhs) const noexcept;

    std::size_t hash() const noexcept { return hash_; }

    // transitional access to contained string
    std::string const& trans_get_string() const noexcept { return content_; }

    // Comparison operators with _id queries
    friend PHLEX_EXPORT_MODEL bool operator==(identifier const& lhs, identifier_query rhs);
    friend PHLEX_EXPORT_MODEL std::strong_ordering operator<=>(identifier const& lhs,
                                                               identifier_query rhs);
    friend struct std::hash<identifier>;

  private:
    std::string content_;
    std::uint64_t hash_;
  };

  // Identifier UDL
  namespace literals {
    PHLEX_EXPORT_MODEL identifier operator""_id(char const* lit, std::size_t len);
    consteval PHLEX_EXPORT_MODEL identifier_query operator""_idq(char const* lit, std::size_t len)
    {
      if (!detail::valid_identifier(std::string_view(lit, len))) {
        throw "Invalid identifier query";
      }
      return {identifier::hash_string(std::string_view(lit, len))};
    }

  }

  // Really trying to avoid the extra function call here
  inline std::string_view format_as(identifier const& id) { return std::string_view(id); }
  inline std::size_t hash_value(identifier const& id) { return id.hash(); }
}

template <>
struct std::hash<phlex::identifier> {
  std::size_t operator()(phlex::identifier const& id) const noexcept { return id.hash_; }
};

#endif // PHLEX_MODEL_IDENTIFIER_HPP
