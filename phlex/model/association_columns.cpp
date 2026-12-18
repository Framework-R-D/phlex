#include "phlex/model/association_columns.hpp"

#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/model/reference_token.hpp"

#include <fmt/format.h>
#include <gsl/pointers>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <exception>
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

    [[noreturn]] void cannot_read(std::string_view const name, std::string const& reason)
    {
      throw std::runtime_error(fmt::format("Cannot read association {}: {}", name, reason));
    }

    // Read the target description without looking up either endpoint collection.
    bound_target parse_target(std::vector<std::string> const& description,
                              std::size_t const first,
                              std::string_view const side,
                              std::string_view const name)
    {
      try {
        auto const& origin = description[first + 4];
        auto const& text = description[first + 5];
        std::uint64_t size{};
        auto const [end, error] = std::from_chars(text.data(), text.data() + text.size(), size);
        if (origin.empty() or error != std::errc{} or end != text.data() + text.size()) {
          throw std::runtime_error{
            "expected a producing-job origin and a nonnegative collection size"};
        }
        return {.cell = cell_coordinate::parse(description[first + 3]),
                .product = {.creator = node_name{description[first]},
                            .suffix = suffix_t{description[first + 1]},
                            .stage = identifier{description[first + 2]}},
                .guard = reference_guard{origin, size}};
      } catch (std::exception const& e) {
        cannot_read(name, fmt::format("its {} target is not valid: {}", side, e.what()));
      }
    }

    void check_stored_elements(std::vector<reference_column::element_index> const& elements,
                               std::string_view const side,
                               std::string_view const name)
    {
      if (std::ranges::contains(elements, reference_column::no_element)) {
        cannot_read(name,
                    fmt::format("its {} index column contains the value reserved for "
                                "whole-product references.",
                                side));
      }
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
      if (not target.guard or target.guard->origin.empty()) {
        cannot_write(name,
                     fmt::format("its {} target {} has no known producing-job origin.",
                                 side,
                                 target.product.to_string()));
      }
      description.push_back(target.product.creator.to_string());
      description.push_back(fmt::format("{}", target.product.suffix));
      description.push_back(fmt::format("{}", target.product.stage));
      description.push_back(target.cell.to_string());
      description.push_back(target.guard->origin);
      description.push_back(std::to_string(target.guard->size));
    }
  }

  reference_column::reference_column(bound_target target, std::vector<element_index> elements) :
    target_of_(elements.size(), 0), elements_{std::move(elements)}
  {
    // A target that no pair uses is not kept, as after drop_unused_targets().
    if (not elements_.empty()) {
      targets_.emplace_back(std::move(target));
    }
  }

  void reference_column::push_back(element_token const& token,
                                   std::optional<reference_guard> const& guard)
  {
    auto const element = stored_element(token.element);
    target_of_.push_back(intern(bound_target{token.cell, token.product, guard}));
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

  std::optional<reference_guard> const& reference_column::guard(std::size_t const row) const
  {
    return std::get<bound_target>(targets_[target_of_[row]]).guard;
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
    assign(row, guarded_reference{token, std::nullopt});
  }

  void reference_column::assign(std::size_t const row, guarded_reference bound)
  {
    auto const element = stored_element(bound.token.element);
    target_of_[row] = intern(bound_target{
      std::move(bound.token.cell), std::move(bound.token.product), std::move(bound.guard)});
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

  void association_columns::restore(std::vector<std::string> const& targets,
                                    std::vector<reference_column::element_index> left,
                                    std::vector<reference_column::element_index> right,
                                    std::string_view const name)
  {
    if (targets.empty() or targets.front() != association_layout::version) {
      cannot_read(name,
                  fmt::format("its layout is \"{}\", and this version of Phlex reads \"{}\".",
                              targets.empty() ? std::string_view{} : targets.front(),
                              association_layout::version));
    }
    if (left.size() != right.size()) {
      cannot_read(name,
                  fmt::format("it has {} left references and {} right references.",
                              left.size(),
                              right.size()));
    }
    auto const described = targets.size() - 1;
    if (left.empty()) {
      if (described != 0) {
        cannot_read(name, "it has no pairs but describes targets.");
      }
      left_ = {};
      right_ = {};
      return;
    }
    if (described != 2 * association_layout::strings_per_target) {
      cannot_read(name,
                  fmt::format("its target description has {} entries instead of {}.",
                              described,
                              2 * association_layout::strings_per_target));
    }
    check_stored_elements(left, "left", name);
    check_stored_elements(right, "right", name);
    auto left_target = parse_target(targets, 1, "left", name);
    auto right_target =
      parse_target(targets, 1 + association_layout::strings_per_target, "right", name);
    left_ = reference_column{std::move(left_target), std::move(left)};
    right_ = reference_column{std::move(right_target), std::move(right)};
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
