#ifndef PHLEX_CORE_SOURCE_HPP
#define PHLEX_CORE_SOURCE_HPP

// IWYU pragma: private, include "phlex/source.hpp"

#include "phlex/core/product_selector.hpp"
#include "phlex/core/provider_bundle.hpp"
#include "phlex/export/core.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/index_generator.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/model/products.hpp"
#include "phlex/model/type_id.hpp"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace phlex::detail {

  /// @brief Base class for a factory of providers, which supply data products on demand.
  ///
  /// Register a source with @c add_source<T>(name, args...) in a @c PHLEX_REGISTER_SOURCE
  /// entry point.  For each algorithm input that no algorithm or explicit provider creates,
  /// the framework asks every source for providers with @c create_providers().
  class PHLEX_EXPORT_CORE source {
  public:
    virtual ~source() = default;

    /// @brief Returns providers for the products this source can supply that match the selector.
    ///
    /// Return all matching products without duplicates, or an empty vector if none match.
    /// Use @c product_selector::match(spec, layer, stage) to check the selector's criteria.
    /// The selector's @c "CURRENT" stage is replaced with the job's stage before the call.
    /// A bundle must advertise its actual stage and exact C++ type; it cannot use @c "CURRENT".
    /// Across all sources, at most one bundle may match an input.
    ///
    /// Repeated queries must be safe and consistent. Inputs independently selecting the same
    /// product from this source may share a provider node. A bundle for the same product must
    /// return equivalent values for each cell and use the same concurrency limit across queries.
    virtual provider_bundles create_providers(product_selector const&) = 0;

    /// @brief Yields the data cells this source holds.
    ///
    /// The framework does not call this function; a driver that lists the source in its
    /// @c uses_sources configuration may.  The default yields nothing.
    // Clang-tidy misdiagnoses the coroutine's generated promise_type access.
    // NOLINTNEXTLINE(readability-static-accessed-through-instance)
    virtual index_generator indices() { co_return; }
  };

  using source_ptr = std::unique_ptr<source>;

  struct registered_source {
    source_ptr instance;
    std::optional<identifier> plugin_label;
  };
  using source_map = std::map<std::string, registered_source>;
  using source_vector = std::vector<source const*>;
}

namespace phlex {
  using source = detail::source;
}

#endif // PHLEX_CORE_SOURCE_HPP
