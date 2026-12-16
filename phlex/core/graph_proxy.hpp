#ifndef PHLEX_CORE_GRAPH_PROXY_HPP
#define PHLEX_CORE_GRAPH_PROXY_HPP

#include "phlex/concurrency.hpp"
#include "phlex/core/concepts.hpp"
#include "phlex/core/detail/make_node_name.hpp"
#include "phlex/core/glue.hpp"
#include "phlex/core/node_catalog.hpp"
#include "phlex/core/registrar.hpp"
#include "phlex/metaprogramming/delegate.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/node_name.hpp"

#include <oneapi/tbb/flow_graph.h>

#include <concepts>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace phlex {
  class configuration;
}

namespace phlex::detail {
  struct graph_registration_bundle {
    // Non-owning references to framework-owned resources; this is a short-lived struct.
    // NOLINTBEGIN(cppcoreguidelines-avoid-const-or-ref-data-members)
    configuration const& config;
    tbb::flow::graph& graph;
    phlex::experimental::identifier const& stage;
    node_catalog& nodes;
    resource_catalog& resources;
    std::vector<std::string>& registration_errors;
    // NOLINTEND(cppcoreguidelines-avoid-const-or-ref-data-members)
  };

  // ==============================================================================
  // Registering user functions

  /// @brief Proxy for registering algorithm nodes in a processing graph.
  ///
  /// Passed to user plugin entry points by the framework. Use the registration
  /// methods to attach user algorithms to the graph. Users never construct
  /// this type directly.
  template <typename T>
  class graph_proxy {
  public:
    template <typename>
    friend class graph_proxy;

    graph_proxy(configuration const& config,
                tbb::flow::graph& g,
                phlex::experimental::identifier stage,
                node_catalog& nodes,
                std::vector<std::string>& errors,
                resource_catalog& resources)
      requires(not is_bound_object<T>);

    /// @brief Binds a user algorithm object of type @p U to this proxy.
    ///
    /// Constructs an instance of @p U forwarding @p args to its constructor.
    /// Returns a new proxy through which member functions of that object may
    /// be registered as algorithm nodes.
    template <typename U, typename... Args>
    graph_proxy<U> make(Args&&... args) const
      requires(not is_bound_object<T>);

    // In the registration methods below, 'f' is a by-value sink: it is ultimately
    // moved into algorithm_bits.  The clang-tidy warning to take it by const
    // reference is a false positive.

    /// @brief Registers a fold algorithm node.
    ///
    /// Accumulators are the leading non-const lvalue-reference parameters of @p f.
    /// Input selectors correspond to the remaining product parameters in declaration order.
    /// Calls follow the deepest eligible input cells on a common ancestor chain.
    /// The @p partition must be a strict ancestor of those cells, but may share a layer
    /// with an ancestor input. Existing eligible partitions with no invocation cells
    /// still emit their initialized accumulator.
    template <typename... InitArgs>
    auto fold(std::string_view name,
              is_fold_like auto f, // NOLINT(performance-unnecessary-value-param)
              concurrency c = concurrency::serial,
              std::string partition = "job",
              InitArgs&&... init_args) const;

    /// @brief Registers an observer node.
    auto observe(std::string_view name,
                 is_observer_like auto f, // NOLINT(performance-unnecessary-value-param)
                 concurrency c = concurrency::serial) const;

    /// @brief Registers a predicate node.
    auto predicate(std::string_view name,
                   is_predicate_like auto f, // NOLINT(performance-unnecessary-value-param)
                   concurrency c = concurrency::serial) const;

    /// @brief Registers a provider node.
    auto provide(std::string_view name,
                 is_provider_like auto f, // NOLINT(performance-unnecessary-value-param)
                 concurrency c = concurrency::serial) const;

    /// @brief Registers a transform node.
    auto transform(std::string_view name,
                   is_transform_like auto f, // NOLINT(performance-unnecessary-value-param)
                   concurrency c = concurrency::serial) const;

    /// @brief Registers a translator node.
    auto translate(std::string_view name,
                   is_translator_like auto f, // NOLINT(performance-unnecessary-value-param)
                   concurrency c = concurrency::serial) const;

    /// @brief Registers an unfold node, which creates child data cells from one parent.
    ///
    /// For each parent data cell, an @p Unfolder is constructed from the products selected
    /// by @c input_family(...), in the order of its constructor parameters.  Starting from
    /// @c Unfolder::initial_value(), the node then repeatedly calls @p pred with the current
    /// value and, while it returns @c true, calls the generator @p unf, which returns a
    /// @c std::pair of the next value and the product for a new child data cell.  Each call of
    /// @p pred and @p unf may take the @p Unfolder as its first argument (for example,
    /// member-function pointers).  @p unf may also take the child's @c data_cell_index after
    /// the value.
    ///
    /// Children are numbered from 0 for each parent and placed in @p destination_data_layer.
    /// A parent may have no children. All input selectors must name a data layer, but
    /// may select different layers on a common ancestor chain. The deepest selected
    /// input cell is the parent; higher-layer inputs come from its nearest matching
    /// ancestors.
    ///
    /// @param name                    Algorithm name.
    /// @param pred                    Predicate: returns whether to create another child.
    /// @param unf                     Generator: creates the next child's product.
    /// @param destination_data_layer  Name of the child data layer.
    /// @param c                       Maximum number of parents unfolded at the same time.
    template <typename Unfolder>
    auto unfold(std::string_view name,
                is_predicate_like auto pred,
                auto unf,
                std::string destination_data_layer,
                concurrency c = concurrency::serial) const;

    /// @brief Registers a source (used by the framework to create provider nodes)
    template <std::derived_from<source> Source, typename... Args>
    void add_source(std::string_view name, Args&&... args) const
      requires(not is_bound_object<T>);

    /// @brief Registers an output node.
    auto output(std::string_view name,
                is_output_like auto f,
                concurrency c = concurrency::serial) const;

  protected:
    /// @brief Qualifies @p name with this proxy's configured plugin label, if any.
    phlex::experimental::node_name make_node_name(std::string_view name) const;

    template <template <typename> typename Proxy, typename U, typename... Args>
    Proxy<U> bind_to(Args&&... args) const
      requires(not is_bound_object<T>);

    graph_proxy(configuration const* config,
                tbb::flow::graph& g,
                phlex::experimental::identifier stage,
                node_catalog& nodes,
                std::shared_ptr<T> bound_obj,
                std::vector<std::string>& errors,
                resource_catalog& resources)
      requires(is_bound_object<T>);

  private:
    glue<T> create_glue(bool use_bound_object = true) const;

    configuration const* config_;
    // Non-owning references to framework-owned resources; graph_proxy<T> is a
    // short-lived builder.
    // NOLINTBEGIN(cppcoreguidelines-avoid-const-or-ref-data-members)
    tbb::flow::graph& graph_;
    node_catalog& nodes_;
    // NOLINTEND(cppcoreguidelines-avoid-const-or-ref-data-members)
    phlex::experimental::identifier stage_;
    std::shared_ptr<T> bound_obj_;
    std::vector<std::string>& errors_; // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
    resource_catalog& resources_;      // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
  };

  template <typename T>
  graph_proxy<T>::graph_proxy(configuration const& config,
                              tbb::flow::graph& g,
                              phlex::experimental::identifier stage,
                              node_catalog& nodes,
                              std::vector<std::string>& errors,
                              resource_catalog& resources)
    requires(not is_bound_object<T>)
    :
    config_{&config},
    graph_{g},
    nodes_{nodes},
    stage_{std::move(stage)},
    errors_{errors},
    resources_{resources}
  {
  }

  template <typename T>
  phlex::experimental::node_name graph_proxy<T>::make_node_name(std::string_view name) const
  {
    return phlex::experimental::internal::make_node_name(config_, name);
  }

  template <typename T>
  template <typename U, typename... Args>
  graph_proxy<U> graph_proxy<T>::make(Args&&... args) const
    requires(not is_bound_object<T>)
  {
    return bind_to<graph_proxy, U>(std::forward<Args>(args)...);
  }

  template <typename T>
  template <typename... InitArgs>
  auto graph_proxy<T>::fold(std::string_view name,
                            is_fold_like auto f,
                            concurrency c,
                            std::string partition,
                            InitArgs&&... init_args) const
  {
    return create_glue().fold(
      name, std::move(f), c, std::move(partition), std::forward<InitArgs>(init_args)...);
  }

  template <typename T>
  auto graph_proxy<T>::observe(std::string_view name, is_observer_like auto f, concurrency c) const
  {
    return create_glue().observe(name, std::move(f), c);
  }

  template <typename T>
  auto graph_proxy<T>::predicate(std::string_view name,
                                 is_predicate_like auto f,
                                 concurrency c) const
  {
    return create_glue().predicate(name, std::move(f), c);
  }

  template <typename T>
  auto graph_proxy<T>::provide(std::string_view name, is_provider_like auto f, concurrency c) const
  {
    return create_glue().provide(name, std::move(f), c);
  }

  template <typename T>
  auto graph_proxy<T>::transform(std::string_view name,
                                 is_transform_like auto f,
                                 concurrency c) const
  {
    return create_glue().transform(name, std::move(f), c);
  }

  template <typename T>
  auto graph_proxy<T>::translate(std::string_view name,
                                 is_translator_like auto f,
                                 concurrency c) const
  {
    return create_glue().translate(name, std::move(f), c);
  }

  template <typename T>
  template <typename Unfolder>
  auto graph_proxy<T>::unfold(std::string_view name,
                              is_predicate_like auto pred,
                              auto unf,
                              std::string destination_data_layer,
                              concurrency c) const
  {
    return glue<Unfolder>{graph_, stage_, nodes_, nullptr, errors_, resources_, config_}.unfold(
      name, std::move(pred), std::move(unf), c, std::move(destination_data_layer));
  }

  template <typename T>
  template <std::derived_from<source> Source, typename... Args>
  void graph_proxy<T>::add_source(std::string_view name, Args&&... args) const
    requires(not is_bound_object<T>)
  {
    // The bound object is created when invoking add_source<Source>(...), so we explicitly indicate that
    // no bound object should be used in the create_glue(...) call.
    return create_glue(false).template add_source<Source>(name, std::forward<Args>(args)...);
  }

  template <typename T>
  auto graph_proxy<T>::output(std::string_view name, is_output_like auto f, concurrency c) const
  {
    return create_glue().output(name, std::move(f), c);
  }

  template <typename T>
  template <template <typename> typename Proxy, typename U, typename... Args>
  Proxy<U> graph_proxy<T>::bind_to(Args&&... args) const
    requires(not is_bound_object<T>)
  {
    return Proxy<U>{config_,
                    graph_,
                    stage_,
                    nodes_,
                    std::make_shared<U>(std::forward<Args>(args)...),
                    errors_,
                    resources_};
  }

  template <typename T>
  graph_proxy<T>::graph_proxy(configuration const* config,
                              tbb::flow::graph& g,
                              phlex::experimental::identifier stage,
                              node_catalog& nodes,
                              std::shared_ptr<T> bound_obj,
                              std::vector<std::string>& errors,
                              resource_catalog& resources)
    requires(is_bound_object<T>)
    :
    config_{config},
    graph_{g},
    nodes_{nodes},
    stage_{std::move(stage)},
    bound_obj_{std::move(bound_obj)},
    errors_{errors},
    resources_{resources}
  {
  }

  template <typename T>
  glue<T> graph_proxy<T>::create_glue(bool use_bound_object) const
  {
    return glue{graph_,
                stage_,
                nodes_,
                (use_bound_object ? bound_obj_ : nullptr),
                errors_,
                resources_,
                config_};
  }
}

#endif // PHLEX_CORE_GRAPH_PROXY_HPP
