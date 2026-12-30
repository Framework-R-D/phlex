if(NOT UNIX OR CMAKE_CROSSCOMPILING)
  message(STATUS "Installed-package plugin test requires a native UNIX build")
  return()
endif()

# Preserve dependency discovery and the compiler environment, not Phlex's
# directory-level compile options, definitions, include paths, or C++ standard.
set(consumer_cache "")
# The consumer has different build and source directories, so resolve the path here.
if(NOT "${CMAKE_TOOLCHAIN_FILE}" STREQUAL "" AND NOT IS_ABSOLUTE "${CMAKE_TOOLCHAIN_FILE}")
  foreach(toolchain_root IN ITEMS "${CMAKE_BINARY_DIR}" "${CMAKE_SOURCE_DIR}")
    if(EXISTS "${toolchain_root}/${CMAKE_TOOLCHAIN_FILE}")
      set(CMAKE_TOOLCHAIN_FILE "${toolchain_root}/${CMAKE_TOOLCHAIN_FILE}")
      break()
    endif()
  endforeach()
endif()
set(
  forwarded_variables
  CMAKE_CXX_COMPILER
  CMAKE_CXX_COMPILER_ARG1
  CMAKE_CXX_COMPILER_TARGET
  CMAKE_CXX_COMPILER_EXTERNAL_TOOLCHAIN
  CMAKE_TOOLCHAIN_FILE
  CMAKE_MAKE_PROGRAM
  CMAKE_BUILD_TYPE
  CMAKE_CONFIGURATION_TYPES
  CMAKE_SYSROOT
  CMAKE_SYSROOT_COMPILE
  CMAKE_SYSROOT_LINK
  CMAKE_OSX_ARCHITECTURES
  CMAKE_OSX_DEPLOYMENT_TARGET
  CMAKE_OSX_SYSROOT
  CMAKE_PREFIX_PATH
  CMAKE_MODULE_PATH
  CMAKE_FIND_ROOT_PATH
  CMAKE_FIND_ROOT_PATH_MODE_PACKAGE
  CMAKE_FIND_ROOT_PATH_MODE_INCLUDE
  CMAKE_FIND_ROOT_PATH_MODE_LIBRARY
  CMAKE_FIND_ROOT_PATH_MODE_PROGRAM
  CMAKE_LINKER_TYPE
  ENABLE_ASAN
  ENABLE_TSAN
)
get_cmake_property(cache_variables CACHE_VARIABLES)
foreach(variable IN LISTS cache_variables)
  if(variable MATCHES "_(DIR|ROOT)$" AND NOT variable MATCHES "^(CMAKE_|phlex)")
    list(APPEND forwarded_variables "${variable}")
  endif()
endforeach()
foreach(variable IN LISTS forwarded_variables)
  if(DEFINED ${variable})
    string(
      APPEND consumer_cache
      "set(${variable} [==[${${variable}}]==] CACHE STRING \"\" FORCE)\n"
    )
  endif()
endforeach()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/consumer-cache.cmake" "${consumer_cache}")
configure_file(run.cmake.in run.cmake @ONLY)

add_test(
  NAME installed_package_roles
  COMMAND ${CMAKE_COMMAND} "-Dconfig=$<CONFIG>" -P "${CMAKE_CURRENT_BINARY_DIR}/run.cmake"
)
set_tests_properties(
  installed_package_roles
  PROPERTIES RUN_SERIAL TRUE TIMEOUT 600 LABELS "DEFAULT;RELEASE;INSTALLED_PACKAGE"
)

add_test(
  NAME installed_header_inventory
  COMMAND
    ${CMAKE_COMMAND} "-DPHLEX_SOURCE_ROOT=${PROJECT_SOURCE_DIR}"
    "-DPHLEX_WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/header-inventory-fixture"
    "-DPHLEX_HEADER_CHECKER=${CMAKE_CURRENT_SOURCE_DIR}/check-installed-headers.cmake" -P
    "${CMAKE_CURRENT_SOURCE_DIR}/header-inventory-fixture.cmake"
)
set_tests_properties(
  installed_header_inventory
  PROPERTIES RUN_SERIAL TRUE TIMEOUT 90 LABELS "DEFAULT;RELEASE;INSTALLED_PACKAGE"
)
