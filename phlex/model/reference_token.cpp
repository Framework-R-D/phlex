#include "phlex/model/reference_token.hpp"

#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/product_specification.hpp"

#include <boost/container_hash/hash.hpp>
#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace phlex::experimental {

  cell_coordinate::cell_coordinate(data_cell_index const& index)
  {
    auto const depth = index.depth();
    layers_.reserve(depth);
    numbers_.reserve(depth);
    auto const* current = &index;
    for (std::size_t i = depth; i > 0; --i) {
      layers_.push_back(current->layer_name());
      numbers_.push_back(current->number());
      current = current->parent().get();
    }
    std::ranges::reverse(layers_);
    std::ranges::reverse(numbers_);
  }

  cell_coordinate cell_coordinate::parse(std::string_view const text)
  {
    auto const malformed = [text](std::string_view const reason) {
      return std::invalid_argument(
        fmt::format("Invalid data cell coordinate \"{}\": {}.", text, reason));
    };
    constexpr std::string_view root{"job"};
    if (not text.starts_with(root)) {
      throw malformed("it must start with \"job\"");
    }
    cell_coordinate result;
    auto rest = text.substr(root.size());
    while (not rest.empty()) {
      if (rest.front() != '/') {
        throw malformed("levels must be separated by '/'");
      }
      rest.remove_prefix(1);
      auto const level = rest.substr(0, rest.find('/'));
      rest.remove_prefix(level.size());

      auto const colon = level.find(':');
      if (colon == std::string_view::npos) {
        throw malformed(fmt::format("level \"{}\" must have the form <layer>:<number>", level));
      }
      auto const layer = level.substr(0, colon);
      auto const digits = level.substr(colon + 1);
      if (not phlex::detail::valid_identifier(layer)) {
        throw malformed(fmt::format("layer name \"{}\" {}", layer, phlex::detail::identifier_rule));
      }
      std::size_t number{};
      auto const [end, error] =
        std::from_chars(digits.data(), digits.data() + digits.size(), number);
      if (digits.empty() or error != std::errc{} or end != digits.data() + digits.size()) {
        throw malformed(fmt::format("\"{}\" is not a data cell number", digits));
      }
      result.layers_.emplace_back(layer);
      result.numbers_.push_back(number);
    }
    return result;
  }

  identifier const& cell_coordinate::layer_name() const
  {
    if (layers_.empty()) {
      throw std::logic_error("The job cell has no layer name below the root.");
    }
    return layers_.back();
  }

  bool cell_coordinate::matches(data_cell_index const& index) const
  {
    return index.depth() == depth() and is_ancestor_or_self_of(index);
  }

  bool cell_coordinate::is_ancestor_or_self_of(data_cell_index const& index) const
  {
    if (index.depth() < depth()) {
      return false;
    }
    auto const* current = &index;
    for (std::size_t d = index.depth(); d > depth(); --d) {
      current = current->parent().get();
    }
    for (std::size_t i = depth(); i > 0; --i) {
      if (current->layer_name() != layers_[i - 1] or current->number() != numbers_[i - 1]) {
        return false;
      }
      current = current->parent().get();
    }
    return true;
  }

  std::string cell_coordinate::to_string() const
  {
    if (layers_.empty()) {
      return "job";
    }
    std::string result = "job";
    for (auto const& [layer, number] : std::views::zip(layers_, numbers_)) {
      result += fmt::format("/{}:{}", layer, number);
    }
    return result;
  }

  product_locator product_locator::from(product_specification const& spec, identifier const& stage)
  {
    return {.creator = spec.creator(), .suffix = spec.suffix(), .stage = stage};
  }

  std::string product_locator::to_string() const
  {
    return fmt::format("{}/{}@{}", creator.to_string(), suffix, stage);
  }

  std::string element_token::to_string() const
  {
    if (element) {
      return fmt::format("{} [{}] in {}", product.to_string(), *element, cell.to_string());
    }
    return fmt::format("{} in {}", product.to_string(), cell.to_string());
  }

  namespace detail {
    void throw_element_out_of_range(element_token const& token, std::size_t const size)
    {
      throw std::runtime_error(
        fmt::format("Cannot mint a reference to {}: the element is out of range (size {}).",
                    token.to_string(),
                    size));
    }
  }

  std::size_t hash_value(cell_coordinate const& c)
  {
    std::size_t seed = 0;
    for (auto const& [layer, number] : std::views::zip(c.layers(), c.numbers())) {
      boost::hash_combine(seed, layer.hash());
      boost::hash_combine(seed, number);
    }
    return seed;
  }

  std::size_t hash_value(product_locator const& p)
  {
    std::size_t seed = 0;
    auto const& plugin = p.creator.plugin();
    boost::hash_combine(seed, plugin.has_value());
    if (plugin) {
      boost::hash_combine(seed, plugin->hash());
    }
    boost::hash_combine(seed, p.creator.algorithm().hash());
    boost::hash_combine(seed, p.suffix.hash());
    boost::hash_combine(seed, p.stage.hash());
    return seed;
  }

  std::size_t hash_value(element_token const& t)
  {
    std::size_t seed = hash_value(t.cell);
    boost::hash_combine(seed, hash_value(t.product));
    boost::hash_combine(seed, t.element.value_or(~0ull));
    return seed;
  }
}
