#include "phlex/core/framework_graph.hpp"

#include "phlex/core/declared_predicate.hpp"
#include "phlex/core/declared_unfold.hpp"
#include "phlex/core/filter.hpp"
#include "phlex/core/index_router.hpp"
#include "phlex/core/make_computational_edges.hpp"
#include "phlex/driver.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/flush_messages.hpp"
#include "phlex/model/fwd.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/layer_path.hpp"
#include "phlex/utilities/bulleted_list.hpp"

#include <fmt/format.h>
#include <oneapi/tbb/flow_graph.h>
#include <spdlog/spdlog.h>

#include <cassert>
#include <cstddef>
#include <exception>
#include <format>
#include <map>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace phlex::detail {
  namespace {
    template <typename T>
    auto internal_edges_for_predicates(oneapi::tbb::flow::graph& g,
                                       declared_predicates& all_predicates,
                                       T const& consumers,
                                       phlex::experimental::identifier const& stage)
    {
      std::map<std::string, filter> result;
      for (auto const& [name, consumer] : consumers) {
        auto const& predicates = consumer->when();
        if (empty(predicates)) {
          continue;
        }

        auto [it, success] = result.try_emplace(name, g, *consumer, stage);
        for (auto const& predicate_name : predicates) {
          if (auto predicate = all_predicates.get(predicate_name)) {
            make_edge(predicate->sender(), it->second.predicate_port());
            continue;
          }
          throw std::runtime_error(std::format(
            "A non-existent filter with the name '{}' was specified for {}", predicate_name, name));
        }
      }
      return result;
    }

    // Keep each unfold's inputs together: only their most-derived cell parents the children
    // and receives the unfold flush. Finalization resolves that parent on each applicable branch.
    index_router::unfold_data unfold_layers(declared_unfolds const& unfolds)
    {
      index_router::unfold_data result;
      result.reserve(unfolds.size());

      using phlex::experimental::identifier;
      for (auto const& [name, n] : unfolds) {
        index_router::unfold_layer_spec spec{
          .name = name,
          .input_layers =
            std::views::transform(
              n->input(), [](auto const& input) -> identifier const& { return input.layer; }) |
            std::ranges::to<std::vector>(),
          .output_layer = identifier{n->child_layer()}};
        result.push_back(std::move(spec));
      }
      return result;
    }
  }

  framework_graph framework_graph::with_default_driver(std::string stage, int const max_parallelism)
  {
    return framework_graph{driver_mode::default_driver, std::move(stage), max_parallelism};
  }

  framework_graph framework_graph::without_driver(std::string stage, int const max_parallelism)
  {
    return framework_graph{driver_mode::deferred_driver, std::move(stage), max_parallelism};
  }

  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  framework_graph::framework_graph(driver_mode const mode,
                                   std::string stage,
                                   int const max_parallelism) :
    stage_{std::move(stage)},
    parallelism_limit_{static_cast<std::size_t>(max_parallelism)},
    src_{graph_,
         [this, seen_job = false](tbb::flow_control& fc) mutable -> ready_flushes_then_emit {
           assert(driver_);
           if (auto item = (*driver_)()) {
             auto const& index_to_process = *item;
             if (not index_to_process->has_parent()) {
               // The following exchange returns false (while replacing the value of seen_job
               // with true) the first time a job is seen.
               if (std::exchange(seen_job, true)) {
                 throw std::runtime_error(
                   "The driver emitted a second job-layer data cell. Only one job-layer data cell "
                   "is supported per graph execution. Emit the job once and yield subsequent data "
                   "cells as descendants of that job.");
               }
             }
             return {.ready_flushes = cell_tracker_->start_data_cell(index_to_process),
                     .index_to_emit = index_to_process};
           }
           fc.stop();
           return {};
         }},
    index_router_{graph_},
    index_receiver_{graph_,
                    tbb::flow::unlimited,
                    [this](ready_flushes_then_emit const& input) -> data_cell_index_ptr {
                      auto const& [ready_flushes, index_to_emit] = input;
                      return index_router_.route(index_to_emit, ready_flushes);
                    }},
    hierarchy_node_{graph_,
                    tbb::flow::unlimited,
                    [this](data_cell_index_ptr const& index) -> tbb::flow::continue_msg {
                      hierarchy_.increment_count(index);
                      return {};
                    }},
    driver_mode_{mode}
  {
    if (driver_mode_ == driver_mode::default_driver) {
      driver_.emplace([](framework_driver& driver) { driver.yield(data_cell_index::job()); });
    }

    spdlog::info("Number of worker threads: {}", max_allowed_parallelism::active_value());
  }

  void framework_graph::add_driver(driver_bundle bundle)
  {
    if (driver_mode_ != driver_mode::deferred_driver) {
      throw std::runtime_error(
        "Cannot configure framework_graph with a driver when not in deferred mode.");
    }
    if (driver_) {
      throw std::runtime_error("Driver has already been configured for framework_graph.");
    }
    if (!bundle.driver) {
      throw std::runtime_error("Cannot configure framework_graph with an empty driver.");
    }
    fixed_hierarchy_ = std::move(bundle.hierarchy);
    driver_.emplace(std::move(bundle.driver));
  }

  framework_graph::~framework_graph()
  {
    if (shutdown_on_error_ and cell_tracker_) {
      // When in an error state, we need to pop the layer stack and wait for any tasks to finish.
      auto remaining_flushes = cell_tracker_->end_job();
      index_router_.drain(remaining_flushes);
      graph_.wait_for_all();
    }
    spdlog::info("{}", hierarchy_.to_string());
  }

  std::size_t framework_graph::seen_cell_count(std::string const& layer_name,
                                               bool const missing_ok) const
  {
    return hierarchy_.count_for(phlex::experimental::layer_path(layer_name), missing_ok);
  }

  std::size_t framework_graph::execution_count(std::string const& node_name) const
  {
    return nodes_.execution_count(node_name);
  }

  void framework_graph::execute()
  {
    if (!driver_) {
      throw std::runtime_error("No driver configured for framework_graph.");
    }

    try {
      finalize();
      run();
    } catch (std::exception const& e) {
      driver_->stop();

      spdlog::error(e.what());
      shutdown_on_error_ = true;
      throw;
    } catch (...) {
      driver_->stop();
      spdlog::error("Unknown exception during graph execution");
      shutdown_on_error_ = true;
      throw;
    }
  }

  void framework_graph::run()
  {
    src_.activate();
    graph_.wait_for_all();

    // Now back out of all remaining layers
    assert(cell_tracker_);
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
    index_router_.drain(cell_tracker_->end_job());
    graph_.wait_for_all();
  }

  void framework_graph::throw_if_registration_errors() const
  {
    if (registration_errors_.empty()) {
      return;
    }
    throw std::runtime_error(
      fmt::format("\nConfiguration errors:\n{}", bulleted_list(registration_errors_)));
  }

  void framework_graph::make_filter_edges()
  {
    // Filter and routing catalogs identify consumers by name, not by their node kind.
    std::map<std::string, std::size_t> name_counts;
    std::set<std::string> filtered_names;
    auto collect_names = [&]<typename Nodes>(Nodes const& nodes) {
      for (auto const& [name, node] : nodes) {
        ++name_counts[name];
        if (not node->when().empty()) {
          filtered_names.insert(name);
        }
      }
    };
    collect_names(nodes_.predicates);
    collect_names(nodes_.observers);
    collect_names(nodes_.outputs);
    collect_names(nodes_.folds);
    collect_names(nodes_.unfolds);
    collect_names(nodes_.transforms);
    for (auto const& name : filtered_names) {
      if (name_counts.at(name) > 1u) {
        throw std::runtime_error(std::format(
          "Filtered node '{}' shares its name with another node. Names must be unique across "
          "consumer kinds when filtering is configured.",
          name));
      }
    }

    // Create filters for predicates and connect them to their consumers
    filters_.merge(
      internal_edges_for_predicates(graph_, nodes_.predicates, nodes_.predicates, stage_));
    filters_.merge(
      internal_edges_for_predicates(graph_, nodes_.predicates, nodes_.observers, stage_));
    filters_.merge(
      internal_edges_for_predicates(graph_, nodes_.predicates, nodes_.outputs, stage_));
    filters_.merge(internal_edges_for_predicates(graph_, nodes_.predicates, nodes_.folds, stage_));
    filters_.merge(
      internal_edges_for_predicates(graph_, nodes_.predicates, nodes_.unfolds, stage_));
    filters_.merge(
      internal_edges_for_predicates(graph_, nodes_.predicates, nodes_.transforms, stage_));
  }

  void framework_graph::make_bookkeeping_edges()
  {
    // Connect the driver node to the index router, which forwards the index to index-set nodes.
    // The hierarchy node is a node that counts how many data cells have been seen for each layer.
    // This information is reported at the end of the job.
    make_edge(src_, index_receiver_);
    make_edge(index_receiver_, hierarchy_node_);
    make_edge(index_router_.unfold_index_receiver(), hierarchy_node_);

    for (auto const& node : nodes_.unfolds | std::views::values) {
      make_edge(node->output_index_port(), index_router_.unfold_index_receiver());
      make_edge(node->flush_sender(), index_router_.unfold_flush_receiver());
    }
  }

  void framework_graph::finalize()
  {
    throw_if_registration_errors();
    cell_tracker_.emplace(fixed_hierarchy_.layer_paths());
    make_filter_edges();
    make_bookkeeping_edges();

    auto [provider_input_ports, multilayer_join_index_ports] =
      make_computational_edges(nodes_, filters_, graph_, stage_);

    // Index-router finalization makes edges between the index-set nodes and the provider nodes.
    index_router_.finalize(graph_,
                           fixed_hierarchy_.layer_paths(),
                           unfold_layers(nodes_.unfolds),
                           std::move(provider_input_ports),
                           multilayer_join_index_ports);
  }
}
