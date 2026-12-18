#ifndef PHLEX_MODEL_TYPE_ID_HPP
#define PHLEX_MODEL_TYPE_ID_HPP

#include "phlex/metaprogramming/type_deduction.hpp"
#include "phlex/model/fwd.hpp"

#include <boost/container_hash/hash.hpp>
#include <boost/core/demangle.hpp>
#include <boost/hash2/hash_append.hpp>
#include <boost/pfr/core.hpp>
#include <fmt/format.h>
#include <fmt/ranges.h>

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeindex>
#include <vector>

namespace phlex::experimental {
  class type_id;

  template <typename T>
  constexpr type_id make_type_id();

  std::size_t hash_value(type_id const& id);
}

namespace phlex::detail {
  using type_ids = std::vector<experimental::type_id>;

  template <typename T>
  type_ids make_type_ids();

  template <typename F>
  type_ids make_output_type_ids();

}

// This is a type_id class to store the "product concept"
// Using our own class means we can treat, for example, all "List"s the same
namespace phlex::experimental {
  class type_id {
  public:
    // Least significant nibble will store the fundamental type
    enum class builtin : unsigned char {
      void_v = 0, // For completeness
      bool_v = 1,
      char_v = 2,
      int_v = 3,
      short_v = 4,
      long_v = 5,
      long_long_v = 6,
      float_v = 7,
      double_v = 8,
      long_double_v = 9
    };

    constexpr bool valid() const { return not(id_ == 0xFF); }

    constexpr bool is_unsigned() const { return valid() && (id_ & 0x10); }

    constexpr bool is_list() const { return valid() && (id_ & 0x20); }

    constexpr bool has_children() const { return valid() && (id_ & 0x40); }

    constexpr bool is_association() const { return valid() && (id_ & 0x80); }

    constexpr builtin fundamental() const { return static_cast<builtin>(id_ & 0x0F); }

    template <class Provider, class Hash, class Flavor>
    friend constexpr void tag_invoke(boost::hash2::hash_append_tag const&,
                                     Provider const&,
                                     Hash& h,
                                     Flavor const& f,
                                     type_id const* v)
    {
      boost::hash2::hash_append(h, f, v->id_);
      if (v->has_children()) {
        boost::hash2::hash_append(h, f, v->children_);
      }
    }

    constexpr std::strong_ordering operator<=>(type_id const& rhs) const
    {
      // This ordering is arbitrary but defined
      std::strong_ordering cmp_ids = id_ <=> rhs.id_;
      if (cmp_ids == std::strong_ordering::equal) {
        if (!this->has_children()) {
          return std::strong_ordering::equal;
        }
        return children_ <=> rhs.children_;
      }
      return cmp_ids;
    }

    constexpr bool operator==(type_id const& rhs) const
    {
      return (*this <=> rhs) == std::strong_ordering::equal;
    };

    bool exact_compare(type_id const& rhs) const { return *exact_ == *(rhs.exact_); }

    // An unsupported class type has no concept, so it is not valid(), but its exact type is
    // still known.  A type_id that was never set has neither.
    bool has_exact_type() const noexcept { return exact_ != nullptr; }

    std::type_index exact_type() const { return std::type_index{*exact_}; }

    std::string exact_name() const { return boost::core::demangle(exact_->name()); }

    template <typename T>
    friend constexpr type_id make_type_id();
    friend std::size_t hash_value(type_id const& id);
    friend struct fmt::formatter<type_id>;
    friend struct std::hash<type_id>;

  private:
    unsigned char id_ = 0xFF;
    std::type_info const* exact_{}; // Lifetime of type_info is defined to last until end of program

    // This is used only if the product type is a struct
    std::vector<type_id> children_;
  };
}

namespace phlex::detail::internal {
  template <typename T>
  consteval unsigned char make_type_id_helper_integral()
  {
    // Special case plain `char` in case it's unsigned
    if constexpr (std::is_same_v<char, T>) {
      return static_cast<unsigned char>(experimental::type_id::builtin::char_v);
    }

    unsigned char id = 0;
    // The following are integral types so we also need to get their signedness
    if constexpr (std::is_unsigned_v<T>) {
      id = 0x10;
    } else {
      id = 0x0;
    }
    using signed_t = std::make_signed_t<T>;

    if constexpr (std::is_same_v<signed char, signed_t>) {
      // We're choosing to treat signed char and char identically
      return id | static_cast<unsigned char>(experimental::type_id::builtin::char_v);
    } else if constexpr (std::is_same_v<int, signed_t>) {
      // ints are generally either long or long long, depending on implementation
      // Treating them separately here to reduce confusion
      id |= static_cast<unsigned char>(experimental::type_id::builtin::int_v);
      return id;
    } else if constexpr (std::is_same_v<short, signed_t>) {
      id |= static_cast<unsigned char>(experimental::type_id::builtin::short_v);
      return id;
    } else if constexpr (std::is_same_v<long, signed_t>) {
      id |= static_cast<unsigned char>(experimental::type_id::builtin::long_v);
      return id;
    } else if constexpr (std::is_same_v<long long, signed_t>) {
      id |= static_cast<unsigned char>(experimental::type_id::builtin::long_long_v);
      return id;
    } else {
      // If we got here, something went wrong
      // This condition is always false, but makes the error message more useful
      static_assert(std::is_same_v<T, void>, "Taking type_id of an unsupported fundamental type");
    }
  }

  template <typename T>
  consteval unsigned char make_type_id_helper_fundamental()
  {
    if constexpr (std::is_same_v<void, T>) {
      return static_cast<unsigned char>(experimental::type_id::builtin::void_v);
    } else if constexpr (std::is_same_v<bool, T>) {
      return static_cast<unsigned char>(experimental::type_id::builtin::bool_v);
    } else if constexpr (std::is_same_v<float, T>) {
      return static_cast<unsigned char>(experimental::type_id::builtin::float_v);
    } else if constexpr (std::is_same_v<double, T>) {
      return static_cast<unsigned char>(experimental::type_id::builtin::double_v);
    } else if constexpr (std::is_same_v<long double, T>) {
      return static_cast<unsigned char>(experimental::type_id::builtin::long_double_v);
    } else {
      return make_type_id_helper_integral<T>();
    }
  }

  template <typename T>
  consteval unsigned char make_type_id_helper_enum()
  {
    return make_type_id_helper_fundamental<std::underlying_type_t<T>>();
  }

  template <typename A>
    requires(std::is_aggregate_v<A>)
  class aggregate_to_plain_tuple {
  private:
    template <std::size_t... Is>
    static consteval auto get_tuple(std::index_sequence<Is...>) -> auto
    {
      // Atomics are why we can't just use boost::pfr::structure_to_tuple
      return std::tuple<phlex::detail::remove_atomic_t<
        std::remove_cvref_t<boost::pfr::tuple_element_t<Is, A>>>...>{};
    }

  public:
    using type = decltype(get_tuple(std::make_index_sequence<boost::pfr::tuple_size_v<A>>()));
  };

  template <typename A>
  using aggregate_to_plain_tuple_t = aggregate_to_plain_tuple<A>::type;

  template <typename T>
  struct is_handle : std::false_type {};

  template <typename T>
  struct is_handle<phlex::handle<T>> : std::true_type {};

  template <typename T>
  struct association_children;

  template <typename L, typename R, typename D>
  struct association_children<phlex::experimental::association<L, R, D>> {
    using type = std::tuple<L, R, D>;
  };
}

namespace phlex::experimental {
  template <typename T>
  constexpr type_id make_type_id()
  {
    using namespace phlex::detail::internal;

    // Handle qualifiers describe access, not the underlying product's identity.
    using unqualified = std::remove_cvref_t<T>;
    if constexpr (is_handle<unqualified>::value) {
      return make_type_id<typename unqualified::value_type>();
    }

    type_id result{};
    using basic = phlex::detail::remove_atomic_t<std::remove_cvref_t<std::remove_pointer_t<T>>>;
    if constexpr (std::is_fundamental_v<basic>) {
      result.id_ = make_type_id_helper_fundamental<basic>();
    }

    // enumerations
    else if constexpr (std::is_enum_v<basic>) {
      result.id_ = make_type_id_helper_enum<basic>();
    }

    // builtin arrays
    else if constexpr (std::is_array_v<basic>) {
      result = make_type_id<std::remove_all_extents_t<basic>>();
      result.id_ |= 0x20;
    }

    // classes (both containers and "simple" aggregates)
    else if constexpr (std::is_class_v<basic>) {
      if constexpr (requires { typename association_children<basic>::type; }) {
        result.id_ = 0xC0;
        result.children_ =
          phlex::detail::make_type_ids<typename association_children<basic>::type>();
      } else if constexpr (phlex::detail::contiguous_container<basic>) {
        result = make_type_id<typename basic::value_type>();
        result.id_ |= 0x20;
      } else if constexpr (std::is_aggregate_v<basic>) {
        // This case isn't evaluable at compile time because vector uses operator new
        using child_tuple = aggregate_to_plain_tuple_t<basic>;
        result.id_ = 0x40; // has_children
        result.children_ = phlex::detail::make_type_ids<child_tuple>();
      } else {
        // // If we got here, something went wrong
        // // This condition is always false, but makes the error message more useful
        // static_assert(contiguous_container<basic> || std::is_aggregate_v<basic>,
        //               "Taking type_id of an unsupported class type");
        // TODO
        result.id_ = 0xFF;
      }
    }

    else {
      // If we got here, something went wrong
      // This condition is always false, but makes the error message more useful
      static_assert(false, "Taking type_id of an unsupported type");
    }

    result.exact_ = &typeid(basic);
    return result;
  }
}

namespace phlex::detail {
  namespace internal {
    template <typename T>
    struct tuple_type_ids {
      static type_ids get() { return {phlex::experimental::make_type_id<T>()}; }
    };

    template <typename... Ts>
    struct tuple_type_ids<std::tuple<Ts...>> {
      static type_ids get() { return {phlex::experimental::make_type_id<Ts>()...}; }
    };

    template <typename... Ts>
    struct tuple_type_ids<std::pair<Ts...>> {
      static type_ids get() { return {phlex::experimental::make_type_id<Ts>()...}; }
    };
  }

  template <typename T>
  type_ids make_type_ids()
  {
    return internal::tuple_type_ids<T>::get();
  }

  template <typename F>
  type_ids make_output_type_ids()
  {
    return make_type_ids<phlex::detail::return_type<F>>();
  }
}

namespace phlex::experimental {
  inline std::size_t hash_value(type_id const& id)
  {
    std::size_t hash = std::hash<unsigned char>{}(id.id_);
    if (id.has_children()) {
      boost::hash_combine(hash, id.children_);
    }
    return hash;
  }
}

template <>
struct fmt::formatter<phlex::experimental::type_id> : formatter<std::string> {
  auto format(phlex::experimental::type_id type, format_context& ctx) const
  {
    using namespace std::string_literals;
    using namespace phlex::experimental;
    if (!type.valid()) {
      return fmt::formatter<std::string>::format("INVALID / EMPTY"s, ctx);
    }
    if (type.has_children()) {
      std::string const out = fmt::format(
        "{}STRUCT {{{}}}", type.is_list() ? "LIST " : "", fmt::join(type.children_, ", "));
      return fmt::formatter<std::string>::format(out, ctx);
    }

    // Valid non-aggregate IDs use the contiguous builtin values, starting with void_v = 0.
    // Once we move to C++26, we can use the reflection API to get the name of the type
    // directly instead of hardcoding it as we do here.
    static constexpr std::array<std::string_view, 10> fundamental_names{"void",
                                                                        "bool",
                                                                        "char",
                                                                        "int",
                                                                        "short",
                                                                        "long",
                                                                        "long long",
                                                                        "float",
                                                                        "double",
                                                                        "long double"};
    auto const fundamental = fundamental_names.at(static_cast<std::size_t>(type.fundamental()));
    std::string const out = fmt::format("{}{}{}",
                                        type.is_list() ? "LIST "s : ""s,
                                        type.is_unsigned() ? "unsigned "s : ""s,
                                        fundamental);
    return fmt::formatter<std::string>::format(out, ctx);
  }
};

#endif // PHLEX_MODEL_TYPE_ID_HPP
