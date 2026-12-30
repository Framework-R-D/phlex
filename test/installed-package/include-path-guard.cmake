function(
  phlex_include_path_violation
  include_directory
  source_tree
  build_tree
  staged_prefix
  output_variable
)
  foreach(path_name IN ITEMS include_directory source_tree build_tree staged_prefix)
    set(path_value "${${path_name}}")
    cmake_path(ABSOLUTE_PATH path_value NORMALIZE OUTPUT_VARIABLE ${path_name}_normalized)
    # Resolve symlinks before collapsing any following parent components.
    file(REAL_PATH "${path_value}" ${path_name}_real)
  endforeach()

  cmake_path(
    IS_PREFIX
    staged_prefix_normalized
    "${include_directory_normalized}"
    staged_lexically
    NORMALIZE
  )
  cmake_path(IS_PREFIX staged_prefix_real "${include_directory_real}" staged_physically NORMALIZE)
  if(staged_lexically AND staged_physically)
    set(${output_variable} "" PARENT_SCOPE)
    return()
  endif()

  foreach(tree IN ITEMS source_tree build_tree)
    set(root_normalized "${${tree}_normalized}")
    set(root_real "${${tree}_real}")
    cmake_path(
      IS_PREFIX
      root_normalized
      "${include_directory_normalized}"
      inside_lexically
      NORMALIZE
    )
    cmake_path(IS_PREFIX root_real "${include_directory_real}" inside_physically NORMALIZE)
    if(inside_lexically OR inside_physically)
      set(
        ${output_variable}
        "${include_directory} resolves to ${include_directory_real}, inside the Phlex ${tree} tree but outside the staged install ${staged_prefix_normalized}"
        PARENT_SCOPE
      )
      return()
    endif()
  endforeach()

  set(${output_variable} "" PARENT_SCOPE)
endfunction()
