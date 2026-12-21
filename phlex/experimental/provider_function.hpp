#ifndef PHLEX_EXPERIMENTAL_PROVIDER_FUNCTION_HPP
#define PHLEX_EXPERIMENTAL_PROVIDER_FUNCTION_HPP

#include "phlex/data_cell_index.hpp"
#include "phlex/experimental/product.hpp"

#include <functional>

namespace phlex::experimental {
  // This implicit-provider construction API is experimental and may change before promotion.
  using provider_function = std::function<product_ptr(data_cell_index const&)>;
}

#endif // PHLEX_EXPERIMENTAL_PROVIDER_FUNCTION_HPP
