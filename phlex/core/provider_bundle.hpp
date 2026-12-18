#ifndef PHLEX_CORE_PROVIDER_BUNDLE_HPP
#define PHLEX_CORE_PROVIDER_BUNDLE_HPP

// IWYU pragma: private, include "phlex/provider_bundle.hpp"

#include "phlex/concurrency.hpp"
#include "phlex/export/core.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/model/products.hpp"

#include <functional>
#include <source_location>
#include <vector>

namespace phlex::experimental {
  // This implicit-provider construction API is experimental and may change before promotion.
  using provider_function = std::function<product_ptr(data_cell_index const&)>;
}

namespace phlex {
  /// @brief Description of one implicit provider, returned by @c source::create_providers().
  struct PHLEX_EXPORT_CORE provider_bundle {
    /// Called once per data cell of @c layer; wrap the product with
    /// @c experimental::product_for(value).
    experimental::provider_function provider_function;
    /// Maximum number of simultaneous calls of @c provider_function.
    concurrency max_concurrency;
    /// Creator, suffix and type of the product.
    experimental::product_specification spec;
    /// Data layer of the product.
    identifier layer;
    /// Stage of the product; must be a real stage name, not @c "CURRENT".
    identifier stage;
    /// Where the source constructed this bundle, for registration diagnostics.
    std::source_location location = std::source_location::current();
  };

  using provider_bundles = std::vector<provider_bundle>;
}

#endif // PHLEX_CORE_PROVIDER_BUNDLE_HPP
