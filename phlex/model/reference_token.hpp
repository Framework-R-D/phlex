#ifndef PHLEX_MODEL_REFERENCE_TOKEN_HPP
#define PHLEX_MODEL_REFERENCE_TOKEN_HPP

// Persistent references as seen by algorithm authors.
//
// A persistent reference identifies a data product, or one element of a collection product,
// by the triple <cell_coordinate, product_locator, element?>.  The framework resolves every
// declared reference input before an algorithm is dispatched, so algorithm code never
// resolves anything.  Algorithms only *mint* references when they produce associations, and
// they do so either from a handle (for products they received) or from an index into their
// own return value (for products they are about to produce).

#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/handle.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/phlex_model_export.hpp"

#include <compare>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace phlex::experimental {

  // Persistable identification of a data cell: the layer name and cell number at each level
  // below the job.  data_cell_index is the in-memory, shared form; this is what is written.
  class PHLEX_MODEL_EXPORT cell_coordinate {
  public:
    cell_coordinate() = default;
    explicit cell_coordinate(data_cell_index const& index);

    // The inverse of to_string().  Throws std::invalid_argument for any other text.
    static cell_coordinate parse(std::string_view text);

    std::vector<identifier> const& layers() const noexcept { return layers_; }
    std::vector<std::size_t> const& numbers() const noexcept { return numbers_; }
    std::size_t depth() const noexcept { return layers_.size(); }
    bool is_job() const noexcept { return layers_.empty(); }
    identifier const& layer_name() const;

    bool matches(data_cell_index const& index) const;
    // True if this coordinate denotes 'index' or one of its ancestors.
    bool is_ancestor_or_self_of(data_cell_index const& index) const;

    std::string to_string() const;
    bool operator==(cell_coordinate const&) const = default;
    std::strong_ordering operator<=>(cell_coordinate const&) const = default;

  private:
    std::vector<identifier> layers_;
    std::vector<std::size_t> numbers_;
  };

  // Persistable identification of a product independent of its storage location.  The stage
  // is part of the locator because the same creator/suffix may exist in several stages.
  struct PHLEX_MODEL_EXPORT product_locator {
    node_name creator;
    suffix_t suffix;
    identifier stage;

    static product_locator from(product_specification const& spec, identifier const& stage);
    std::string to_string() const;
    bool operator==(product_locator const&) const = default;
    std::strong_ordering operator<=>(product_locator const&) const = default;
  };

  // The persistable identity of a referenced product or element.  'element' is empty for a
  // whole-product reference.  A token carries no C++ type; typing is recovered from the
  // association product that stores it and from the consumer's registration.
  struct PHLEX_MODEL_EXPORT element_token {
    cell_coordinate cell;
    product_locator product;
    std::optional<std::uint64_t> element;

    bool is_whole_product() const noexcept { return not element.has_value(); }
    std::string to_string() const;
    bool operator==(element_token const&) const = default;
    std::strong_ordering operator<=>(element_token const&) const = default;
  };

  PHLEX_MODEL_EXPORT std::size_t hash_value(cell_coordinate const& c);
  PHLEX_MODEL_EXPORT std::size_t hash_value(product_locator const& p);
  PHLEX_MODEL_EXPORT std::size_t hash_value(element_token const& t);

  // A reference into one of the minting algorithm's own output products, identified by the
  // position of that product in the algorithm's return tuple.  An unset slot means "the
  // unique output product whose element type matches"; the framework reports an error when
  // that is ambiguous.
  struct reference_guard {
    std::string origin;
    std::uint64_t size;
    bool operator==(reference_guard const&) const = default;
  };

  struct guarded_reference {
    element_token token;
    std::optional<reference_guard> guard;
  };

  struct PHLEX_MODEL_EXPORT local_reference {
    std::optional<std::size_t> slot;
    std::optional<std::uint64_t> element;
    bool operator==(local_reference const&) const = default;
  };

  namespace detail {
    template <typename H>
    product_locator locator_from(H const& h)
    {
      auto const [plugin, algorithm] = h.creator();
      std::optional<identifier> plugin_opt;
      if (not plugin.empty()) {
        plugin_opt = identifier{plugin};
      }
      return {node_name{std::move(plugin_opt), identifier{algorithm}},
              suffix_t{h.suffix()},
              identifier{h.stage()}};
    }

    template <typename H>
    element_token element_token_for(H const& h, std::uint64_t index)
    {
      return {cell_coordinate{h.data_cell_index()}, locator_from(h), index};
    }

    // Out of line so that message formatting stays out of this header.
    [[noreturn]] PHLEX_MODEL_EXPORT void throw_element_out_of_range(element_token const& token,
                                                                    std::size_t size);
  }

  // The reference type algorithms place in associations.  A ref is either *bound* (it holds
  // a complete element_token) or *local* (it names an output of the current algorithm and is
  // bound by the framework after the algorithm returns).  T is the referenced type: the
  // element type for element references and the product type for whole-product references.
  template <typename T>
  class ref {
  public:
    using value_type = T;
    static_assert(std::same_as<T, std::remove_cvref_t<T>>,
                  "ref<T> requires an unqualified, non-reference type.");

    // Mint from a handle to a collection: element reference.
    template <typename Collection>
      requires std::same_as<std::remove_cvref_t<typename Collection::value_type>, T>
    static ref element_of(handle<Collection> const& h, std::uint64_t index)
    {
      // Checked here because the collection may already be released when the reference is
      // written or followed.
      auto token = detail::element_token_for(h, index);
      auto const size = std::ranges::size(*h);
      if (index >= size) {
        detail::throw_element_out_of_range(token, size);
      }
      if (not h.origin().empty()) {
        return forward(std::move(token), reference_guard{std::string{h.origin()}, size});
      }
      return ref{std::move(token)};
    }

    // Mint from a handle: whole-product reference.
    static ref whole_product(handle<T> const& h)
    {
      return ref{
        element_token{cell_coordinate{h.data_cell_index()}, detail::locator_from(h), std::nullopt}};
    }

    // Reference element 'index' of one of the current algorithm's output products.
    static ref local(std::uint64_t index, std::optional<std::size_t> slot = std::nullopt)
    {
      return ref{local_reference{slot, index}};
    }

    // Reference one of the current algorithm's output products as a whole.
    static ref local_product(std::optional<std::size_t> slot = std::nullopt)
    {
      return ref{local_reference{slot, std::nullopt}};
    }

    // Forward a token with its original guard when one is available. A bare token has no
    // provenance and cannot be written as a guarded endpoint.
    static ref forward(element_token token, std::optional<reference_guard> guard = {})
    {
      return ref{std::move(token), std::move(guard)};
    }

    bool is_bound() const noexcept { return std::holds_alternative<element_token>(state_); }
    bool is_local() const noexcept { return not is_bound(); }

    element_token const& token() const& { return std::get<element_token>(state_); }
    std::optional<reference_guard> const& guard() const& noexcept { return guard_; }
    std::optional<reference_guard> guard() && noexcept { return std::move(guard_); }
    local_reference const& local_target() const& { return std::get<local_reference>(state_); }

    // An association assembles its rows on request, so the reference in a row is often a
    // temporary.  A temporary gives up its contents by value; a reference would dangle.
    element_token token() && { return std::get<element_token>(std::move(state_)); }
    local_reference local_target() && { return std::get<local_reference>(std::move(state_)); }

    // Invoked by the framework once the identity of the output product is known.
    void bind(cell_coordinate cell, product_locator product)
    {
      auto const& local = std::get<local_reference>(state_);
      state_ = element_token{std::move(cell), std::move(product), local.element};
    }

    bool operator==(ref const&) const = default;

  private:
    explicit ref(element_token t, std::optional<reference_guard> guard = {}) :
      state_{std::move(t)}, guard_{std::move(guard)}
    {
    }
    explicit ref(local_reference l) : state_{std::move(l)} {}

    std::variant<element_token, local_reference> state_;
    std::optional<reference_guard> guard_;
  };

  // Minting functions: the only reference-related framework calls an algorithm author
  // writes.
  template <typename Collection>
  auto ref_to(handle<Collection> const& h, std::uint64_t index)
  {
    using element_t = std::remove_cvref_t<typename Collection::value_type>;
    return ref<element_t>::element_of(h, index);
  }

  template <typename T>
  auto ref_to(handle<T> const& h)
  {
    return ref<T>::whole_product(h);
  }

  template <typename T>
  auto local(std::uint64_t index, std::optional<std::size_t> slot = std::nullopt)
  {
    return ref<T>::local(index, slot);
  }

  template <typename T>
  auto local_product(std::optional<std::size_t> slot = std::nullopt)
  {
    return ref<T>::local_product(slot);
  }

  template <typename T>
  struct is_ref : std::false_type {};
  template <typename T>
  struct is_ref<ref<T>> : std::true_type {};
}

template <>
struct std::hash<phlex::experimental::element_token> {
  std::size_t operator()(phlex::experimental::element_token const& t) const noexcept
  {
    return phlex::experimental::hash_value(t);
  }
};

#endif // PHLEX_MODEL_REFERENCE_TOKEN_HPP
