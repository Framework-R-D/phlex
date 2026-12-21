cmake_minimum_required(VERSION 3.31)
project(phlex_role_consumer LANGUAGES CXX)

find_package(
  phlex
  REQUIRED
  CONFIG
  PATHS "${PHLEX_TEST_PREFIX}"
  NO_DEFAULT_PATH
  NO_CMAKE_FIND_ROOT_PATH
)
cmake_path(IS_PREFIX PHLEX_TEST_PREFIX "${phlex_CONFIG}" NORMALIZE staged_package)
if(NOT staged_package)
  message(FATAL_ERROR "Expected staged Phlex package, found ${phlex_CONFIG}")
endif()

get_target_property(gsl_target Microsoft.GSL::GSL ALIASED_TARGET)
if(NOT gsl_target)
  set(gsl_target Microsoft.GSL::GSL)
endif()
target_compile_definitions(${gsl_target} INTERFACE PHLEX_TEST_MODEL_USES_GSL=1)

# Each role must upgrade this baseline through its exported usage requirements.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# The loader must initialize the same sanitizer runtime as the installed libraries.
if(ENABLE_ASAN)
  add_compile_options(-fsanitize=address)
  add_link_options(-fsanitize=address)
endif()
if(ENABLE_TSAN)
  add_compile_options(-fsanitize=thread)
  add_link_options(-fsanitize=thread)
endif()
enable_testing()

include("${CMAKE_CURRENT_LIST_DIR}/../include-path-guard.cmake")
foreach(root_variable IN ITEMS PHLEX_SOURCE_TREE PHLEX_BUILD_TREE)
  if(NOT DEFINED ${root_variable})
    message(FATAL_ERROR "${root_variable} is required to reject checkout/build include paths")
  endif()
endforeach()
get_property(imported_targets DIRECTORY PROPERTY IMPORTED_TARGETS)
foreach(target IN LISTS imported_targets)
  if(target MATCHES "^phlex::")
    foreach(property IN ITEMS INTERFACE_INCLUDE_DIRECTORIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES)
      get_target_property(include_directories "${target}" "${property}")
      if(include_directories)
        foreach(include_directory IN LISTS include_directories)
          phlex_include_path_violation(
            "${include_directory}"
            "${PHLEX_SOURCE_TREE}"
            "${PHLEX_BUILD_TREE}"
            "${PHLEX_TEST_PREFIX}"
            violation
          )
          if(violation)
            message(FATAL_ERROR "${target} exports ${property}: ${violation}")
          endif()
        endforeach()
      endif()
    endforeach()
  endif()
endforeach()

function(compile_entrypoint_header name role)
  set(probe "${CMAKE_CURRENT_BINARY_DIR}/header_${name}.cpp")
  # A prefix or unity include could hide missing dependencies in the header.
  file(GENERATE OUTPUT "${probe}" CONTENT "#include <phlex/${name}.hpp>\n")
  add_library(header_${name} OBJECT "${probe}")
  target_link_libraries(header_${name} PRIVATE phlex::${role})
endfunction()

compile_entrypoint_header(concurrency module)
compile_entrypoint_header(configuration resource)
compile_entrypoint_header(data_cell_index source)
compile_entrypoint_header(driver driver)
compile_entrypoint_header(fixed_hierarchy driver)
compile_entrypoint_header(handle module)
compile_entrypoint_header(index_generator driver)
compile_entrypoint_header(module module)
compile_entrypoint_header(product_selector module)
compile_entrypoint_header(provider_bundle source)
compile_entrypoint_header(resource resource)
compile_entrypoint_header(source source)

add_executable(load_plugin load_plugin.cpp)
target_link_libraries(load_plugin PRIVATE ${CMAKE_DL_LIBS})

function(role_plugin name role entrypoint)
  add_library(${name} MODULE ${name}.cpp)
  target_link_libraries(${name} PRIVATE phlex::${role})
  # Hidden-visibility entry-point exports are a separate contract.
  set_target_properties(
    ${name}
    PROPERTIES CXX_VISIBILITY_PRESET default VISIBILITY_INLINES_HIDDEN OFF
  )
  # Clang sanitizer modules intentionally resolve runtime symbols from the loader.
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ENABLE_ASAN AND NOT ENABLE_TSAN)
    target_link_options(${name} PRIVATE "LINKER:--no-undefined")
  elseif(APPLE)
    target_link_options(${name} PRIVATE "LINKER:-undefined,error")
  endif()
  add_test(NAME ${name} COMMAND load_plugin "$<TARGET_FILE:${name}>" ${entrypoint})
endfunction()

role_plugin(module module create_module)
role_plugin(providers source create_source)
role_plugin(source source create_source)
role_plugin(resource resource create_resources)
role_plugin(driver driver create_driver)

# Compile the remaining experimental entry points without adding plugin behavior.
add_library(experimental_headers OBJECT experimental_headers.cpp)
target_link_libraries(experimental_headers PRIVATE phlex::module)

# This consumer links only phlex::model and checks its GSL usage transitively.
add_executable(phlex_model_only model_only.cpp)
target_link_libraries(phlex_model_only PRIVATE phlex::model)
target_compile_features(phlex_model_only PRIVATE cxx_std_23)
add_test(NAME phlex_model_only COMMAND phlex_model_only)
