#include "phlex/core/product_selector.hpp"

#include "phlex/model/identifier.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/model/product_store.hpp"

#include <fmt/format.h>

#include <compare>
#include <string>
#include <string_view>
#include <tuple>

namespace phlex {
  // Check if a product_specification satisfies this query
  bool product_selector::match(experimental::product_specification const& spec) const
  {
    if (!creator_match(spec.creator())) {
      return false;
    }
    if (type.valid() && type != spec.type()) {
      return false;
    }
    if (suffix) {
      if (*suffix != spec.suffix()) {
        return false;
      }
    }
    return true;
  }

  // Check if a product_specification, layer, and stage together satisfies this query
  bool product_selector::match(experimental::product_specification const& spec,
                               experimental::identifier const& layer,
                               experimental::identifier const& stage) const
  {
    if (!match(spec)) {
      return false;
    }
    if (this->layer && experimental::identifier(this->layer) != layer) {
      return false;
    }
    if (this->stage && this->stage != stage) {
      return false;
    }
    return true;
  }

  // Check if an algorithm name matches this query's creator
  bool product_selector::creator_match(experimental::node_name const& alg) const
  {
    if (!creator) {
      return true; // empty creator matches everything
    }
    return *creator == alg;
  }

  std::string product_selector::to_string() const
  {
    // Will generate <<suffix>::<concept> by <creator> (of <stage>) in <layer>>
    using experimental::identifier;
    std::string_view suffix_str = suffix ? suffix->text() : "[ANY]";
    std::string type_str = this->type.valid() ? fmt::format("<{}>", this->type)
                                              : "[UNSET TYPE]"; // will later be concept
    auto layer_str = std::string_view(layer);
    std::string const creator_str = creator ? creator->to_string() : "[ANY]";
    std::string_view stage_str =
      stage.transform(&identifier::operator std::string_view).value_or("[ANY]");

    return fmt::format("<suffix {} (of type {}) by creator {} (of stage {}) in layer {}>",
                       suffix_str,
                       type_str,
                       creator_str,
                       stage_str,
                       layer_str);
  }

  bool product_selector::operator==(product_selector const& rhs) const
  {
    using experimental::identifier;
    return (type == rhs.type) && (creator == rhs.creator) && (layer == rhs.layer) &&
           (suffix == rhs.suffix) && (stage == rhs.stage);
  }
  std::strong_ordering product_selector::operator<=>(product_selector const& rhs) const
  {
    using experimental::identifier;
    return std::tie(type, creator, layer, suffix, stage) <=>
           std::tie(rhs.type, rhs.creator, rhs.layer, rhs.suffix, rhs.stage);
  }

  experimental::product_specification const* resolve_in_store(
    product_selector const& query, experimental::product_store const& store)
  {
    // Protect against layer mismatch
    if (query.layer) {
      if (store.index()->layer_name() != *query.layer) {
        return nullptr;
      }
    }
    for (auto const& [spec, _] : store) {
      if (query.match(spec)) {
        return &spec;
      }
    }
    return nullptr;
  }
}
