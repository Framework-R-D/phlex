# Copyright (C) 2025 ...

# External dependencies: find_package( PHLEX )

# Component(s) in the package:
add_library(
  form
  SHARED
  form_reader.cpp
  form_writer.cpp
  config.cpp
  form_source_type_registry.cpp
  cell_conversion.cpp
  association_products.cpp
)

target_link_libraries(form PRIVATE persistence form_util PUBLIC phlex::model)

target_include_directories(
  form
  PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}>
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/form>
    $<INSTALL_INTERFACE:include/phlex>
)

add_library(phlex::form ALIAS form)
set_target_properties(form PROPERTIES EXPORT_NAME form)
set_target_properties(form PROPERTIES OUTPUT_NAME phlex_form)

install(TARGETS form EXPORT phlex LIBRARY DESTINATION lib ARCHIVE DESTINATION lib)
install(FILES form_source_type_registry.hpp DESTINATION include/phlex/form)
