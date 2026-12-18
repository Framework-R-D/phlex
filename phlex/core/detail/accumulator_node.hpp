#ifndef PHLEX_CORE_DETAIL_ACCUMULATOR_NODE_HPP
#define PHLEX_CORE_DETAIL_ACCUMULATOR_NODE_HPP

#include "phlex/core/bind_local_references.hpp"
#include "phlex/core/fold/send.hpp"
#include "phlex/core/message.hpp"
#include "phlex/metaprogramming/type_deduction.hpp"
#include "phlex/phlex_core_export.hpp"
#include "phlex/utilities/signed_size.hpp"

#include <boost/mp11/algorithm.hpp>
#include <gsl/pointers>
#include <oneapi/tbb/concurrent_hash_map.h>
#include <oneapi/tbb/concurrent_queue.h>
#include <oneapi/tbb/flow_graph.h>
#include <spdlog/spdlog.h>

#include <atomic>
#include <cassert>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <tuple>
#include <utility>

namespace phlex::detail::internal {

  template <typename T>
  class accumulator {
  public:
    using sendable_t = phlex::experimental::sendable_type<T>;
    static constexpr auto num_outputs = number_types<T>;

    explicit accumulator(std::unique_ptr<T> initial_value) : accumulator_(std::move(initial_value))
    {
    }

    template <typename FT, typename... Args>
    void call(FT const& f, Args const&... args)
    {
      std::invoke(f, *accumulator_, args...);
    }

    /// Bind references in the publishable result before moving it into the product store.
    products release_as_products(output_binding_context const& context)
    {
      auto result = std::move(accumulator_);
      using namespace phlex::experimental;

      products new_products{num_outputs};
      auto publish = [&](auto&& output) {
        using output_types = boost::mp11::mp_flatten<std::tuple<sendable_t>>;
        bind_local_references<output_types>(output, context);
        new_products.add_all(context.specs, std::move(output));
      };
      if constexpr (has_send<T>) {
        publish(send(std::move(*result)));
      } else {
        publish(std::move(*result));
      }
      return new_products;
    }

  private:
    std::unique_ptr<T> accumulator_;
  };

  template <typename T>
  struct accumulator_message {
    phlex::data_cell_index_ptr index;
    std::shared_ptr<accumulator<T>> partial_result;
    std::size_t id{};
    job_origin_ptr origin{};

    accumulator_message propagate_with_id(std::size_t new_id) const
    {
      return {.index = index, .partial_result = partial_result, .id = new_id, .origin = origin};
    }

    message release_as_message(gsl::not_null<phlex::experimental::node_name const*> node_name,
                               gsl::not_null<phlex::experimental::identifier const*> stage,
                               phlex::experimental::product_specifications const& output,
                               std::size_t original_id)
    {
      // Only used to release the entire result
      auto products = partial_result->release_as_products({*index, *stage, output, origin});
      auto store = std::make_shared<phlex::experimental::product_store>(
        index, node_name, stage, std::move(products), origin);
      partial_result.reset();
      return {.store = std::move(store), .id = original_id};
    }
  };

  template <typename Result>
  struct accumulator_message_matcher {
    std::size_t operator()(accumulator_message<Result> const& msg) const { return msg.id; }
  };

  using accumulator_node_input =
    std::tuple<index_message, indexed_end_token, index_message, std::size_t>;

  template <typename Result>
  class PHLEX_CORE_EXPORT accumulator_node :
    public tbb::flow::composite_node<accumulator_node_input,
                                     std::tuple<message, accumulator_message<Result>>> {

    using result_initializer_t = std::function<std::unique_ptr<Result>(data_cell_index const&)>;

  public:
    accumulator_node(tbb::flow::graph& g,
                     phlex::experimental::node_name node_name,
                     phlex::experimental::identifier stage,
                     phlex::experimental::identifier partition_layer_name,
                     phlex::experimental::product_specifications output,
                     result_initializer_t initializer);

    accumulator_node(accumulator_node const&) = delete;
    accumulator_node(accumulator_node&&) = delete;
    accumulator_node& operator=(accumulator_node const&) = delete;
    accumulator_node& operator=(accumulator_node&&) = delete;

    tbb::flow::receiver<index_message>& partition_port();
    tbb::flow::receiver<indexed_end_token>& flush_port();
    tbb::flow::receiver<index_message>& index_port();

    bool cache_is_empty() const;
    std::size_t cache_size() const;
    std::size_t emitted_result_count() const;

    ~accumulator_node() override;

  private:
    using accumulator_msg_t = accumulator_message<Result>;
    using base_t =
      tbb::flow::composite_node<accumulator_node_input, std::tuple<message, accumulator_msg_t>>;
    using tagged_msg_t = tbb::flow::
      tagged_msg<std::size_t, index_message, indexed_end_token, index_message, std::size_t>;
    using multifunction_node_t =
      tbb::flow::multifunction_node<tagged_msg_t, std::tuple<message, accumulator_msg_t>>;

    struct cached_accumulator {
      std::shared_ptr<accumulator_msg_t> accumulator_msg;
      tbb::concurrent_queue<std::size_t> msg_ids;
      // Signed balance of pending invocations. It may be negative when a flush arrives before
      // all concurrent invocations are processed; zero means that the partition is complete.
      std::atomic<signed_size_t> pending_invocations;
      std::atomic_flag flush_received;
      std::size_t original_message_id{};
    };

    using cache_t =
      tbb::concurrent_hash_map<std::size_t, cached_accumulator>; // Key is the index hash
    using accessor = cache_t::accessor;

    void emit_pending_ids(cached_accumulator* entry);
    void handle_partition_message(index_message const& msg);
    void handle_flush_token(indexed_end_token const& token);
    void handle_index_message(index_message const& msg);
    void cleanup_cache_entry(accessor& a);
    void increment_cache_entry_then_cleanup(std::size_t key);

    tbb::flow::indexer_node<index_message, indexed_end_token, index_message, std::size_t> indexer_;
    multifunction_node_t repeater_;
    cache_t cached_results_;
    phlex::experimental::node_name node_name_;
    phlex::experimental::identifier stage_;
    phlex::experimental::identifier partition_layer_;
    result_initializer_t initializer_;
    phlex::experimental::product_specifications output_;
    std::atomic<std::size_t> emitted_result_count_{0};
  };

  // ==============================================================================
  // Implementation

  template <typename Result>
  accumulator_node<Result>::accumulator_node(tbb::flow::graph& g,
                                             phlex::experimental::node_name node_name,
                                             phlex::experimental::identifier stage,
                                             phlex::experimental::identifier partition_layer_name,
                                             phlex::experimental::product_specifications output,
                                             result_initializer_t initializer) :
    base_t{g},
    indexer_{g},
    repeater_{g,
              tbb::flow::unlimited,
              [this](tagged_msg_t const& tagged, auto& /* outputs */) {
                if (tagged.tag() == 0) {
                  handle_partition_message(tagged.cast_to<index_message>());
                } else if (tagged.tag() == 1) {
                  handle_flush_token(tagged.cast_to<indexed_end_token>());
                } else if (tagged.tag() == 2) {
                  handle_index_message(tagged.cast_to<index_message>());
                } else {
                  assert(tagged.tag() == 3);
                  // This means that a fold operation has taken place, and an attempt should
                  // be made to emit the fold result and clean up the cache entry.
                  increment_cache_entry_then_cleanup(tagged.cast_to<std::size_t>());
                }
              }},
    node_name_{std::move(node_name)},
    stage_{std::move(stage)},
    partition_layer_{std::move(partition_layer_name)},
    initializer_{std::move(initializer)},
    output_{std::move(output)}
  {
    base_t::set_external_ports(
      typename base_t::input_ports_type{input_port<0>(indexer_),
                                        input_port<1>(indexer_),
                                        input_port<2>(indexer_),
                                        input_port<3>(indexer_)},
      typename base_t::output_ports_type{output_port<0>(repeater_), output_port<1>(repeater_)});
    make_edge(indexer_, repeater_);
  }

  template <typename Result>
  tbb::flow::receiver<index_message>& accumulator_node<Result>::partition_port()
  {
    return input_port<0>(indexer_);
  }

  template <typename Result>
  tbb::flow::receiver<indexed_end_token>& accumulator_node<Result>::flush_port()
  {
    return input_port<1>(indexer_);
  }

  template <typename Result>
  tbb::flow::receiver<index_message>& accumulator_node<Result>::index_port()
  {
    return input_port<2>(indexer_);
  }

  template <typename Result>
  bool accumulator_node<Result>::cache_is_empty() const
  {
    return cached_results_.empty();
  }

  template <typename Result>
  std::size_t accumulator_node<Result>::cache_size() const
  {
    return cached_results_.size();
  }

  template <typename Result>
  std::size_t accumulator_node<Result>::emitted_result_count() const
  {
    return emitted_result_count_.load();
  }

  template <typename Result>
  accumulator_node<Result>::~accumulator_node()
  {
    if (cached_results_.empty()) {
      return;
    }

    spdlog::warn("[{}/{}] Cached accumulators: {}",
                 node_name_.to_string(),
                 partition_layer_,
                 cached_results_.size());
    for (auto const& [_, cache] : cached_results_) {
      if (cache.accumulator_msg) {
        spdlog::warn("[{}/{}]   Partition {}",
                     node_name_.to_string(),
                     partition_layer_,
                     cache.accumulator_msg->index->to_string());
      } else {
        spdlog::warn(
          "[{}/{}]   Partition index not yet received", node_name_.to_string(), partition_layer_);
      }
    }
  }

  template <typename Result>
  void accumulator_node<Result>::emit_pending_ids(cached_accumulator* entry)
  {
    assert(entry->accumulator_msg);
    std::size_t msg_id{};
    while (entry->msg_ids.try_pop(msg_id)) {
      auto& accum_msg = entry->accumulator_msg;
      output_port<1>(repeater_).try_put(accum_msg->propagate_with_id(msg_id));
    }
  }

  template <typename Result>
  void accumulator_node<Result>::handle_partition_message(index_message const& msg)
  {
    auto const key = msg.index->hash();

    accessor a;
    cached_results_.insert(a, key);
    auto* entry = &a->second;
    entry->accumulator_msg.reset(new accumulator_msg_t{
      .index = msg.index,
      .partial_result = std::make_shared<accumulator<Result>>(initializer_(*msg.index)),
      .origin = msg.origin});
    entry->original_message_id = msg.msg_id;
    emit_pending_ids(entry);
    // Handle the flush-before-partition case: if the flush token already arrived (and
    // left pending_invocations == 0 because no fold inputs flowed under this partition), emit the
    // initial accumulator value now that we finally have the index and original message
    // ID needed to construct the output.
    cleanup_cache_entry(a);
  }

  template <typename Result>
  void accumulator_node<Result>::handle_flush_token(indexed_end_token const& token)
  {
    auto const& [index, count] = token;
    accessor a;
    cached_results_.insert(a, index->hash());
    auto* entry = &a->second;
    entry->pending_invocations -= count;
    std::ignore = entry->flush_received.test_and_set();
    cleanup_cache_entry(a);
  }

  template <typename Result>
  void accumulator_node<Result>::handle_index_message(index_message const& msg)
  {
    assert(msg.cache);
    auto const msg_id = msg.msg_id;
    auto const key = msg.index->hash();

    accessor a;
    cached_results_.insert(a, key);
    auto* entry = &a->second;
    if (auto& accum_msg = entry->accumulator_msg) {
      output_port<1>(repeater_).try_put(accum_msg->propagate_with_id(msg_id));
      emit_pending_ids(entry);
    } else {
      entry->msg_ids.push(msg_id);
    }
  }

  template <typename Result>
  void accumulator_node<Result>::cleanup_cache_entry(accessor& a)
  {
    auto* entry = &a->second;
    // The `accumulator_msg` check guards the flush-before-partition case: a zero-count
    // flush can establish the cache entry with `flush_received == true` and
    // `pending_invocations == 0` before the partition message has supplied the index and initial
    // value.  In that case we defer emission until `handle_partition_message` re-enters
    // cleanup with a populated `accumulator_msg`.
    if (entry->flush_received.test() and entry->pending_invocations == 0 and
        entry->accumulator_msg) {
      output_port<0>(repeater_).try_put(entry->accumulator_msg->release_as_message(
        gsl::not_null{&node_name_}, gsl::not_null{&stage_}, output_, entry->original_message_id));
      ++emitted_result_count_;
      cached_results_.erase(a);
    }
  }

  template <typename Result>
  void accumulator_node<Result>::increment_cache_entry_then_cleanup(std::size_t key)
  {
    accessor a;
    if (!cached_results_.find(a, key)) {
      return;
    }
    ++a->second.pending_invocations;
    cleanup_cache_entry(a);
  }
}

#endif // PHLEX_CORE_DETAIL_ACCUMULATOR_NODE_HPP
