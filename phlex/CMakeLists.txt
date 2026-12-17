include(CetMakeLibrary)
cet_register_export_set(SET_NAME phlex NAMESPACE phlex SET_DEFAULT)

add_subdirectory(metaprogramming)
add_subdirectory(utilities)
add_subdirectory(model)
add_subdirectory(core)

# Each registration role supplies the complete framework usage requirements.
# cetmodules exports phlex_<role> as phlex::<role>.
foreach(role IN ITEMS module source resource driver)
  cet_make_library(
    LIBRARY_NAME
    phlex_${role}
    INTERFACE
    NO_SOURCE
    LIBRARIES
    phlex::core
    phlex::configuration
  )
  target_compile_features(phlex_${role} INTERFACE cxx_std_23)
endforeach()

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
    identifier.hpp
    index_generator.hpp
    module.hpp
    node_name.hpp
    product_selector.hpp
    provider_bundle.hpp
    resource.hpp
    source.hpp
  DESTINATION include/phlex
)
install(FILES detail/plugin_macros.hpp DESTINATION include/phlex/detail)
install(
  FILES
    experimental/layer_path.hpp
    experimental/product.hpp
    experimental/product_specification.hpp
    experimental/product_store.hpp
    experimental/provider_function.hpp
    experimental/send.hpp
    experimental/type_id.hpp
  DESTINATION include/phlex/experimental
)
