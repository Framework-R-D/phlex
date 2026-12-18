#ifndef PHLEX_MODEL_ASSOCIATION_COLUMNS_HPP
#define PHLEX_MODEL_ASSOCIATION_COLUMNS_HPP

// The part of an association that does not depend on the types it relates.
//
// An association is stored as columns: for each side, the distinct products its references
// point into and one element index per pair; and one payload value per pair.  An output
// module receives a product as an address and a type, so it reaches these columns through
// the non-template association_columns interface instead of through association<L, R, D>.

#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/reference_token.hpp"
#include "phlex/phlex_model_export.hpp"

#include <gsl/pointers>

#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <typeinfo>
#include <utility>
#include <variant>
#include <vector>

namespace phlex::experimental {

  // The product that references on one side point into.
  struct PHLEX_MODEL_EXPORT bound_target {
    cell_coordinate cell;
    product_locator product;
    std::optional<reference_guard> guard{};
    bool operator==(bound_target const&) const = default;
  };

  // Stands in for a bound_target until the framework knows the identity of the minting
  // algorithm's own output.
  struct PHLEX_MODEL_EXPORT local_target {
    std::optional<std::size_t> slot;
    bool operator==(local_target const&) const = default;
  };

  using reference_target = std::variant<bound_target, local_target>;

  // One side of an association: a target and an element index for every pair.  Targets are
  // stored once each, because the pairs of a typical association share one or two of them.
  class PHLEX_MODEL_EXPORT reference_column {
  public:
    // ROOT's portable 64-bit unsigned type; std::uint64_t is a different type on Linux.
    using element_index = unsigned long long;

    // The element index recorded for a whole-product reference.
    static constexpr element_index no_element = std::numeric_limits<element_index>::max();

    reference_column() = default;
    // A column whose references all point into 'target'.
    reference_column(bound_target target, std::vector<element_index> elements);

    void push_back(element_token const& token, std::optional<reference_guard> const& guard = {});
    void push_back(local_reference const& local);
    void pop_back();

    std::size_t size() const noexcept { return elements_.size(); }
    bool is_local(std::size_t row) const
    {
      return std::holds_alternative<local_target>(targets_[target_of_[row]]);
    }
    bool fully_bound() const noexcept;

    // The reference in 'row'.  Each requires the matching answer from is_local(row).
    element_token token(std::size_t row) const;
    std::optional<reference_guard> const& guard(std::size_t row) const;
    local_reference local(std::size_t row) const;

    std::vector<reference_target> const& targets() const noexcept { return targets_; }
    std::vector<std::size_t> const& target_of() const noexcept { return target_of_; }
    std::vector<element_index> const& elements() const noexcept { return elements_; }

    // Replaces each local reference with the bound reference returned by 'bind'.
    template <typename Bind>
    void bind_local(Bind&& bind)
    {
      bool rebound = false;
      for (std::size_t row = 0; row != size(); ++row) {
        if (is_local(row)) {
          assign(row, bind(local(row)));
          rebound = true;
        }
      }
      if (rebound) {
        drop_unused_targets();
      }
    }

  private:
    std::size_t intern(reference_target target);
    void assign(std::size_t row, element_token const& token);
    void assign(std::size_t row, guarded_reference bound);
    void drop_unused_targets();

    std::vector<reference_target> targets_;
    std::vector<std::size_t> target_of_;
    std::vector<element_index> elements_;
  };

  class PHLEX_MODEL_EXPORT association_columns {
  public:
    // A payload column whose element type is known only to the association that owns it.
    struct erased_column {
      void const* address{nullptr};
      std::type_info const* type{nullptr};
    };

    association_columns(association_columns const&) = default;
    association_columns(association_columns&&) = default;
    association_columns& operator=(association_columns const&) = default;
    association_columns& operator=(association_columns&&) = default;
    virtual ~association_columns() = default;

    reference_column const& left_column() const noexcept { return left_; }
    reference_column const& right_column() const noexcept { return right_; }

    // The std::vector<D> of payload values, or null members when there is no payload.
    virtual erased_column payload_column() const noexcept = 0;

    std::size_t size() const noexcept { return left_.size(); }
    bool empty() const noexcept { return size() == 0; }

    // True when every reference has been bound to a concrete token; a persisted association
    // must satisfy this.
    bool fully_bound() const noexcept { return left_.fully_bound() and right_.fully_bound(); }

    // Binds all local references.  'bind_left'/'bind_right' are invoked with the
    // local_reference and return the token and optional guard to substitute.  Used by the
    // framework after the producing algorithm returns.
    template <typename BindL, typename BindR>
    void bind_local(BindL&& bind_left, BindR&& bind_right)
    {
      left_.bind_local(std::forward<BindL>(bind_left));
      right_.bind_local(std::forward<BindR>(bind_right));
    }

  protected:
    association_columns() = default;

    // Replaces the reference columns with what a file holds: the target description and the
    // index columns that layout_for_writing() produced.  Throws std::runtime_error, naming
    // 'name', if they do not describe an association; the columns are then unchanged.
    void restore(std::vector<std::string> const& targets,
                 std::vector<reference_column::element_index> left,
                 std::vector<reference_column::element_index> right,
                 std::string_view name);

    template <typename L, typename R>
    void append(ref<L> const& left, ref<R> const& right)
    {
      push(left_, left);
      try {
        push(right_, right);
      } catch (...) {
        // Keeps both sides the same length when the right reference is rejected.
        left_.pop_back();
        throw;
      }
    }

  private:
    template <typename T>
    static void push(reference_column& column, ref<T> const& reference)
    {
      if (reference.is_bound()) {
        column.push_back(reference.token(), reference.guard());
      } else {
        column.push_back(reference.local_target());
      }
    }

    reference_column left_;
    reference_column right_;
  };

  // What a file holds for one association.
  //
  // 'targets' starts with the layout version.  A non-empty association then describes its
  // left target and its right target with six strings each: creator, suffix, stage,
  // data cell, producing job and collection size.  The index and payload columns are
  // borrowed from the association, which must outlive this object.
  struct PHLEX_MODEL_EXPORT association_layout {
    static constexpr std::string_view version{"phlex-association/2"};
    static constexpr std::size_t strings_per_target{6};

    std::vector<std::string> targets;
    gsl::not_null<std::vector<reference_column::element_index> const*> left;
    gsl::not_null<std::vector<reference_column::element_index> const*> right;
    association_columns::erased_column payload;
  };

  // Describes 'columns', a product named 'name' in 'cell', for writing.  Throws
  // std::runtime_error if the association cannot be represented: it has an unbound local
  // reference or a whole-product reference, a side points into more than one product, or a
  // target is outside 'cell' and its ancestors.
  PHLEX_MODEL_EXPORT association_layout layout_for_writing(association_columns const& columns,
                                                           data_cell_index const& cell,
                                                           std::string_view name);
}

#endif // PHLEX_MODEL_ASSOCIATION_COLUMNS_HPP
