#ifndef PHLEX_MODEL_ASSOCIATION_HPP
#define PHLEX_MODEL_ASSOCIATION_HPP

// association<L, R, D>: a persistable data product that records pairs of references between
// elements (or whole products) of type L and type R, optionally carrying a payload D per pair.
//
// The product stores only persistable identity (element_token); it never stores pointers or
// handles.  Consumers do not read an association directly: the framework resolves it before
// dispatch into a resolved_association<L, R, D> view that exposes handles.

#include "phlex/model/association_columns.hpp"
#include "phlex/model/reference_token.hpp"

#include <fmt/format.h>

#include <concepts>
#include <cstddef>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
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

    // The value every pair of a payload-free association refers to.
    inline constexpr no_payload absent_payload{};
  }

  template <typename L, typename R, typename D>
  class association : public association_columns {
    // The payload column is a std::vector<D>, and std::vector<bool> cannot hand out the
    // reference to an element that a row exposes.
    static_assert(not std::same_as<D, bool>,
                  "An association payload cannot be bool; use an integer or enumeration type.");

  public:
    using left_type = L;
    using right_type = R;
    using data_type = D;
    using payload_type = detail::payload_t<D>;
    static constexpr bool has_payload = not std::is_void_v<D>;

    // One pair, assembled from the columns on request.  'data' refers to the stored payload.
    struct row {
      ref<L> left;
      ref<R> right;
      payload_type const& data;
      bool operator==(row const& other) const
      {
        return left == other.left and right == other.right and data == other.data;
      }
    };

    class row_iterator {
    public:
      using iterator_category = std::input_iterator_tag;
      using difference_type = std::ptrdiff_t;
      using value_type = row;

      row_iterator() = default;
      row_iterator(association const& owner, std::size_t index) : owner_{&owner}, index_{index} {}

      row operator*() const { return owner_->row_at(index_); }
      row_iterator& operator++()
      {
        ++index_;
        return *this;
      }
      row_iterator operator++(int)
      {
        auto const previous = *this;
        ++index_;
        return previous;
      }
      bool operator==(row_iterator const&) const = default;

    private:
      association const* owner_{nullptr};
      std::size_t index_{0};
    };

    class row_range {
    public:
      explicit row_range(association const& owner) : owner_{&owner} {}

      row_iterator begin() const { return {*owner_, 0}; }
      row_iterator end() const { return {*owner_, owner_->size()}; }
      std::size_t size() const noexcept { return owner_->size(); }
      bool empty() const noexcept { return owner_->empty(); }
      row operator[](std::size_t index) const { return owner_->row_at(index); }

    private:
      association const* owner_;
    };

    // Default construction allowed for empty association
    association() = default;

    void add(ref<L> left, ref<R> right)
      requires(not has_payload)
    {
      append(left, right);
    }

    void add(ref<L> left, ref<R> right, payload_type data)
      requires has_payload
    {
      data_.push_back(std::move(data));
      try {
        append(left, right);
      } catch (...) {
        // Keeps the payload column the same length as the reference columns.
        data_.pop_back();
        throw;
      }
    }

    // Rebuilds an association from the columns that layout_for_writing() described: the
    // target description, an element index per pair for each side, and a payload per pair.
    // Throws std::runtime_error, naming 'name', if they do not describe an association.
    static association from_stored(std::vector<std::string> const& targets,
                                   std::vector<reference_column::element_index> left,
                                   std::vector<reference_column::element_index> right,
                                   std::vector<payload_type> data,
                                   std::string_view name)
      requires has_payload
    {
      if (data.size() != left.size()) {
        throw std::runtime_error(fmt::format(
          "Cannot read association {}: it has {} payload values for {} left references.",
          name,
          data.size(),
          left.size()));
      }
      association result;
      result.restore(targets, std::move(left), std::move(right), name);
      result.data_ = std::move(data);
      return result;
    }

    static association from_stored(std::vector<std::string> const& targets,
                                   std::vector<reference_column::element_index> left,
                                   std::vector<reference_column::element_index> right,
                                   std::string_view name)
      requires(not has_payload)
    {
      association result;
      result.restore(targets, std::move(left), std::move(right), name);
      return result;
    }

    row_range rows() const noexcept { return row_range{*this}; }
    row_iterator begin() const noexcept { return {*this, 0}; }
    row_iterator end() const noexcept { return {*this, size()}; }

    erased_column payload_column() const noexcept final
    {
      if constexpr (has_payload) {
        return {.address = &data_, .type = &typeid(std::vector<payload_type>)};
      } else {
        return {};
      }
    }

  private:
    template <typename T>
    static ref<T> reference_at(reference_column const& column, std::size_t index)
    {
      if (not column.is_local(index)) {
        return ref<T>::forward(column.token(index), column.guard(index));
      }
      auto const local = column.local(index);
      return local.element ? ref<T>::local(*local.element, local.slot)
                           : ref<T>::local_product(local.slot);
    }

    row row_at(std::size_t index) const
    {
      return {reference_at<L>(left_column(), index),
              reference_at<R>(right_column(), index),
              payload_at(index)};
    }

    payload_type const& payload_at(std::size_t index) const
    {
      if constexpr (has_payload) {
        return data_[index];
      } else {
        return detail::absent_payload;
      }
    }

    // Unused when there is no payload.
    std::vector<payload_type> data_;
  };

  template <typename T>
  struct is_association : std::false_type {};
  template <typename L, typename R, typename D>
  struct is_association<association<L, R, D>> : std::true_type {};
}

#endif // PHLEX_MODEL_ASSOCIATION_HPP
