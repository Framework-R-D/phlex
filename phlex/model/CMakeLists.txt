cet_make_library(
  LIBRARY_NAME
  phlex_model
  SHARED
  SOURCE
  node_name.cpp
  detail/excerpt.cpp
  data_cell_counts.cpp
  data_cell_tracker.cpp
  flush_gate.cpp
  fixed_hierarchy.cpp
  data_layer_hierarchy.cpp
  data_cell_index.cpp
  identifier.cpp
  layer_path.cpp
  product_store.cpp
  products.cpp
  data_product_concept.cpp
  data_product_concept_registry.cpp
  product_specification.cpp
  reference_token.cpp
  association_columns.cpp
  LIBRARIES
  PUBLIC
  Boost::boost
  spdlog::spdlog
  fmt::fmt
  Microsoft.GSL::GSL
  TBB::tbb
  PRIVATE
  phlex::utilities
)

install(
  FILES
    node_name.hpp
    association.hpp
    association_columns.hpp
    index_generator.hpp
    fixed_hierarchy.hpp
    flush_messages.hpp
    fwd.hpp
    handle.hpp
    data_cell_counts.hpp
    data_cell_tracker.hpp
    flush_gate.hpp
    data_layer_hierarchy.hpp
    data_cell_index.hpp
    identifier.hpp
    layer_path.hpp
    product_specification.hpp
    product_store.hpp
    products.hpp
    reference_token.hpp
    type_id.hpp
    data_product_concept.hpp
    data_product_concept_registry.hpp
  DESTINATION include/phlex/model
)

target_include_directories(phlex_model PRIVATE ${PROJECT_SOURCE_DIR})
phlex_apply_symbol_visibility(phlex_model)
phlex_apply_optimizations(phlex_model)

phlex_make_internal_library(
  phlex_model
  LIBRARIES
  PUBLIC Boost::boost spdlog::spdlog fmt::fmt Microsoft.GSL::GSL TBB::tbb
  PRIVATE phlex_utilities_internal
)
add_library(phlex::model_internal ALIAS phlex_model_internal)

# Interface library
cet_make_library(
  LIBRARY_NAME
  phlex_model_int
  EXPORT_NAME
  model
  INTERFACE
  NO_SOURCE
  LIBRARIES
  phlex_model
  spdlog::spdlog
  TBB::tbb
)
