#ifndef PHLEX_CORE_REGISTRATION_API_HPP
#define PHLEX_CORE_REGISTRATION_API_HPP

#include "phlex/concurrency.hpp"
#include "phlex/core/concepts.hpp"
#include "phlex/core/detail/make_node_name.hpp"
#include "phlex/core/fold_node.hpp"
#include "phlex/core/node_catalog.hpp"
#include "phlex/core/observer_node.hpp"
#include "phlex/core/predicate_node.hpp"
#include "phlex/core/provider_node.hpp"
#include "phlex/core/resource_api.hpp"
#include "phlex/core/transform_node.hpp"
#include "phlex/core/unfold_node.hpp"
#include "phlex/core/upstream_predicates.hpp"
#include "phlex/export/core.hpp"
#include "phlex/metaprogramming/delegate.hpp"
#include "phlex/metaprogramming/type_deduction.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/model/product_specification.hpp"

#include <gsl/pointers>

#include <array>
#include <concepts>
#include <cstddef>
#include <memory>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

namespace phlex {
  class configuration;
}

namespace phlex::detail {

  template <typename T>
  concept selector_or_resource = is_product_selector<T> || is_resource<T>;

  template <typename Split, typename... Args>
  auto partition_selectors_and_resources(Args&&... args)
  {
    auto all = std::forward_as_tuple(std::forward<Args>(args)...);
    auto selectors = [&all]<std::size_t... Is>(std::index_sequence<Is...>) {
      return std::array<product_selector, Split::number_selectors>{std::move(std::get<Is>(all))...};
    }(std::make_index_sequence<Split::number_selectors>{});
    auto resources = [&all]<std::size_t... Is>(std::index_sequence<Is...>) {
      return
        typename Split::resources_type{std::move(std::get<Is + Split::number_selectors>(all))...};
    }(std::make_index_sequence<Split::number_resources>{});
    return std::pair{std::move(selectors), std::move(resources)};
  }

  // ====================================================================================
  // Registration API

  template <template <typename...> typename HOF, typename NodePtr, typename AlgorithmBits>
  class registration_api {
    using input_parameter_types = AlgorithmBits::input_parameter_types;
    static constexpr auto num_inputs = AlgorithmBits::number_inputs;

    static_assert(num_inputs > 0, "input_family requires at least one product selector.");

  public:
    registration_api(configuration const* config,
                     std::string_view name,
                     identifier const& stage,
                     AlgorithmBits alg,
                     concurrency c,
                     tbb::flow::graph& g,
                     node_catalog& nodes,
                     std::vector<std::string>& errors,
                     resource_catalog& resources) :
      config_{config},
      name_{make_node_name(config, name)},
      stage_{stage},
      alg_{std::move(alg)},
      concurrency_{c},
      graph_{g},
      registrar_{nodes.registrar_for<NodePtr>(errors)},
      resources_{resources}
    {
    }

    template <std::size_t NProducts, typename... Resources>
    auto input_family(std::array<product_selector, NProducts> input_args, std::tuple<Resources...>)
    {
      static_assert((is_resource<Resources> && ...),
                    "The second argument to input_family(...) must be a tuple of resources.");
      static_assert(num_inputs == NProducts + sizeof...(Resources),
                    "The number of function parameters is not the same as the number of specified "
                    "input arguments.");

      populate_types<boost::mp11::mp_take_c<input_parameter_types, NProducts>>(input_args);

      using node_type = HOF<AlgorithmBits, internal::resource_type_t<Resources>...>;
      static constexpr auto num_outputs = node_type::number_output_products;

      if constexpr (num_outputs == 0ull) {
        registrar_.set_creator([this, inputs = std::move(input_args)](
                                 auto predicates, auto const& /* output_product_suffixes */) {
          return std::make_unique<node_type>(std::move(name_),
                                             concurrency_.value,
                                             std::move(predicates),
                                             graph_,
                                             std::move(alg_),
                                             std::vector(std::from_range, std::move(inputs)),
                                             resources_);
        });
      } else {
        registrar_.set_creator(
          [this, inputs = std::move(input_args)](auto predicates, auto output_product_suffixes) {
            return std::make_unique<node_type>(std::move(name_),
                                               stage_,
                                               concurrency_.value,
                                               std::move(predicates),
                                               graph_,
                                               std::move(alg_),
                                               std::vector(std::from_range, std::move(inputs)),
                                               std::move(output_product_suffixes),
                                               resources_);
          });
      }
      return upstream_predicates<NodePtr, num_outputs>{std::move(registrar_), config_};
    }

    auto input_family(std::array<product_selector, num_inputs> input_args)
    {
      return input_family(std::move(input_args), std::tuple<>{});
    }

    // These values are moved into registration state; clang-tidy incorrectly reports the
    // by-value parameters as unnecessary copies.
    auto input_family(
      product_selector first_selector,              // NOLINT(performance-unnecessary-value-param)
      selector_or_resource auto... additional_args) // NOLINT(performance-unnecessary-value-param)
    {
      using split = resource_split<decltype(first_selector), decltype(additional_args)...>;
      static_assert(split::resources_are_last,
                    "All resource<T> arguments to input_family(...) must follow the "
                    "product_selector arguments.");
      static_assert(num_inputs == split::number_selectors + split::number_resources,
                    "The number of function parameters is not the same as the number of specified "
                    "input arguments.");

      auto [selectors, resources] = partition_selectors_and_resources<split>(
        std::move(first_selector), std::move(additional_args)...);
      return input_family(std::move(selectors), std::move(resources));
    }

  private:
    configuration const* config_;
    node_name name_;
    // NOLINTNEXTLINE(cppcoreguidelines-avoid-const-or-ref-data-members)
    identifier const& stage_;
    AlgorithmBits alg_;
    concurrency concurrency_;
    // Non-owning reference to the TBB graph; this class is a short-lived registration builder.
    tbb::flow::graph& graph_; // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
    registrar<NodePtr> registrar_;
    resource_catalog& resources_; // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
  };

  template <template <typename...> typename HOF, typename NodePtr, typename AlgorithmBits>
  auto make_registration(configuration const* config,
                         std::string_view name,
                         identifier const& stage,
                         AlgorithmBits alg,
                         concurrency c,
                         tbb::flow::graph& g,
                         node_catalog& nodes,
                         std::vector<std::string>& errors,
                         resource_catalog& resources)
  {
    return registration_api<HOF, NodePtr, AlgorithmBits>{
      config, name, stage, std::move(alg), c, g, nodes, errors, resources};
  }

  // ====================================================================================
  // Provider API

  // Non-owning handle for a provider's execution count.
  // Valid only while the stage's graph exists.
  class provider_handle {
  public:
    explicit provider_handle(provider_node const& node) : node_{&node} {}
    std::size_t execution_count() const noexcept { return node_->num_calls(); }

  private:
    gsl::not_null<provider_node const*> node_;
  };

  template <typename AlgorithmBits>
  class [[nodiscard]] provider_api {
  public:
    provider_api(configuration const* config,
                 identifier const& stage,
                 AlgorithmBits alg,
                 concurrency c,
                 tbb::flow::graph& g,
                 node_catalog& nodes,
                 resource_catalog& resources) :
      config_{config},
      stage_{stage},
      alg_{std::move(alg)},
      concurrency_{c},
      graph_{g},
      providers_{nodes.providers},
      resources_{resources}
    {
    }

    provider_api(provider_api const&) = delete;
    provider_api(provider_api&&) = default;
    provider_api& operator=(provider_api const&) = delete;
    provider_api& operator=(provider_api&&) = delete;
    ~provider_api() = default;

    /// @brief Selects the index layer and declares resources passed after the index.
    template <typename T, typename... Resources>
      requires std::constructible_from<identifier, T>
    auto index_set(T&& layer, resource<Resources>...)
    {
      using split = resource_split<resource<Resources>...>;
      static_assert(
        AlgorithmBits::number_inputs == 1 + split::number_resources,
        "Declare one resource in index_set(...) for each provider parameter after the index.");
      return provider_output_api<Resources...>{std::move(*this),
                                               identifier{std::forward<T>(layer)}};
    }

  private:
    configuration const* config_;
    // NOLINTNEXTLINE(cppcoreguidelines-avoid-const-or-ref-data-members)
    identifier const& stage_;
    AlgorithmBits alg_;
    concurrency concurrency_;
    // Non-owning reference to the TBB graph; this class is a short-lived registration builder.
    tbb::flow::graph& graph_;     // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
    provider_nodes& providers_;   // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
    resource_catalog& resources_; // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)

    template <typename... Resources>
    class [[nodiscard]] provider_output_api {
    public:
      provider_output_api(provider_api&& provider, identifier layer) :
        provider_{std::move(provider)}, layer_{std::move(layer)}
      {
      }

      provider_output_api(provider_output_api const&) = delete;
      provider_output_api(provider_output_api&&) = default;
      provider_output_api& operator=(provider_output_api const&) = delete;
      provider_output_api& operator=(provider_output_api&&) = delete;
      ~provider_output_api() = default;

      /// @brief Declares the data product delivered by this provider.
      ///
      /// @param creator       Product creator recorded for the product, as matched by
      ///                      @c product_selector::creator.
      /// @param suffix        Suffix recorded for the product.
      /// @param stage         Stage recorded for the product.  The default, @c "CURRENT",
      ///                      is replaced by the stage configured for the job.
      /// @param location      Automatically captures the call site for diagnostics;
      ///                      users need not specify this argument.
      /// @return A non-owning handle for execution counts, valid while the graph exists.
      auto output_product(node_name creator,
                          phlex::experimental::suffix_t suffix,
                          identifier stage = identifier{"CURRENT"},
                          std::source_location location = std::source_location::current())
      {
        using namespace phlex::experimental;

        // "CURRENT" is special and means "use the stage configured for this program execution."
        if (stage == identifier{"CURRENT"}) {
          stage = provider_.stage_;
        }

        using return_type_t = return_type<typename AlgorithmBits::algorithm_type>;
        product_specification output_spec(
          std::move(creator), std::move(suffix), make_type_id<return_type_t>());

        provider_.providers_.push_back(std::make_unique<explicit_provider_node<Resources...>>(
          provider_.graph_,
          provider_.concurrency_.value,
          provider_.resources_,
          provider_.alg_.release_algorithm(),
          provider_origin{.plugin_label =
                            std::optional<identifier>{plugin_label(provider_.config_)},
                          .source_name = {},
                          .location = location},
          std::move(output_spec),
          std::move(layer_),
          std::move(stage)));
        return provider_handle{*provider_.providers_.back()};
      }

    private:
      provider_api provider_;
      identifier layer_;
    };
  };

  // ====================================================================================
  // Fold API

  template <typename AlgorithmBits, typename... InitArgs>
  class fold_api {
    using init_tuple = std::tuple<InitArgs...>;
    using input_parameter_types = skip_first_type<typename AlgorithmBits::input_parameter_types>;
    using result_type =
      std::decay_t<std::tuple_element_t<0, typename AlgorithmBits::input_parameter_types>>;

    static constexpr auto num_inputs = AlgorithmBits::number_inputs;
    static constexpr auto num_outputs = number_types<result_type>; // For now

    static_assert(num_inputs > 1,
                  "A fold algorithm requires the accumulator and at least one data product.");

  public:
    fold_api(configuration const* config,
             std::string_view name,
             identifier const& stage,
             AlgorithmBits alg,
             concurrency c,
             tbb::flow::graph& g,
             node_catalog& nodes,
             std::vector<std::string>& errors,
             resource_catalog& resources,
             std::string partition,
             InitArgs&&... init_args) :
      config_{config},
      name_{make_node_name(config, name)},
      stage_{stage},
      alg_{std::move(alg)},
      concurrency_{c},
      graph_{g},
      partition_{std::move(partition)},
      init_{std::forward<InitArgs>(init_args)...},
      registrar_{nodes.registrar_for<fold_ptr>(errors)},
      resources_{resources}
    {
    }

    template <std::size_t NProducts, typename... Resources>
    auto input_family(std::array<product_selector, NProducts> input_args, std::tuple<Resources...>)
    {
      static_assert(NProducts >= 1,
                    "A fold requires at least one data product in addition to the accumulator.");
      static_assert((is_resource<Resources> && ...),
                    "The second argument to input_family(...) must be a tuple of resources.");
      static_assert(
        num_inputs - 1 == NProducts + sizeof...(Resources),
        "The number of product selectors and resources specified to input_family(...) must match "
        "the number of data products and resources expected by the fold algorithm. The first "
        "parameter of a fold algorithm is always the accumulator, followed by one or more data "
        "products, followed by any resources required by the algorithm.");

      using product_parameter_types = boost::mp11::mp_take_c<input_parameter_types, NProducts>;
      populate_types<product_parameter_types>(input_args);

      registrar_.set_creator(
        [this, inputs = std::move(input_args)](auto predicates, auto output_product_suffixes) {
          return std::make_unique<
            fold_node<AlgorithmBits, init_tuple, internal::resource_type_t<Resources>...>>(
            std::move(name_),
            stage_,
            concurrency_.value,
            std::move(predicates),
            graph_,
            std::move(alg_),
            std::move(init_),
            std::vector(std::from_range, std::move(inputs)),
            std::move(output_product_suffixes),
            std::move(partition_),
            resources_);
        });
      return upstream_predicates<fold_ptr, num_outputs>{std::move(registrar_), config_};
    }

    auto input_family(std::array<product_selector, num_inputs - 1> input_args)
    {
      return input_family(std::move(input_args), std::tuple<>{});
    }

    // These values are moved into registration state; clang-tidy incorrectly reports the
    // by-value parameters as unnecessary copies.
    auto input_family(
      product_selector first_selector,              // NOLINT(performance-unnecessary-value-param)
      selector_or_resource auto... additional_args) // NOLINT(performance-unnecessary-value-param)
    {
      using split = resource_split<decltype(first_selector), decltype(additional_args)...>;
      static_assert(split::resources_are_last,
                    "All resource<T> arguments to input_family(...) must follow the "
                    "product_selector arguments.");
      static_assert(num_inputs - 1 == split::number_selectors + split::number_resources,
                    "The number of function parameters is not the same as the number of specified "
                    "input arguments.");

      auto [selectors, resources] = partition_selectors_and_resources<split>(
        std::move(first_selector), std::move(additional_args)...);
      return input_family(std::move(selectors), std::move(resources));
    }

  private:
    configuration const* config_;
    node_name name_;
    // NOLINTNEXTLINE(cppcoreguidelines-avoid-const-or-ref-data-members)
    identifier const& stage_;
    AlgorithmBits alg_;
    concurrency concurrency_;
    // Non-owning reference to the TBB graph; this class is a short-lived registration builder.
    tbb::flow::graph& graph_; // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
    std::string partition_;
    init_tuple init_;
    registrar<fold_ptr> registrar_;
    resource_catalog& resources_; // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
  };

  // ====================================================================================
  // Unfold API

  template <typename Object, typename Predicate, typename Unfold>
  class unfold_api {
    using all_input_parameter_types = constructor_parameter_types<Object>;

    static constexpr auto num_inputs = std::tuple_size_v<all_input_parameter_types>;
    static constexpr std::size_t num_outputs =
      std::tuple_size_v<skip_first_type<return_type<Unfold>>>;

    static_assert(num_inputs > 0, "input_family requires at least one product selector.");

    // TODO: Should maybe use some type of static assert, but not in a way that
    //        constrains the arguments of the Predicate and the Unfold to be the same.
    //
    // static_assert(
    //   std::same_as<function_parameter_types<Predicate>, function_parameter_types<Unfold>>);

  public:
    unfold_api(configuration const* config,
               std::string_view name,
               identifier const& stage,
               Predicate predicate,
               Unfold unfold,
               concurrency c,
               tbb::flow::graph& g,
               node_catalog& nodes,
               std::vector<std::string>& errors,
               resource_catalog& resources,
               std::string destination_data_layer) :
      config_{config},
      registrar_{nodes.registrar_for<unfold_ptr>(errors)},
      name_{make_node_name(config, name)},
      stage_{stage},
      concurrency_{c.value},
      graph_{g},
      predicate_{std::move(predicate)},
      unfold_{std::move(unfold)},
      destination_layer_{std::move(destination_data_layer)},
      resources_{resources}
    {
    }

    // The selectors configure Object's constructor while trailing resources configure Unfold.
    // TODO: Evaluate whether input_family(...) should apply only to the constructor and a
    // separate registration clause should declare resources for the unfold operation.
    template <std::size_t NProducts, typename... Resources>
    auto input_family(std::array<product_selector, NProducts> input_args, std::tuple<Resources...>)
    {
      static_assert((is_resource<Resources> && ...),
                    "The second argument to input_family(...) must be a tuple of resources.");
      static_assert(num_inputs == NProducts,
                    "The number of generator constructor parameters is not the same as the number "
                    "of specified product selectors.");

      using product_parameter_types = boost::mp11::mp_take_c<all_input_parameter_types, NProducts>;
      populate_types<product_parameter_types>(input_args);

      registrar_.set_creator([this, inputs = std::move(input_args)](auto upstream_predicates,
                                                                    auto output_product_suffixes) {
        return std::make_unique<
          unfold_node<Object, Predicate, Unfold, internal::resource_type_t<Resources>...>>(
          std::move(name_),
          stage_,
          concurrency_,
          std::move(upstream_predicates),
          graph_,
          std::move(predicate_),
          std::move(unfold_),
          std::vector(std::from_range, std::move(inputs)),
          std::move(output_product_suffixes),
          std::move(destination_layer_),
          resources_);
      });
      return upstream_predicates<unfold_ptr, num_outputs>{std::move(registrar_), config_};
    }

    auto input_family(std::array<product_selector, num_inputs> input_args)
    {
      return input_family(std::move(input_args), std::tuple<>{});
    }

    // These values are moved into registration state; clang-tidy incorrectly reports the
    // by-value parameters as unnecessary copies.
    auto input_family(
      product_selector first_selector,              // NOLINT(performance-unnecessary-value-param)
      selector_or_resource auto... additional_args) // NOLINT(performance-unnecessary-value-param)
    {
      using split = resource_split<decltype(first_selector), decltype(additional_args)...>;
      static_assert(
        num_inputs == split::number_selectors,
        "The number of generator constructor parameters is not the same as the number of "
        "specified input arguments.");
      static_assert(split::resources_are_last,
                    "All resource<T> arguments to input_family(...) must follow the "
                    "product_selector arguments.");

      auto [selectors, resources] = partition_selectors_and_resources<split>(
        std::move(first_selector), std::move(additional_args)...);
      return input_family(std::move(selectors), std::move(resources));
    }

  private:
    configuration const* config_;
    registrar<unfold_ptr> registrar_;
    node_name name_;
    // NOLINTNEXTLINE(cppcoreguidelines-avoid-const-or-ref-data-members)
    identifier const& stage_;
    std::size_t concurrency_;
    // Non-owning reference to the TBB graph; this class is a short-lived registration builder.
    tbb::flow::graph& graph_; // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
    Predicate predicate_;
    Unfold unfold_;
    std::string destination_layer_;
    resource_catalog& resources_; // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
  };

  // ====================================================================================
  // Output API

  class PHLEX_EXPORT_CORE output_api {
  public:
    output_api(registrar<declared_output_ptr> reg,
               configuration const* config,
               std::string_view name,
               tbb::flow::graph& g,
               internal::output_function_t&& f,
               concurrency c);

    void experimental_when(std::vector<std::string> predicates);

    void experimental_when(std::convertible_to<std::string> auto&&... names)
    {
      experimental_when({std::forward<decltype(names)>(names)...});
    }

  private:
    node_name name_;
    // Non-owning reference to the TBB graph; this class is a short-lived registration builder.
    tbb::flow::graph& graph_; // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
    internal::output_function_t ft_;
    concurrency concurrency_;
    registrar<declared_output_ptr> reg_;
  };
}

#endif // PHLEX_CORE_REGISTRATION_API_HPP
