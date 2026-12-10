#ifndef PHLEX_MODEL_ASSOCIATION_HPP
#define PHLEX_MODEL_ASSOCIATION_HPP

// association<L, R, D>: a persistable data product that records pairs of references between
// elements (or whole products) of type L and type R, optionally carrying a payload D per pair.
//
// The product stores only persistable identity (element_token); it never stores pointers or
// handles.  Consumers do not read an association directly: the framework resolves it before
// dispatch into a resolved_association<L, R, D> view that exposes handles.

#include "phlex/model/reference_token.hpp"

#include <cstddef>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace phlex::experimental {

  template <typename L, typename R, typename D = void>
  class association;

  namespace detail {
    struct no_payload {
      bool operator==(no_payload const&) const = default;
    };

    template <typename D>
    using payload_t = std::conditional_t<std::is_void_v<D>, no_payload, D>;
  }

  template <typename L, typename R, typename D>
  class association {
  public:
    using left_type = L;
    using right_type = R;
    using data_type = D;
    using payload_type = detail::payload_t<D>;
    static constexpr bool has_payload = not std::is_void_v<D>;

    struct row {
      ref<L> left;
      ref<R> right;
      [[no_unique_address]] payload_type data;
      bool operator==(row const&) const = default;
    };

    // Default construction allowed for empty association
    association() = default;

    void add(ref<L> left, ref<R> right)
      requires(not has_payload)
    {
      rows_.push_back({std::move(left), std::move(right), {}});
    }

    void add(ref<L> left, ref<R> right, payload_type data)
      requires has_payload
    {
      rows_.push_back({std::move(left), std::move(right), std::move(data)});
    }

    std::vector<row> const& rows() const noexcept { return rows_; }
    std::vector<row>& rows() noexcept { return rows_; }
    std::size_t size() const noexcept { return rows_.size(); }
    bool empty() const noexcept { return rows_.empty(); }
    auto begin() const noexcept { return rows_.begin(); }
    auto end() const noexcept { return rows_.end(); }

    // True when every reference has been bound to a concrete token; a persisted association
    // must satisfy this.
    bool fully_bound() const noexcept
    {
      for (auto const& r : rows_) {
        if (r.left.is_local() or r.right.is_local()) {
          return false;
        }
      }
      return true;
    }

    // Binds all local references in this association.  'bind_left'/'bind_right' are invoked
    // with the local_reference and must return the element_token to substitute.  Used by the
    // framework after the producing algorithm returns.
    template <typename BindL, typename BindR>
    void bind_local(BindL&& bind_left, BindR&& bind_right)
    {
      for (auto& r : rows_) {
        if (r.left.is_local()) {
          r.left = ref<L>::forward(bind_left(r.left.local_target()));
        }
        if (r.right.is_local()) {
          r.right = ref<R>::forward(bind_right(r.right.local_target()));
        }
      }
    }

  private:
    std::vector<row> rows_;
  };

  template <typename T>
  struct is_association : std::false_type {};
  template <typename L, typename R, typename D>
  struct is_association<association<L, R, D>> : std::true_type {};
}

#endif // PHLEX_MODEL_ASSOCIATION_HPP
