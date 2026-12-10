cet_make_library(
  LIBRARY_NAME
  phlex_core
  SHARED
  SOURCE
  bind_local_references.cpp
  concurrency.cpp
  consumer.cpp
  declared_fold.cpp
  declared_observer.cpp
  declared_output.cpp
  declared_predicate.cpp
  declared_transform.cpp
  declared_unfold.cpp
  detail/filter_impl.cpp
  detail/make_node_name.cpp
  detail/maybe_predicates.cpp
  detail/repeater_node.cpp
  filter.cpp
  framework_graph.cpp
  index_router.cpp
  input_arguments.cpp
  make_computational_edges.cpp
  message.cpp
  node_catalog.cpp
  producer_catalog.cpp
  product_selector.cpp
  provider_node.cpp
  registrar.cpp
  registration_api.cpp
  resource/entries.cpp
  LIBRARIES
  PUBLIC
  TBB::tbb
  Microsoft.GSL::GSL
  phlex::metaprogramming
  phlex::model
  phlex::utilities
  PRIVATE
  Boost::headers
  Boost::json
  fmt::fmt
  spdlog::spdlog
)

install(
  FILES
    bind_local_references.hpp
    concepts.hpp
    consumer.hpp
    declared_fold.hpp
    declared_observer.hpp
    declared_output.hpp
    declared_predicate.hpp
    declared_transform.hpp
    declared_unfold.hpp
    fold_join_node.hpp
    fold_node.hpp
    producer.hpp
    producer_catalog.hpp
    make_computational_edges.hpp
    filter.hpp
    framework_graph.hpp
    fwd.hpp
    glue.hpp
    graph_proxy.hpp
    input_arguments.hpp
    join_registration.hpp
    message.hpp
    multilayer_join_node.hpp
    index_router.hpp
    node_builder.hpp
    node_catalog.hpp
    observer_node.hpp
    predicate_node.hpp
    product_selector.hpp
    provider_node.hpp
    registrar.hpp
    registration_api.hpp
    reference_resolution.hpp
    resolved_association.hpp
    resource_api.hpp
    source.hpp
    transform_node.hpp
    unfold_node.hpp
    upstream_predicates.hpp
  DESTINATION include/phlex/core
)
install(FILES fold/send.hpp DESTINATION include/phlex/core/fold)
install(
  FILES
    resource/catalog.hpp
    resource/concepts.hpp
    resource/dependencies.hpp
    resource/entries.hpp
    resource/index_sequences.hpp
  DESTINATION include/phlex/core/resource
)
install(
  FILES
    detail/accumulator_node.hpp
    detail/filter_impl.hpp
    detail/make_node_name.hpp
    detail/maybe_predicates.hpp
    detail/repeater_node.hpp
    detail/unfold_adapters.hpp
  DESTINATION include/phlex/core/detail
)
target_include_directories(phlex_core PRIVATE ${PROJECT_SOURCE_DIR})
target_compile_definitions(phlex_core PUBLIC TBB_PREVIEW_FLOW_GRAPH_RESOURCE_LIMITING=1)
phlex_apply_symbol_visibility(phlex_core)
phlex_apply_optimizations(phlex_core)

# AppleClang 15.0 still treats std::views::join as experimental
if(
  CMAKE_CXX_COMPILER_ID STREQUAL "AppleClang"
  AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL "14.5"
)
  target_compile_options(phlex_core PRIVATE "-fexperimental-library")
endif()

phlex_make_internal_library(
  phlex_core
  LIBRARIES
  PUBLIC
  TBB::tbb
  Microsoft.GSL::GSL
  phlex::metaprogramming
  phlex_model_internal
  phlex_utilities_internal
  PRIVATE Boost::headers Boost::json fmt::fmt spdlog::spdlog
)
target_compile_definitions(
  phlex_core_internal
  INTERFACE TBB_PREVIEW_FLOW_GRAPH_RESOURCE_LIMITING=1
)
add_library(phlex::core_internal ALIAS phlex_core_internal)

# Interface library
cet_make_library(
  LIBRARY_NAME
  phlex_core_int
  EXPORT_NAME
  core
  INTERFACE
  NO_SOURCE
  LIBRARIES
  phlex_core
  phlex::metaprogramming
  phlex::model
  phlex::utilities
  Boost::json
  Microsoft.GSL::GSL
  TBB::tbb
)
