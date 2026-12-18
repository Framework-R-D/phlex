cmake_minimum_required(VERSION 3.31)

foreach(variable IN ITEMS PHLEX_SOURCE_ROOT PHLEX_WORK_DIR PHLEX_HEADER_CHECKER)
  if(NOT DEFINED ${variable})
    message(FATAL_ERROR "${variable} is required")
  endif()
endforeach()
include("${CMAKE_CURRENT_LIST_DIR}/include-path-guard.cmake")

set(fixture_source "${PHLEX_WORK_DIR}/source")
set(fixture_prefix "${PHLEX_WORK_DIR}/prefix")
set(fixture_include "${fixture_prefix}/include/phlex")
file(REMOVE_RECURSE "${PHLEX_WORK_DIR}")
file(MAKE_DIRECTORY "${fixture_source}/phlex" "${fixture_include}")

set(
  known_headers
  core/fold_join_node.hpp
  core/detail/accumulator_node.hpp
  utilities/signed_size.hpp
)
foreach(header IN LISTS known_headers)
  get_filename_component(header_directory "${header}" DIRECTORY)
  file(
    MAKE_DIRECTORY
      "${fixture_source}/phlex/${header_directory}"
      "${fixture_include}/${header_directory}"
  )
  file(COPY_FILE "${PHLEX_SOURCE_ROOT}/phlex/${header}" "${fixture_source}/phlex/${header}")
  file(COPY_FILE "${PHLEX_SOURCE_ROOT}/phlex/${header}" "${fixture_include}/${header}")
endforeach()

set(excluded_header model/detail/excerpt.hpp)
file(MAKE_DIRECTORY "${fixture_source}/phlex/model/detail")
file(
  COPY_FILE "${PHLEX_SOURCE_ROOT}/phlex/${excluded_header}"
  "${fixture_source}/phlex/${excluded_header}"
)

set(
  generated_headers
  core.hpp
  model.hpp
  utilities.hpp
  configuration_internal.hpp
  run_phlex.hpp
)
file(MAKE_DIRECTORY "${fixture_include}/export")
foreach(header IN LISTS generated_headers)
  file(WRITE "${fixture_include}/export/${header}" "// generated export fixture\n")
endforeach()

function(run_header_check expected_path should_pass)
  execute_process(
    COMMAND
      "${CMAKE_COMMAND}" "-DPHLEX_SOURCE_ROOT=${fixture_source}"
      "-DPHLEX_INSTALL_PREFIX=${fixture_prefix}" -P "${PHLEX_HEADER_CHECKER}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error
  )
  if(should_pass)
    if(NOT result STREQUAL "0")
      message(FATAL_ERROR "Expected header validation to pass, got ${result}:\n${output}${error}")
    endif()
  else()
    if(result STREQUAL "0")
      message(FATAL_ERROR "Expected missing ${expected_path} to fail validation")
    endif()
    string(FIND "${output}${error}" "${expected_path}" path_index)
    if(path_index EQUAL -1)
      message(FATAL_ERROR "Expected diagnostic for ${expected_path}, got:\n${output}${error}")
    endif()
  endif()
endfunction()

run_header_check("" TRUE)
foreach(header IN LISTS known_headers)
  file(REMOVE "${fixture_include}/${header}")
  run_header_check("include/phlex/${header}" FALSE)
  file(COPY_FILE "${PHLEX_SOURCE_ROOT}/phlex/${header}" "${fixture_include}/${header}")
endforeach()

set(new_header unexpected.hpp)
file(WRITE "${fixture_source}/phlex/${new_header}" "#pragma once\n")
run_header_check("include/phlex/${new_header}" FALSE)
file(COPY_FILE "${fixture_source}/phlex/${new_header}" "${fixture_include}/${new_header}")
run_header_check("" TRUE)

foreach(header IN LISTS generated_headers)
  file(REMOVE "${fixture_include}/export/${header}")
  run_header_check("include/phlex/export/${header}" FALSE)
  file(WRITE "${fixture_include}/export/${header}" "// generated export fixture\n")
endforeach()

set(path_workspace "${PHLEX_WORK_DIR}/path-workspace")
set(path_build "${path_workspace}/build")
set(path_stage "${path_build}/test/installed-package/staged-Release/prefix")
file(
  MAKE_DIRECTORY
    "${path_workspace}/phlex"
    "${path_build}/generated/include"
    "${path_stage}/include"
)
phlex_include_path_violation(
  "${path_stage}/include" "${path_workspace}" "${path_build}" "${path_stage}" violation
)
if(violation)
  message(FATAL_ERROR "Staged include under the build/source trees was rejected: ${violation}")
endif()
phlex_include_path_violation(
  "${path_workspace}/phlex" "${path_workspace}" "${path_build}" "${path_stage}" violation
)
if(NOT violation)
  message(FATAL_ERROR "A real source-tree include leak was accepted")
endif()
phlex_include_path_violation(
  "${path_build}/generated/include"
  "${path_workspace}"
  "${path_build}"
  "${path_stage}"
  violation
)
if(NOT violation)
  message(FATAL_ERROR "A real build-tree include leak was accepted")
endif()

set(sibling_workspace "${PHLEX_WORK_DIR}/sibling-paths")
set(sibling_source "${sibling_workspace}/source")
set(sibling_build "${sibling_workspace}/build")
set(sibling_stage "${sibling_build}/staged/prefix")
file(
  MAKE_DIRECTORY
    "${sibling_source}"
    "${sibling_build}/include"
    "${sibling_build}-sibling/include"
    "${sibling_stage}/include"
    "${sibling_stage}-sibling/include"
)
phlex_include_path_violation(
  "${sibling_build}-sibling/include"
  "${sibling_source}"
  "${sibling_build}"
  "${sibling_stage}"
  violation
)
if(violation)
  message(FATAL_ERROR "A similar-prefix sibling directory was rejected: ${violation}")
endif()
phlex_include_path_violation(
  "${sibling_stage}-sibling/include"
  "${sibling_source}"
  "${sibling_build}"
  "${sibling_stage}"
  violation
)
if(NOT violation)
  message(FATAL_ERROR "A sibling of the staged prefix was accepted as staged")
endif()

file(
  CREATE_LINK "${path_workspace}/phlex" "${path_stage}/include/leaked-phlex"
  SYMBOLIC
  RESULT symlink_result
)
if(NOT symlink_result STREQUAL "0")
  message(FATAL_ERROR "Could not create symlink fixture: ${symlink_result}")
endif()
phlex_include_path_violation(
  "${path_stage}/include/leaked-phlex"
  "${path_workspace}"
  "${path_build}"
  "${path_stage}"
  violation
)
if(NOT violation)
  message(FATAL_ERROR "A staged symlink into the checkout was accepted")
endif()
file(
  CREATE_LINK "${path_build}/generated/include" "${path_stage}/include/leaked-build"
  SYMBOLIC
  RESULT symlink_result
)
if(NOT symlink_result STREQUAL "0")
  message(FATAL_ERROR "Could not create build-tree symlink fixture: ${symlink_result}")
endif()
phlex_include_path_violation(
  "${path_stage}/include/leaked-build"
  "${path_workspace}"
  "${path_build}"
  "${path_stage}"
  violation
)
if(NOT violation)
  message(FATAL_ERROR "A staged symlink into the build tree was accepted")
endif()
phlex_include_path_violation(
  "${path_stage}/include/leaked-build/.."
  "${path_workspace}"
  "${path_build}"
  "${path_stage}"
  violation
)
if(NOT violation)
  message(FATAL_ERROR "A parent component masked a staged symlink into the build tree")
endif()

file(REMOVE_RECURSE "${PHLEX_WORK_DIR}")
message(STATUS "Installed header inventory and include-path mutation checks passed")
