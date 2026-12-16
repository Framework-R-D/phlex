#include "phlex/model/association_columns.hpp"

#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/reference_token.hpp"

#include <fmt/format.h>
#include <gsl/pointers>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace phlex::experimental {

  namespace {
    reference_column::element_index stored_element(std::optional<std::uint64_t> const& element)
    {
      if (not element) {
        return reference_column::no_element;
      }
      if (*element == reference_column::no_element) {
        throw std::length_error(
          fmt::format("Element index {} is reserved for whole-product references.", *element));
      }
      return *element;
    }

    std::optional<std::uint64_t> optional_element(reference_column::element_index const stored)
    {
      if (stored == reference_column::no_element) {
        return std::nullopt;
      }
      return stored;
    }

    [[noreturn]] void cannot_write(std::string_view const name, std::string const& reason)
    {
      throw std::runtime_error(fmt::format("Cannot write association {}: {}", name, reason));
    }

    // Appends the description of one side's only target.
    void describe_target(std::vector<std::string>& description,
                         reference_column const& column,
                         std::string_view const side,
                         data_cell_index const& cell,
                         std::string_view const name)
    {
      if (std::ranges::contains(column.elements(), reference_column::no_element)) {
        cannot_write(name,
                     fmt::format("its {} side contains a whole-product reference; only element "
                                 "references can be written.",
                                 side));
      }
      auto const& targets = column.targets();
      if (targets.size() != 1) {
        cannot_write(name,
                     fmt::format("its {} references point into {} different products; all "
                                 "references on one side must point into the same product.",
                                 side,
                                 targets.size()));
      }
      auto const& target = std::get<bound_target>(targets.front());
      if (not target.cell.is_ancestor_or_self_of(cell)) {
        cannot_write(name,
                     fmt::format("its {} target {} is in data cell {}, which is neither the "
                                 "association's data cell {} nor one of its ancestors.",
                                 side,
                                 target.product.to_string(),
                                 target.cell.to_string(),
                                 cell_coordinate{cell}.to_string()));
      }
      description.push_back(target.product.creator.to_string());
      description.push_back(fmt::format("{}", target.product.suffix));
      description.push_back(fmt::format("{}", target.product.stage));
      description.push_back(target.cell.to_string());
    }
  }

  void reference_column::push_back(element_token const& token)
  {
    auto const element = stored_element(token.element);
    target_of_.push_back(intern(bound_target{token.cell, token.product}));
    elements_.push_back(element);
  }

  void reference_column::push_back(local_reference const& local)
  {
    auto const element = stored_element(local.element);
    target_of_.push_back(intern(local_target{local.slot}));
    elements_.push_back(element);
  }

  void reference_column::pop_back()
  {
    target_of_.pop_back();
    elements_.pop_back();
    drop_unused_targets();
  }

  bool reference_column::fully_bound() const noexcept
  {
    return std::ranges::none_of(
      targets_, [](auto const& target) { return std::holds_alternative<local_target>(target); });
  }

  element_token reference_column::token(std::size_t const row) const
  {
    auto const& target = std::get<bound_target>(targets_[target_of_[row]]);
    return {target.cell, target.product, optional_element(elements_[row])};
  }

  local_reference reference_column::local(std::size_t const row) const
  {
    return {.slot = std::get<local_target>(targets_[target_of_[row]]).slot,
            .element = optional_element(elements_[row])};
  }

  std::size_t reference_column::intern(reference_target target)
  {
    // Consecutive pairs nearly always share a target, so look at the latest one first.
    if (not target_of_.empty() and targets_[target_of_.back()] == target) {
      return target_of_.back();
    }
    if (auto const it = std::ranges::find(targets_, target); it != targets_.end()) {
      return static_cast<std::size_t>(std::ranges::distance(targets_.begin(), it));
    }
    targets_.push_back(std::move(target));
    return targets_.size() - 1;
  }

  void reference_column::assign(std::size_t const row, element_token const& token)
  {
    auto const element = stored_element(token.element);
    target_of_[row] = intern(bound_target{token.cell, token.product});
    elements_[row] = element;
  }

  void reference_column::drop_unused_targets()
  {
    std::vector<std::optional<std::size_t>> renumbered(targets_.size());
    std::vector<reference_target> kept;
    for (auto& index : target_of_) {
      auto& replacement = renumbered[index];
      if (not replacement) {
        replacement = kept.size();
        kept.push_back(std::move(targets_[index]));
      }
      index = *replacement;
    }
    targets_ = std::move(kept);
  }

  association_layout layout_for_writing(association_columns const& columns,
                                        data_cell_index const& cell,
                                        std::string_view const name)
  {
    if (not columns.fully_bound()) {
      cannot_write(name,
                   "it contains unbound local references; it was not finalized by the framework "
                   "before being written.");
    }
    association_layout layout{.targets = {std::string{association_layout::version}},
                              .left = gsl::make_not_null(&columns.left_column().elements()),
                              .right = gsl::make_not_null(&columns.right_column().elements()),
                              .payload = columns.payload_column()};
    if (not columns.empty()) {
      describe_target(layout.targets, columns.left_column(), "left", cell, name);
      describe_target(layout.targets, columns.right_column(), "right", cell, name);
    }
    return layout;
  }
}
