#ifndef PHLEX_MODULE_HPP
#define PHLEX_MODULE_HPP

#include "phlex/concurrency.hpp"
#include "phlex/configuration.hpp"
#include "phlex/core/graph_proxy.hpp"
#include "phlex/core/resource_api.hpp" // IWYU pragma: export
#include "phlex/detail/plugin_macros.hpp"
#include "phlex/model/node_name.hpp"

#include <string_view>
#include <utility>

namespace phlex::detail {
  template <typename T>
  class module_graph_proxy;

  namespace internal {
    template <typename T>
    phlex::experimental::node_name make_node_name(module_graph_proxy<T> const& proxy,
                                                  std::string_view name);
  }

  /// @brief Proxy for registering module algorithm nodes.
  ///
  /// Passed to @c PHLEX_REGISTER_ALGORITHMS plugin entry points. Provides
  /// access to fold, observe, output, predicate, transform, and unfold registration.
  /// Users never construct this type directly.
  template <typename T>
  class module_graph_proxy : graph_proxy<T> {
    using base = graph_proxy<T>;
    friend phlex::experimental::node_name internal::make_node_name<T>(
      module_graph_proxy<T> const& proxy, std::string_view name);

  public:
    using base::graph_proxy;

    template <typename U, typename... Args>
    module_graph_proxy<U> make(Args&&... args) const
      requires(not is_bound_object<T>)
    {
      return this->template bind_to<module_graph_proxy, U>(std::forward<Args>(args)...);
    }

    using base::fold;
    using base::observe;
    using base::output;
    using base::predicate;
    using base::transform;
    using base::unfold;
  };

  namespace internal {
    using module_creator_t = void(module_graph_proxy<void_tag> const&, configuration const&);

    template <typename T>
    phlex::experimental::node_name make_node_name(module_graph_proxy<T> const& proxy,
                                                  std::string_view name)
    {
      return proxy.make_node_name(name);
    }
  }
}

#define PHLEX_REGISTER_ALGORITHMS(...)                                                             \
  PHLEX_DETAIL_REGISTER_PLUGIN(                                                                    \
    phlex::detail::module_graph_proxy, create, create_module, __VA_ARGS__)

#endif // PHLEX_MODULE_HPP
