include(CetMakeLibrary)
cet_register_export_set(SET_NAME phlex NAMESPACE phlex SET_DEFAULT)

add_subdirectory(metaprogramming)
add_subdirectory(utilities)
add_subdirectory(model)
add_subdirectory(core)

cet_make_library(
  LIBRARY_NAME
  phlex_module
  EXPORT_NAME
  module
  INTERFACE
  NO_SOURCE
  LIBRARIES
  Boost::boost
  Boost::json
  phlex::core
  phlex::configuration
)

cet_make_library(
  LIBRARY_NAME
  phlex_source
  EXPORT_NAME
  source
  INTERFACE
  NO_SOURCE
  LIBRARIES
  Boost::boost
  Boost::json
  phlex::core
  phlex::configuration
)

cet_make_library(
  LIBRARY_NAME
  phlex_resource
  EXPORT_NAME
  resource
  INTERFACE
  NO_SOURCE
  LIBRARIES
  Boost::boost
  Boost::json
  phlex::core
  phlex::configuration
)

cet_make_library(
  LIBRARY_NAME
  phlex_configuration_internal
  SHARED
  SOURCE
  configuration.cpp
  LIBRARIES
  PRIVATE
  Boost::json
  phlex::core
)
phlex_apply_symbol_visibility(phlex_configuration_internal)
phlex_apply_optimizations(phlex_configuration_internal)

cet_make_library(
  LIBRARY_NAME
  phlex_configuration
  EXPORT_NAME
  configuration
  INTERFACE
  NO_SOURCE
  LIBRARIES
  Boost::json
  phlex::core
  phlex_configuration_internal
)

add_subdirectory(app)

install(
  FILES
    concurrency.hpp
    configuration.hpp
    data_cell_index.hpp
    driver.hpp
    fixed_hierarchy.hpp
    handle.hpp
    index_generator.hpp
    module.hpp
    product_selector.hpp
    provider_bundle.hpp
    resource.hpp
    source.hpp
  DESTINATION include/phlex
)
install(FILES detail/plugin_macros.hpp DESTINATION include/phlex/detail)
