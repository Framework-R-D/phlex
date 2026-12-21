#ifndef PHLEX_MODEL_FWD_HPP
#define PHLEX_MODEL_FWD_HPP

#include "phlex/model/data_cell_index_fwd.hpp" // IWYU pragma: export
#include "phlex/model/product_store_fwd.hpp"   // IWYU pragma: export

#include <memory>

namespace phlex {
  template <typename T>
  class handle;

  class fixed_hierarchy;
}

namespace phlex::detail {
  template <typename RT>
  class resumable_driver;
}

namespace phlex::detail {
  class data_layer_hierarchy;
  class data_cell_counts;
  using framework_driver = resumable_driver<data_cell_index_ptr>;

  using data_cell_counts_const_ptr = std::shared_ptr<data_cell_counts const>;
  using data_cell_counts_ptr = std::shared_ptr<data_cell_counts>;

}

namespace phlex::experimental {
  class data_product_concept;
  class data_product_concept_registry;
}

#endif // PHLEX_MODEL_FWD_HPP
