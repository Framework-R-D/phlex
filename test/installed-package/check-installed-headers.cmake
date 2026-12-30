cmake_minimum_required(VERSION 3.31)

if(NOT DEFINED PHLEX_SOURCE_ROOT OR NOT DEFINED PHLEX_INSTALL_PREFIX)
  message(FATAL_ERROR "PHLEX_SOURCE_ROOT and PHLEX_INSTALL_PREFIX are required")
endif()

set(source_include_root "${PHLEX_SOURCE_ROOT}/phlex")
if(NOT IS_DIRECTORY "${source_include_root}")
  message(FATAL_ERROR "Phlex source include directory does not exist: ${source_include_root}")
endif()

# Core C++ headers use .hpp, which also triggers the PR CMake workflow.
file(
  GLOB_RECURSE source_headers
  LIST_DIRECTORIES FALSE
  RELATIVE "${source_include_root}"
  "${source_include_root}/*.hpp"
)

# This implementation header is private to phlex_model and explicitly documents
# why it is not installed.
set(reviewed_build_only_headers "model/detail/excerpt.hpp")
foreach(header IN LISTS reviewed_build_only_headers)
  list(FIND source_headers "${header}" exclusion_index)
  if(exclusion_index EQUAL -1)
    message(FATAL_ERROR "Reviewed build-only header is no longer present: phlex/${header}")
  endif()
endforeach()

set(missing_source_headers)
foreach(header IN LISTS source_headers)
  if(header IN_LIST reviewed_build_only_headers)
    continue()
  endif()
  if(NOT EXISTS "${PHLEX_INSTALL_PREFIX}/include/phlex/${header}")
    list(APPEND missing_source_headers "include/phlex/${header}")
  endif()
endforeach()

set(
  required_generated_headers
  core.hpp
  model.hpp
  utilities.hpp
  configuration_internal.hpp
  run_phlex.hpp
)
set(missing_generated_headers)
foreach(header IN LISTS required_generated_headers)
  if(NOT EXISTS "${PHLEX_INSTALL_PREFIX}/include/phlex/export/${header}")
    list(APPEND missing_generated_headers "include/phlex/export/${header}")
  endif()
endforeach()

if(missing_source_headers OR missing_generated_headers)
  set(missing_headers ${missing_source_headers} ${missing_generated_headers})
  list(JOIN missing_headers "\n  " missing_headers_text)
  message(
    FATAL_ERROR
    "Installed-header validation failed; missing header(s):\n  ${missing_headers_text}"
  )
endif()
