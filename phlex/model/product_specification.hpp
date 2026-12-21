#ifndef PHLEX_MODEL_PRODUCT_SPECIFICATION_HPP
#define PHLEX_MODEL_PRODUCT_SPECIFICATION_HPP

// IWYU pragma: private, include "phlex/experimental/product_specification.hpp"

#include "phlex/export/model.hpp"
#include "phlex/model/identifier_or_empty.hpp" // IWYU pragma: export
#include "phlex/model/node_name.hpp"
#include "phlex/model/type_id.hpp"

#include <boost/container_hash/hash.hpp>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace phlex::experimental {
  /// A product suffix is either explicitly empty or a named identifier.
  /// An omitted suffix criterion is represented by `std::nullopt` in a product selector.
  using suffix_t = identifier_or_empty;

  /// Describes a product supplied by an algorithm.
  ///
  /// This source-provider construction API is experimental and may change before it is
  /// promoted to the stable phlex namespace.
  class PHLEX_EXPORT_MODEL product_specification {
  public:
    // There is no default or creator-less construction: every specification names its creator.

    // Text constructors parse the `creator/suffix` form, which must contain the slash. Structural
    // errors throw `std::runtime_error`; an invalid creator or suffix throws
    // `std::invalid_argument`.
    // NOLINTBEGIN(google-explicit-constructor) - Implicit conversion is intentional
    product_specification(char const* name);
    product_specification(std::string const& name);
    product_specification(std::string_view name);
    // NOLINTEND(google-explicit-constructor)
    product_specification(node_name creator, suffix_t suffix, type_id type);

    std::string to_string() const;
    node_name const& creator() const noexcept { return creator_; }
    suffix_t const& suffix() const noexcept { return suffix_; }
    type_id type() const noexcept { return type_id_; }

    /// Sets, replaces, or clears (with a default-constructed `type_id`) the type.
    void set_type(type_id&& type) { type_id_ = std::move(type); }

    auto operator<=>(product_specification const&) const = default;

    friend struct std::hash<product_specification>;

  private:
    node_name creator_;
    experimental::suffix_t suffix_;
    type_id type_id_{};
  };

  using product_specifications = std::vector<product_specification>;

}

namespace phlex::detail {
  PHLEX_EXPORT_MODEL experimental::product_specifications to_product_specifications(
    node_name const& algo_name, std::vector<std::string> output_suffixes, type_ids output_types);
}

template <>
struct std::hash<phlex::experimental::product_specification> {
  std::size_t operator()(phlex::experimental::product_specification const& spec) const noexcept
  {
    std::size_t hash = 0;
    auto const& plugin = spec.creator_.plugin();
    boost::hash_combine(hash, plugin.has_value());
    if (plugin) {
      boost::hash_combine(hash, plugin->hash());
    }
    boost::hash_combine(hash, spec.creator_.algorithm().hash());
    boost::hash_combine(hash, spec.suffix_.hash());
    boost::hash_combine(hash, phlex::experimental::hash_value(spec.type_id_));
    return hash;
  }
};
#endif // PHLEX_MODEL_PRODUCT_SPECIFICATION_HPP
