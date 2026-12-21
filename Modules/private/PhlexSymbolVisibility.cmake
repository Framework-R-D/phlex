include(GenerateExportHeader)

function(phlex_apply_symbol_visibility target)
  string(REGEX REPLACE "^phlex_" "" component "${target}")
  set(EXPORT_HEADER "${PROJECT_BINARY_DIR}/include/phlex/export/${component}.hpp")

  # Macro names follow the "UPPER_CASE" convention as described in the .clang-tidy file.
  string(TOUPPER "${component}" component_upper)
  set(EXPORT_MACRO_NAME "PHLEX_EXPORT_${component_upper}")

  generate_export_header(
    ${target}
    BASE_NAME ${target}
    EXPORT_FILE_NAME ${EXPORT_HEADER}
    EXPORT_MACRO_NAME ${EXPORT_MACRO_NAME}
    STATIC_DEFINE "${target}_STATIC_DEFINE"
    INCLUDE_GUARD_NAME "${EXPORT_MACRO_NAME}_HPP"
  )

  if(PHLEX_HIDE_SYMBOLS)
    set_target_properties(
      ${target}
      PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
    )
  endif()

  target_include_directories(${target} PUBLIC $<BUILD_INTERFACE:${PROJECT_BINARY_DIR}/include>)

  install(FILES "${EXPORT_HEADER}" DESTINATION include/phlex/export)
endfunction()

# Create a companion library <target>_internal:
#
# When PHLEX_HIDE_SYMBOLS is ON (default): a non-installed shared library with
# default (visible) symbol visibility, compiled from the same sources as
# <target>. This allows tests to access non-exported implementation details
# without requiring every internal symbol to carry an EXPORT macro, and enables
# before/after comparison of library/executable sizes and link/load times.
#
# When PHLEX_HIDE_SYMBOLS is OFF: an INTERFACE target that simply links to
# <target>. Since all public library symbols are already visible in this mode,
# no separate compilation is needed and _internal targets are effectively
# identical to their public counterparts.
#
# Usage (in the same CMakeLists.txt that defines <target>):
#   phlex_make_internal_library(<target> LIBRARIES [PUBLIC ...] [PRIVATE ...])
#
# The LIBRARIES arguments mirror those of the original cet_make_library call but
# may substitute other _internal targets for the corresponding public ones so
# that the full transitive symbol set is visible (PHLEX_HIDE_SYMBOLS=ON only).
function(phlex_make_internal_library target)
  cmake_parse_arguments(ARG "" "" "LIBRARIES" ${ARGN})

  set(internal "${target}_internal")

  if(NOT PHLEX_HIDE_SYMBOLS)
    # All public symbols already visible — _internal is a thin INTERFACE wrapper.
    add_library(${internal} INTERFACE)
    target_link_libraries(${internal} INTERFACE ${target})
    return()
  endif()

  # Retrieve sources and source directory from the public target so we don't
  # have to maintain a separate source list.
  get_target_property(srcs ${target} SOURCES)
  if(NOT srcs)
    message(FATAL_ERROR "phlex_make_internal_library: ${target} has no SOURCES property")
  endif()
  get_target_property(src_dir ${target} SOURCE_DIR)
  get_target_property(bin_dir ${target} BINARY_DIR)

  # Convert relative paths to absolute. Generated sources (e.g. configure_file
  # output) live in the binary directory rather than the source directory.
  set(abs_srcs "")
  foreach(s IN LISTS srcs)
    if(IS_ABSOLUTE "${s}")
      list(APPEND abs_srcs "${s}")
    elseif(EXISTS "${src_dir}/${s}")
      list(APPEND abs_srcs "${src_dir}/${s}")
    else()
      list(APPEND abs_srcs "${bin_dir}/${s}")
    endif()
  endforeach()

  # Use add_library directly (not cet_make_library) so that cetmodules does not
  # register this target for installation or package export.
  add_library(${internal} SHARED ${abs_srcs})

  if(ARG_LIBRARIES)
    target_link_libraries(${internal} ${ARG_LIBRARIES})
  endif()

  # Cetmodules automatically adds $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}> for
  # libraries it manages; replicate that here so consumers (e.g. layer_generator_internal)
  # can resolve project headers such as #include "phlex/core/...".
  # Generated export headers live in PROJECT_BINARY_DIR/include/phlex/export.
  # Without CXX_VISIBILITY_PRESET hidden the export macros expand to the default
  # visibility attribute, making every symbol visible — exactly what we want here.
  target_include_directories(
    ${internal}
    PUBLIC
      "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}>"
      "$<BUILD_INTERFACE:${PROJECT_BINARY_DIR}/include>"
  )

  # Propagate compile definitions and options that the public target carries
  # (e.g. BOOST_DLL_USE_STD_FS for run_phlex) so the internal build is equivalent.
  get_target_property(defs ${target} COMPILE_DEFINITIONS)
  if(defs)
    target_compile_definitions(${internal} PRIVATE ${defs})
  endif()

  get_target_property(opts ${target} COMPILE_OPTIONS)
  if(opts)
    # The _internal library is built with default (interposable) visibility, so
    # -fno-semantic-interposition must not be propagated: that flag is only safe
    # when -fvisibility=hidden bounds the exported-symbol set (PHLEX_HIDE_SYMBOLS=ON
    # on the *public* target), and applying it to fully-visible code violates the
    # safety assumption and would make internal/public benchmarks inaccurate.
    list(FILTER opts EXCLUDE REGEX "^-fno-semantic-interposition$")
    if(opts)
      target_compile_options(${internal} PRIVATE ${opts})
    endif()
  endif()
endfunction()
