#ifndef PHLEX_MODEL_PRODUCT_STORE_FWD_HPP
#define PHLEX_MODEL_PRODUCT_STORE_FWD_HPP

// IWYU pragma: private, include "phlex/experimental/product_store.hpp"

#include <memory>

namespace phlex::experimental {
  class product_store;
  using product_store_const_ptr = std::shared_ptr<product_store const>;
  using product_store_ptr = std::shared_ptr<product_store>;
}

#endif // PHLEX_MODEL_PRODUCT_STORE_FWD_HPP
