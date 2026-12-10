#include "phlex/core/detail/filter_impl.hpp"

#include "phlex/core/product_selector.hpp"
#include "phlex/model/fwd.hpp"
#include "phlex/model/identifier.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
  phlex::product_selectors const& for_output_only()
  {
    static phlex::product_selector const output_dummy = phlex::product_selector{
      .creator = "for_output_only"_id, .layer = "dummy_layer"_id, .suffix = "for_output_only"_id};
    static phlex::product_selectors const for_output_only_queries{output_dummy};
    return for_output_only_queries;
  }

  bool is_output_only(phlex::product_selectors const& input_products)
  {
    return input_products == for_output_only();
  }
}

namespace phlex::detail {
  decision_map::decision_map(unsigned int total_decisions) : total_decisions_{total_decisions} {}

  void decision_map::update(predicate_result result)
  {
    decltype(results_)::accessor a;
    results_.insert(a, result.msg_id);

    // First check that the decision is not already complete
    if (is_complete(a->second)) {
      return;
    }

    if (not result.result) {
      a->second = false_value;
      return;
    }

    ++a->second;

    if (a->second == total_decisions_) {
      a->second = true_value;
    }
  }

  unsigned int decision_map::value(std::size_t const msg_id) const
  {
    decltype(results_)::const_accessor a;
    if (results_.find(a, msg_id)) {
      return a->second;
    }
    return 0u;
  }

  bool decision_map::claim(accessor& a, std::size_t const msg_id)
  {
    return results_.find(a, msg_id);
  }

  void decision_map::claim_for_data(accessor& a, std::size_t const msg_id)
  {
    results_.insert(a, msg_id);
  }

  void decision_map::erase(accessor& a) { results_.erase(a); }

  data_map::data_map(product_selectors const& input_products,
                     phlex::experimental::identifier const& stage) :
    input_products_{input_products}, nargs_{input_products.size()}
  {
    assert(nargs_ > 0);
    for (auto& query : input_products_) {
      if (query.stage == "CURRENT"_idq) {
        query.stage = stage;
      }
    }
  }

  data_map::data_map(for_output_t) : data_map{for_output_only()} {}

  void data_map::update(std::size_t const msg_id,
                        phlex::experimental::product_store_const_ptr const& store,
                        std::optional<std::size_t> const input_ordinal)
  {
    if (input_ordinal and *input_ordinal >= nargs_) {
      throw std::out_of_range{"Filter input ordinal is out of range."};
    }
    decltype(stores_)::accessor a;
    if (stores_.insert(a, msg_id)) {
      a->second.resize(nargs_);
    }
    auto& elem = a->second;
    if (is_output_only(input_products_)) {
      // Forward arguments for output stores
      elem[0] = store;
      return;
    }

    // Tagged data belongs only to the slot selected by the actual incoming edge.
    auto const first = input_ordinal.value_or(0);
    auto const last = input_ordinal ? first + 1 : nargs_;
    for (std::size_t i = first; i != last; ++i) {
      auto const& query = input_products_[i];
      if (elem[i] or not std::ranges::any_of(*store, [&query, &store](auto const& entry) {
            return query.match(entry.first, store->layer_name(), store->stage());
          })) {
        continue;
      }
      elem[i] = store;
    }
  }

  void data_map::update(std::size_t const msg_id,
                        std::size_t const input_ordinal,
                        phlex::experimental::product_store_const_ptr const& store)
  {
    decltype(stores_)::accessor a;
    if (stores_.insert(a, msg_id)) {
      a->second.resize(nargs_);
    }
    a->second.at(input_ordinal) = store;
  }

  bool data_map::is_complete(std::size_t const msg_id) const
  {
    decltype(stores_)::const_accessor a;
    if (stores_.find(a, msg_id)) {
      std::size_t const num_ready = std::ranges::count_if(
        a->second, [](auto const& store) { return static_cast<bool>(store); });
      return num_ready == nargs_;
    }
    return false;
  }

  std::vector<phlex::experimental::product_store_const_ptr> data_map::release_data(
    std::size_t const msg_id)
  {
    std::vector<phlex::experimental::product_store_const_ptr> result;
    if (decltype(stores_)::accessor a; stores_.find(a, msg_id)) {
      result = std::move(a->second);
      stores_.erase(a);
    }
    return result;
  }
}
