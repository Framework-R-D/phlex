#include "phlex/concurrency.hpp"
#include "phlex/core/node_builder.hpp"
#include "phlex/core/resource/catalog.hpp"
#include "phlex/utilities/sleep_for.hpp"
#include "test/node_builder_helpers.hpp"
#include "test/resources_for_testing.hpp"

#include <catch2/catch_test_macros.hpp>
#include <oneapi/tbb/flow_graph.h>
#include <oneapi/tbb/global_control.h>
#include <oneapi/tbb/parallel_for.h>

#include <array>
#include <atomic>
// Provides chrono literals used below but attributed to a transitive include by include-cleaner.
#include <chrono> // IWYU pragma: keep
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <span>
#include <tuple>

using namespace phlex;
using namespace phlex::detail;
using namespace phlex::test;
using namespace std::chrono_literals;

namespace {
  struct one_token_pooled_resource_type {
    static auto tokens() { return std::array<int, 1>{42}; }
  };

  struct span_pooled_resource_type {
    std::array<int, 2> values{101, 202};

    auto tokens() const { return std::span<int const>{values}; }
  };

  // Atomically records invocation counts and maximum overlap across node bodies.
  // The test thread checks the final observations after the graph completes.
  class concurrency_observations {
  public:
    using value_type = unsigned int;

    // Marks the extent of one invocation, so the active count is decremented even if the
    // node body exits early.
    class scope {
    public:
      explicit scope(concurrency_observations& observations) : observations_{observations}
      {
        observations_.enter();
      }

      ~scope() { observations_.leave(); }

      scope(scope const&) = delete;
      scope& operator=(scope const&) = delete;
      scope(scope&&) = delete;
      scope& operator=(scope&&) = delete;

    private:
      // Non-owning reference to externally-owned observations; scope is an RAII guard.
      // NOLINTNEXTLINE(cppcoreguidelines-avoid-const-or-ref-data-members)
      concurrency_observations& observations_;
    };

    value_type calls() const noexcept { return calls_; }
    value_type maximum_active() const noexcept { return maximum_active_; }

  private:
    // std::atomic::fetch_max is C++26 (P0493); until the supported toolchains provide it, fall
    // back to a compare-exchange loop. Both forms are a single atomic maximum update, so the
    // observable behavior is identical.
    static void record_maximum(std::atomic<value_type>& value, value_type candidate) noexcept
    {
#ifdef __cpp_lib_atomic_min_max
      value.fetch_max(candidate);
#else
      auto previous = value.load();
      while (previous < candidate && !value.compare_exchange_weak(previous, candidate)) {}
#endif
    }

    void enter() noexcept
    {
      ++calls_;
      record_maximum(maximum_active_, ++active_);
    }

    void leave() noexcept { --active_; }

    std::atomic<value_type> active_;
    std::atomic<value_type> maximum_active_;
    std::atomic<value_type> calls_;
  };

  // Releases two invocations together, but lets the test finish within a fixed bound if the
  // pool or scheduler fails to provide overlap.
  class bounded_overlap_gate {
  public:
    void arrive_and_wait()
    {
      std::unique_lock lock{mutex_};
      if (arrivals_ >= 2) {
        return;
      }
      ++arrivals_;
      condition_.notify_all();
      if (!condition_.wait_for(lock, 5s, [this] { return arrivals_ >= 2; })) {
        timed_out_ = true;
      }
    }

    bool released_two_together() const
    {
      std::scoped_lock const lock{mutex_};
      return arrivals_ >= 2 && !timed_out_;
    }

  private:
    mutable std::mutex mutex_;
    std::condition_variable condition_;
    unsigned int arrivals_{};
    bool timed_out_{};
  };

  constexpr auto number_of_messages = 64uz;
}

TEST_CASE("pooled span values remain valid and distinct across dependent nodes",
          "[node_builder][resource][concurrency]")
{
  tbb::global_control parallelism{tbb::global_control::max_allowed_parallelism, 4};
  tbb::flow::graph graph;
  resource_catalog resources;
  resources.add_pooled<span_pooled_resource_type>();
  concurrency_observations observations;
  bounded_overlap_gate gate;
  std::atomic<unsigned int> token_values{};
  std::atomic<unsigned int> accepted_messages{};

  using builder_t = node_builder<int, no_outputs_t, std::tuple<span_pooled_resource_type>>;
  auto function = [&observations, &gate, &token_values](int, int const token) {
    concurrency_observations::scope const invocation{observations};
    if (token == 101) {
      token_values.fetch_or(1u);
    } else if (token == 202) {
      token_values.fetch_or(2u);
    }
    gate.arrive_and_wait();
  };
  auto node1 =
    builder_t::make(graph, concurrency::unlimited.value, resources, function, invoke_operation);
  auto node2 =
    builder_t::make(graph, concurrency::unlimited.value, resources, function, invoke_operation);

  tbb::parallel_for(0uz, 2uz, [&](std::size_t value) {
    accepted_messages += node1.try_put(static_cast<int>(value));
    accepted_messages += node2.try_put(static_cast<int>(value));
  });
  graph.wait_for_all();

  CHECK(accepted_messages == 4u);
  CHECK(observations.calls() == 4u);
  CHECK(observations.maximum_active() == 2u);
  CHECK(gate.released_two_together());
  CHECK(token_values == 3u);
}

TEST_CASE("one-token pooled resource limits dependent invocations",
          "[node_builder][resource][concurrency]")
{
  tbb::flow::graph graph;
  resource_catalog resources;
  resources.add_pooled<one_token_pooled_resource_type>();
  concurrency_observations observations;

  using builder_t = node_builder<int, no_outputs_t, std::tuple<one_token_pooled_resource_type>>;
  auto node = builder_t::make(
    graph,
    concurrency::unlimited.value,
    resources,
    [&observations](int, int token) {
      concurrency_observations::scope const invocation{observations};
      if (token != 42) {
        return;
      }
      spin_for(1ms);
    },
    invoke_operation);

  tbb::parallel_for(
    0uz, number_of_messages, [&](std::size_t value) { node.try_put(static_cast<int>(value)); });
  graph.wait_for_all();

  CHECK(observations.calls() == number_of_messages);
  CHECK(observations.maximum_active() == 1u);
}

TEST_CASE("node concurrency remains below pooled capacity", "[node_builder][resource][concurrency]")
{
  tbb::flow::graph graph;
  resource_catalog resources;
  resources.add_pooled<pooled_resource_type>();
  concurrency_observations observations;

  using builder_t = node_builder<int, no_outputs_t, std::tuple<pooled_resource_type>>;
  auto node = builder_t::make(
    graph,
    1,
    resources,
    [&observations](int, int) {
      concurrency_observations::scope const invocation{observations};
      spin_for(1ms);
    },
    invoke_operation);

  tbb::parallel_for(
    0uz, number_of_messages, [&](std::size_t value) { node.try_put(static_cast<int>(value)); });
  graph.wait_for_all();

  CHECK(observations.calls() == number_of_messages);
  CHECK(observations.maximum_active() == 1u);
}

TEST_CASE("a shared serialized resource limits concurrency",
          "[node_builder][resource][concurrency]")
{
  tbb::flow::graph graph;
  resource_catalog resources;
  resources.add_serialized<pointer_token_resource>();
  concurrency_observations observations;

  using builder_t = node_builder<int, no_outputs_t, std::tuple<pointer_token_resource>>;
  auto function = [&observations](int, pointer_token_resource const*) {
    concurrency_observations::scope const invocation{observations};
    spin_for(1ms);
  };
  auto node1 =
    builder_t::make(graph, concurrency::unlimited.value, resources, function, invoke_operation);
  auto node2 =
    builder_t::make(graph, concurrency::unlimited.value, resources, function, invoke_operation);

  // Submitting concurrently keeps both nodes contending for the single token; feeding them
  // serially would let each invocation complete before the next message arrived.
  tbb::parallel_for(0uz, number_of_messages, [&](std::size_t value) {
    node1.try_put(static_cast<int>(value));
    node2.try_put(static_cast<int>(value));
  });
  graph.wait_for_all();

  CHECK(observations.calls() == 2 * number_of_messages);
  CHECK(observations.maximum_active() == 1u);
}

TEST_CASE("mixed resources are limited by the serialized resource",
          "[node_builder][resource][concurrency]")
{
  tbb::flow::graph graph;
  resource_catalog resources;
  resources.add_unlimited<unlimited_test_resource>();
  resources.add_serialized<pointer_token_resource>();
  concurrency_observations observations;

  using builder_t =
    node_builder<int, no_outputs_t, std::tuple<unlimited_test_resource, pointer_token_resource>>;
  auto node = builder_t::make(
    graph,
    concurrency::unlimited.value,
    resources,
    [&observations](int, unlimited_test_resource const*, pointer_token_resource const*) {
      concurrency_observations::scope const invocation{observations};
      spin_for(1ms);
    },
    invoke_operation);

  // Submitting concurrently keeps the node contending for the single token; feeding it
  // serially would let each invocation complete before the next message arrived.
  tbb::parallel_for(
    0uz, number_of_messages, [&](std::size_t value) { node.try_put(static_cast<int>(value)); });
  graph.wait_for_all();

  CHECK(observations.calls() == number_of_messages);
  CHECK(observations.maximum_active() == 1u);
}
