add_library(check_job_settings MODULE check_job_settings.cpp)
target_link_libraries(check_job_settings PRIVATE phlex::module TBB::tbb)

add_library(provide_parallelism MODULE provide_parallelism.cpp)
target_link_libraries(provide_parallelism PRIVATE phlex::source)

cet_test(
  job:check_parallelism_default
  HANDBUILT
  TEST_EXEC
  phlex::phlex
  TEST_ARGS
  -c
  ${CMAKE_CURRENT_SOURCE_DIR}/check_parallelism_default.jsonnet
  --stage test
  TEST_PROPERTIES
  ENVIRONMENT
  "PHLEX_PLUGIN_PATH=${PROJECT_BINARY_DIR}/${phlex_LIBRARY_DIR}"
)

cet_test(
  job:check_parallelism_cli
  HANDBUILT
  TEST_EXEC
  phlex::phlex
  TEST_ARGS
  -c
  ${CMAKE_CURRENT_SOURCE_DIR}/check_parallelism_cli.jsonnet
  --stage test
  -j
  7
  TEST_PROPERTIES
  ENVIRONMENT
  "PHLEX_PLUGIN_PATH=${PROJECT_BINARY_DIR}/${phlex_LIBRARY_DIR}"
)

cet_test(
  job:check_parallelism_config
  HANDBUILT
  TEST_EXEC
  phlex::phlex
  TEST_ARGS
  -c
  ${CMAKE_CURRENT_SOURCE_DIR}/check_parallelism_config.jsonnet
  --stage test
  TEST_PROPERTIES
  ENVIRONMENT
  "PHLEX_PLUGIN_PATH=${PROJECT_BINARY_DIR}/${phlex_LIBRARY_DIR}"
)

cet_test(
  job:check_parallelism_cli_over_config
  HANDBUILT
  TEST_EXEC
  phlex::phlex
  TEST_ARGS
  -c
  ${CMAKE_CURRENT_SOURCE_DIR}/check_parallelism_cli_over_config.jsonnet
  --stage test
  -j
  9
  TEST_PROPERTIES
  ENVIRONMENT
  "PHLEX_PLUGIN_PATH=${PROJECT_BINARY_DIR}/${phlex_LIBRARY_DIR}"
)

cet_test(
  job:check_stage_config
  HANDBUILT
  TEST_EXEC
  phlex::phlex
  TEST_ARGS
  -c ${CMAKE_CURRENT_SOURCE_DIR}/check_stage_config.jsonnet
  TEST_PROPERTIES
  ENVIRONMENT
  "PHLEX_PLUGIN_PATH=${PROJECT_BINARY_DIR}/${phlex_LIBRARY_DIR}"
)

cet_test(
  job:check_stage_cli_over_config
  HANDBUILT
  TEST_EXEC
  phlex::phlex
  TEST_ARGS
  -c ${CMAKE_CURRENT_SOURCE_DIR}/check_stage_cli_over_config.jsonnet
  --stage command_line_stage
  TEST_PROPERTIES
  ENVIRONMENT
  "PHLEX_PLUGIN_PATH=${PROJECT_BINARY_DIR}/${phlex_LIBRARY_DIR}"
)
