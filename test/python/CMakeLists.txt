find_package(Python 3.12 COMPONENTS Interpreter REQUIRED)

# Verify installation of necessary python modules for specific tests

function(check_python_module_version MODULE_NAME MIN_VERSION OUT_VAR)
  execute_process(
    COMMAND
      ${Python_EXECUTABLE} -c
      "import sys
try:
    import ${MODULE_NAME}
    installed_version = getattr(${MODULE_NAME}, '__version__', None)
    if not installed_version:
        sys.exit(2)

    def parse(v):
        return tuple(map(int, v.split('.')[:3]))

    if parse(installed_version) >= parse('${MIN_VERSION}'):
        sys.exit(0)
    else:
        sys.exit(2)  # Version too low
except ImportError as e:
    print(f'ImportError: {e}')
    sys.exit(1)
except Exception as e:
    print(f'Exception: {e}')
    sys.exit(1)"
    RESULT_VARIABLE _module_check_result
    OUTPUT_VARIABLE _module_check_out
    ERROR_VARIABLE _module_check_err
  )
  message(
    STATUS
    "Check ${MODULE_NAME}: Res=${_module_check_result} Out=${_module_check_out} Err=${_module_check_err}"
  )

  if(_module_check_result EQUAL 0)
    set(${OUT_VAR} TRUE PARENT_SCOPE)
  elseif(_module_check_result EQUAL 1)
    set(${OUT_VAR} FALSE PARENT_SCOPE) # silent b/c common
  elseif(_module_check_result EQUAL 2)
    message(
      WARNING
      "Python module '${MODULE_NAME}' found but version too low (min required: ${MIN_VERSION})."
    )
    set(${OUT_VAR} FALSE PARENT_SCOPE)
  else()
    message(WARNING "Unknown error while checking Python module '${MODULE_NAME}'.")
    set(${OUT_VAR} FALSE PARENT_SCOPE)
  endif()
endfunction()

check_python_module_version("cppyy" "3.6.0" HAS_CPPYY)
check_python_module_version("numba" "0.61.0" HAS_NUMBA)
check_python_module_version("numpy" "2.0.0" HAS_NUMPY)
check_python_module_version("pytest_cov" "4.0.0" HAS_PYTEST_COV)

# Environment variables required:
set(TEST_PYTHONPATH ${CMAKE_CURRENT_SOURCE_DIR})
# Add the python plugin source directory to PYTHONPATH so tests can use phlex
# package
set(TEST_PYTHONPATH ${TEST_PYTHONPATH}:${PROJECT_SOURCE_DIR}/plugins/python/python)

# Always add site-packages to PYTHONPATH for tests, as embedded python might not
# find them especially in spack environments where they are in non-standard
# locations
if(Python_SITELIB)
  set(TEST_PYTHONPATH ${TEST_PYTHONPATH}:${Python_SITELIB})
endif()
if(Python_SITEARCH AND NOT "${Python_SITEARCH}" STREQUAL "${Python_SITELIB}")
  set(TEST_PYTHONPATH ${TEST_PYTHONPATH}:${Python_SITEARCH})
endif()

if(DEFINED ENV{VIRTUAL_ENV})
  # Keep this for backward compatibility or if it adds something else
endif()
set(TEST_PYTHONPATH ${TEST_PYTHONPATH}:$ENV{PYTHONPATH})

set(
  PYTHON_TEST_ENVIRONMENT
  "SPDLOG_LEVEL=debug;PHLEX_PLUGIN_PATH=${PROJECT_BINARY_DIR}/${phlex_LIBRARY_DIR};PYTHONPATH=${TEST_PYTHONPATH};PHLEX_INSTALL=${PYTHON_TEST_PHLEX_INSTALL}"
)

# Explicitly define Python executable variable to ensure it is visible in the
# test environment
set(PYTHON_TEST_EXECUTABLE ${Python_EXECUTABLE})

set(PYTHON_TEST_FILES test_typing.py test_variant.py)

# Determine pytest command based on coverage support
if(HAS_PYTEST_COV AND ENABLE_COVERAGE)
  set(
    PYTEST_COMMAND
    ${PYTHON_TEST_EXECUTABLE}
    -m
    pytest
    --cov=${CMAKE_CURRENT_SOURCE_DIR}
    --cov=${PROJECT_SOURCE_DIR}/plugins/python/python
    --cov-report=term-missing
    --cov-report=xml:${CMAKE_BINARY_DIR}/coverage-python.xml
    --cov-report=html:${CMAKE_BINARY_DIR}/coverage-python-html
    --cov-config=${CMAKE_CURRENT_SOURCE_DIR}/.coveragerc
    ${PYTHON_TEST_FILES}
  )
  message(STATUS "Python tests will run with coverage reporting (pytest-cov)")
else()
  set(PYTEST_COMMAND ${PYTHON_TEST_EXECUTABLE} -m pytest ${PYTHON_TEST_FILES})
  if(ENABLE_COVERAGE AND NOT HAS_PYTEST_COV)
    message(WARNING "ENABLE_COVERAGE is ON but pytest-cov not found; Python coverage disabled")
  endif()
endif()

if(HAS_CPPYY)
  set(PYTHON_TEST_FILES ${PYTHON_TEST_FILES} test_phlex.py)
endif()

set(ACTIVE_PY_CPHLEX_TESTS "")

# numpy support if installed
if(HAS_NUMPY)
  # phlex-based tests that require numpy support
  add_test(
    NAME py:vec
    COMMAND phlex::phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pyvec.jsonnet --stage test
  )
  list(APPEND ACTIVE_PY_CPHLEX_TESTS py:vec)

  add_test(
    NAME py:vectypes
    COMMAND phlex::phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pyvectypes.jsonnet --stage test
  )
  list(APPEND ACTIVE_PY_CPHLEX_TESTS py:vectypes)

  add_test(
    NAME py:veclists
    COMMAND phlex::phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pyveclists.jsonnet --stage test
  )
  list(APPEND ACTIVE_PY_CPHLEX_TESTS py:veclists)

  add_test(
    NAME py:types
    COMMAND phlex::phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pytypes.jsonnet --stage test
  )
  list(APPEND ACTIVE_PY_CPHLEX_TESTS py:types)

  # tests for faulty run-time returns
  execute_process(
    COMMAND
      ${CMAKE_COMMAND} -E env PYTHONPATH=${TEST_PYTHONPATH} ${Python_EXECUTABLE} -c
      "import faulty_types; print(';'.join(c.tag for c in faulty_types.FAULTY_CASES), end='')"
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE PYFAULTY_CASES
    COMMAND_ERROR_IS_FATAL ANY
  )
  set_property(
    DIRECTORY
    APPEND
    PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/faulty_types.py
  )

  foreach(FAULTY_CASE IN LISTS PYFAULTY_CASES)
    set(cfg ${CMAKE_CURRENT_BINARY_DIR}/pyfaulty_${FAULTY_CASE}.jsonnet)
    configure_file(pyfaulty.jsonnet.in ${cfg} @ONLY)
    add_test(
      NAME py:faulty_types:${FAULTY_CASE}
      COMMAND phlex::phlex -c ${cfg} --stage test
    )
    set_tests_properties(
      py:faulty_types:${FAULTY_CASE}
      PROPERTIES
        WILL_FAIL TRUE
        # Don't let unrelated breakage masquerade as "correctly rejected garbage"
        FAIL_REGULAR_EXPRESSION "ModuleNotFoundError;ImportError;KeyError: 'case'"
        PASS_REGULAR_EXPRESSION "TypeError"
    )
    list(APPEND ACTIVE_PY_CPHLEX_TESTS py:faulty_types:${FAULTY_CASE})
  endforeach()
endif()

add_test(
  NAME py:callback3
  COMMAND phlex::phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pycallback3.jsonnet --stage test
)
list(APPEND ACTIVE_PY_CPHLEX_TESTS py:callback3)

# Expect failure for these tests (check for error propagation and type checking)
add_test(
  NAME py:raise
  COMMAND phlex::phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pyraise.jsonnet --stage test
)
set_tests_properties(
  py:raise
  PROPERTIES PASS_REGULAR_EXPRESSION "RuntimeError: Intentional failure"
)
list(APPEND ACTIVE_PY_CPHLEX_TESTS py:raise)

add_test(
  NAME py:badbool
  COMMAND phlex::phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pybadbool.jsonnet --stage test
)
set_tests_properties(
  py:badbool
  PROPERTIES
    PASS_REGULAR_EXPRESSION
      "Python conversion error for type bool: boolean value should be bool, or integer 1 or 0"
)
list(APPEND ACTIVE_PY_CPHLEX_TESTS py:badbool)

add_test(
  NAME py:badint
  COMMAND phlex::phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pybadint.jsonnet --stage test
)
set_tests_properties(
  py:badint
  PROPERTIES
    PASS_REGULAR_EXPRESSION
      "Python conversion error for type long: int/long conversion expects a signed integer object"
)
list(APPEND ACTIVE_PY_CPHLEX_TESTS py:badint)

add_test(
  NAME py:baduint
  COMMAND phlex::phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pybaduint.jsonnet --stage test
)
set_tests_properties(
  py:baduint
  PROPERTIES
    PASS_REGULAR_EXPRESSION
      "Python conversion error for type uint: can't convert negative value to unsigned long"
)
list(APPEND ACTIVE_PY_CPHLEX_TESTS py:baduint)

add_test(
  NAME py:invalid_transform_name
  COMMAND phlex::phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pyinvalid_transform_name.jsonnet --stage test
)
set_tests_properties(
  py:invalid_transform_name
  PROPERTIES
    PASS_REGULAR_EXPRESSION
      "ValueError: Invalid identifier \"bad name\": an identifier must not be empty and must start with an ASCII letter"
)
list(APPEND ACTIVE_PY_CPHLEX_TESTS py:invalid_transform_name)

add_test(
  NAME py:mismatch_variant
  COMMAND phlex::phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pymismatch_variant.jsonnet --stage test
)
set_tests_properties(
  py:mismatch_variant
  PROPERTIES
    PASS_REGULAR_EXPRESSION "number of inputs .* does not match number of annotation types"
)
list(APPEND ACTIVE_PY_CPHLEX_TESTS py:mismatch_variant)

# C++ helper to provide a driver
add_library(cppsource4py MODULE source.cpp)
target_link_libraries(cppsource4py PRIVATE phlex::source)

# phlex-based tests (no cppyy dependency)
add_test(
  NAME py:add
  COMMAND phlex::phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pyadd.jsonnet --stage test
)
list(APPEND ACTIVE_PY_CPHLEX_TESTS py:add)

add_test(
  NAME py:suffix
  COMMAND phlex::phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pysuffix.jsonnet --stage test
)
list(APPEND ACTIVE_PY_CPHLEX_TESTS py:suffix)

add_test(
  NAME py:provide
  COMMAND phlex::phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pyprovide.jsonnet --stage test
)
list(APPEND ACTIVE_PY_CPHLEX_TESTS py:provide)

foreach(RETENTION IN ITEMS wrapper method)
  foreach(FAILURE IN ITEMS none provider module)
    set(cfg ${CMAKE_CURRENT_BINARY_DIR}/pyregistration_lifetime_${RETENTION}_${FAILURE}.jsonnet)
    configure_file(pyregistration_lifetime.jsonnet.in ${cfg} @ONLY)
    set(test_name py:registration_lifetime:${RETENTION}:${FAILURE})
    add_test(
      NAME ${test_name}
      COMMAND phlex::phlex -c ${cfg} --stage test
    )
    if(NOT FAILURE STREQUAL "none")
      set_tests_properties(
        ${test_name}
        PROPERTIES
          PASS_REGULAR_EXPRESSION "Expired registration proxy verified after callback failure"
          FAIL_REGULAR_EXPRESSION "proxy expiration check failed;ModuleNotFoundError;ImportError"
      )
    endif()
    list(APPEND ACTIVE_PY_CPHLEX_TESTS ${test_name})
  endforeach()
endforeach()

add_test(
  NAME py:config
  COMMAND phlex::phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pyconfig.jsonnet --stage test
)
list(APPEND ACTIVE_PY_CPHLEX_TESTS py:config)

add_test(
  NAME py:reduce
  COMMAND phlex::phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pyreduce.jsonnet --stage test
)
list(APPEND ACTIVE_PY_CPHLEX_TESTS py:reduce)

add_test(
  NAME py:coverage
  COMMAND phlex::phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pycoverage.jsonnet --stage test
)
list(APPEND ACTIVE_PY_CPHLEX_TESTS py:coverage)

# numba tests if installed
if(HAS_NUMBA)
  # phlex-based tests that require numpy support
  add_test(
    NAME py:jited
    COMMAND phlex::phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pyjited.jsonnet --stage test
  )
  list(APPEND ACTIVE_PY_CPHLEX_TESTS py:jited)
endif()

add_test(
  NAME py:mismatch
  COMMAND
    ${PROJECT_BINARY_DIR}/bin/phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pymismatch.jsonnet --stage test
)
set_tests_properties(
  py:mismatch
  PROPERTIES
    PASS_REGULAR_EXPRESSION "number of inputs .* does not match number of annotation types"
)
list(APPEND ACTIVE_PY_CPHLEX_TESTS py:mismatch)

# "failing" tests for checking error paths
add_test(
  NAME py:failure
  COMMAND
    ${PROJECT_BINARY_DIR}/bin/phlex -c ${CMAKE_CURRENT_SOURCE_DIR}/pyfailure.jsonnet --stage test
)
set_tests_properties(
  py:failure
  PROPERTIES PASS_REGULAR_EXPRESSION "failed to retrieve property \"input\""
)
list(APPEND ACTIVE_PY_CPHLEX_TESTS py:failure)

# Add test environment to all active tests
set_tests_properties(${ACTIVE_PY_CPHLEX_TESTS} PROPERTIES ENVIRONMENT "${PYTHON_TEST_ENVIRONMENT}")

# phlex-based test to ensure that sys.path is sanely set for virtual environment
set(PY_VIRTUAL_ENV_DIR ${CMAKE_CURRENT_BINARY_DIR}/py_virtual_env)
execute_process(COMMAND python -m venv ${PY_VIRTUAL_ENV_DIR})
configure_file(pysyspath.jsonnet.in pysyspath.jsonnet @ONLY)
add_test(
  NAME py:syspath
  COMMAND phlex::phlex -c ${CMAKE_CURRENT_BINARY_DIR}/pysyspath.jsonnet --stage test
)

# Activate the Python virtual environment "by hand".  Requires setting the
# VIRTUAL_ENV environment variable and prepending to the PATH environment
# variable.
set_tests_properties(
  py:syspath
  PROPERTIES
    ENVIRONMENT "${PYTHON_TEST_ENVIRONMENT};VIRTUAL_ENV=${PY_VIRTUAL_ENV_DIR}"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${PY_VIRTUAL_ENV_DIR}/bin"
)

# Python coverage target
if(HAS_PYTEST_COV AND ENABLE_COVERAGE)
  if(HAS_CPPYY)
    # When cppyy is available, use the full pytest command
    add_custom_target(
      coverage-python
      COMMAND
        ${CMAKE_COMMAND} -E env PYTHONPATH=${TEST_PYTHONPATH}
        PHLEX_INSTALL=${PYTHON_TEST_PHLEX_INSTALL} ${PYTEST_COMMAND}
      WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
      COMMENT "Running Python coverage report"
    )
  else()
    # When cppyy is not available, run a simpler pytest command for standalone
    # Python tests (like test_variant.py)
    set(PYTHON_TEST_PHLEX_INSTALL_FALLBACK ${CMAKE_SOURCE_DIR})
    add_custom_target(
      coverage-python
      COMMAND
        ${CMAKE_COMMAND} -E env PYTHONPATH=${TEST_PYTHONPATH}
        PHLEX_INSTALL=${PYTHON_TEST_PHLEX_INSTALL_FALLBACK} ${Python_EXECUTABLE} -m pytest
        --cov=${CMAKE_CURRENT_SOURCE_DIR} --cov=${PROJECT_SOURCE_DIR}/plugins/python/python
        --cov-report=term-missing --cov-report=xml:${CMAKE_BINARY_DIR}/coverage-python.xml
        --cov-report=html:${CMAKE_BINARY_DIR}/coverage-python-html
        --cov-config=${CMAKE_CURRENT_SOURCE_DIR}/.coveragerc ${PYTHON_TEST_FILES}
      WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
      COMMENT "Running Python coverage report (standalone tests only)"
    )
  endif()
endif()

# tests of the python support modules
add_test(NAME py:phlex COMMAND ${PYTEST_COMMAND} WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
set_tests_properties(py:phlex PROPERTIES ENVIRONMENT "${PYTHON_TEST_ENVIRONMENT}")

if(HAS_CPPYY)
  # Export the location of phlex include headers
  if(DEFINED ENV{PHLEX_INSTALL})
    set(PYTHON_TEST_PHLEX_INSTALL $ENV{PHLEX_INSTALL})
  else()
    set(PYTHON_TEST_PHLEX_INSTALL ${CMAKE_SOURCE_DIR})
  endif()

  set_property(TEST py:phlex PROPERTY ENVIRONMENT "PHLEX_INSTALL=${PYTHON_TEST_PHLEX_INSTALL}")
endif()
