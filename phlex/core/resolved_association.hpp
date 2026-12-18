#ifndef PHLEX_CORE_RESOLVED_ASSOCIATION_HPP
#define PHLEX_CORE_RESOLVED_ASSOCIATION_HPP

// Pre-resolved association views handed to algorithms.
//
// An algorithm that consumes an association declares a parameter of type
// resolved_association<L, R, D> const&.  Before dispatch the framework resolves every token in
// the association product against the products declared in the consumer's registration (the
// *target scope*) and materializes pointers to the referenced elements.  The algorithm then
// navigates with plain indices and references; no token, store, or resolve() call appears in
// algorithm code.

#include "phlex/model/association.hpp"
#include "phlex/model/handle.hpp"
#include "phlex/model/reference_token.hpp"

#include <gsl/pointers>

#include <cstddef>
#include <cstdint>
#include <span>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace phlex::experimental {

  enum class association_side { left, right };

  template <typename L, typename R, typename D = void>
  class resolved_association {
  public:
    using association_type = association<L, R, D>;
    using payload_type = association_type::payload_type;
    static constexpr bool has_payload = association_type::has_payload;
    static constexpr std::size_t number_ports = 3;

    struct resolved_row {
      element_token left_token;
      element_token right_token;
      gsl::not_null<L const*> left;
      gsl::not_null<R const*> right;
      gsl::not_null<payload_type const*> data;
    };

    explicit resolved_association(gsl::not_null<association_type const*> source) : source_{source}
    {
    }

    void add(resolved_row row)
    {
      rows_.push_back(std::move(row));
      auto const idx = rows_.size() - 1;
      by_left_[rows_.back().left_token].push_back(idx);
      by_right_[rows_.back().right_token].push_back(idx);
    }

    std::size_t size() const noexcept { return rows_.size(); }
    bool empty() const noexcept { return rows_.empty(); }
    std::span<resolved_row const> rows() const noexcept { return rows_; }
    auto begin() const noexcept { return rows_.begin(); }
    auto end() const noexcept { return rows_.end(); }
    association_type const& source() const noexcept { return *source_; }

    // All right elements associated with the token 'left'.
    std::vector<R const*> rights_of(element_token const& left) const
    {
      return gather<R>(by_left_, left, [](resolved_row const& r) -> R const* { return r.right; });
    }

    // All left elements associated with the token 'right'.
    std::vector<L const*> lefts_of(element_token const& right) const
    {
      return gather<L>(by_right_, right, [](resolved_row const& r) -> L const* { return r.left; });
    }

    // Navigation from a collection handle plus index (the art FindManyP::at idiom).  These are
    // lookups, not stored references, so an index with no rows yields an empty result instead
    // of the range error that minting reports.
    template <typename LeftProduct>
    std::vector<R const*> rights_of(handle<LeftProduct> const& left_collection,
                                    std::uint64_t index) const
    {
      return rights_of(detail::element_token_for(left_collection, index));
    }

    template <typename RightProduct>
    std::vector<L const*> lefts_of(handle<RightProduct> const& right_collection,
                                   std::uint64_t index) const
    {
      return lefts_of(detail::element_token_for(right_collection, index));
    }

  private:
    template <typename T, typename Map, typename Projection>
    std::vector<T const*> gather(Map const& map, element_token const& key, Projection proj) const
    {
      std::vector<T const*> result;
      if (auto it = map.find(key); it != map.end()) {
        result.reserve(it->second.size());
        for (auto const idx : it->second) {
          result.push_back(proj(rows_[idx]));
        }
      }
      return result;
    }

    gsl::not_null<association_type const*> source_;
    std::vector<resolved_row> rows_;
    std::unordered_map<element_token, std::vector<std::size_t>> by_left_;
    std::unordered_map<element_token, std::vector<std::size_t>> by_right_;
  };

  // The other endpoint remains an identity, never a nullable pointer.
  template <typename L, typename R, association_side Side, typename D = void>
  class resolved_association_side {
  public:
    using association_type = association<L, R, D>;
    using target_type = std::conditional_t<Side == association_side::left, L, R>;
    using payload_type = association_type::payload_type;
    static constexpr bool has_payload = association_type::has_payload;
    static constexpr std::size_t number_ports = 2;

    struct resolved_row {
      element_token left_token;
      element_token right_token;
      gsl::not_null<target_type const*> target;
      gsl::not_null<payload_type const*> data;
    };

    explicit resolved_association_side(gsl::not_null<association_type const*> source) :
      source_{source}
    {
      rows_.reserve(source->size());
    }

    void add(resolved_row row) { rows_.push_back(std::move(row)); }
    std::size_t size() const noexcept { return rows_.size(); }
    bool empty() const noexcept { return rows_.empty(); }
    std::span<resolved_row const> rows() const noexcept { return rows_; }
    auto begin() const noexcept { return rows_.begin(); }
    auto end() const noexcept { return rows_.end(); }
    association_type const& source() const noexcept { return *source_; }

  private:
    gsl::not_null<association_type const*> source_;
    std::vector<resolved_row> rows_;
  };

  template <typename T>
  struct is_resolved_association : std::false_type {};
  template <typename L, typename R, typename D>
  struct is_resolved_association<resolved_association<L, R, D>> : std::true_type {};
  template <typename L, typename R, association_side Side, typename D>
  struct is_resolved_association<resolved_association_side<L, R, Side, D>> : std::true_type {};

  template <typename T>
  struct contains_resolved_association : is_resolved_association<std::remove_cvref_t<T>> {};
  template <typename... Ts>
  struct contains_resolved_association<std::tuple<Ts...>> :
    std::bool_constant<(contains_resolved_association<std::remove_cvref_t<Ts>>::value or ...)> {};
  template <typename T>
  struct contains_resolved_association<T*> : contains_resolved_association<T> {};
}

#endif // PHLEX_CORE_RESOLVED_ASSOCIATION_HPP
