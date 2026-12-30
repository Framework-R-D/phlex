// =======================================================================================
// Verify the maximum allowed parallelism and processing stage selected by phlex.
// =======================================================================================

#include "phlex/core/product_selector.hpp"
#include "phlex/model/handle.hpp"
#include "phlex/module.hpp"

#include <oneapi/tbb/info.h>

#include <cassert>
#include <cstddef>
#include <string>

using namespace phlex;

PHLEX_REGISTER_ALGORITHMS(m, config)
{
  auto const expected_parallelism =
    config.get<std::size_t>("expected_parallelism", oneapi::tbb::info::default_concurrency());
  auto const expected_stage = config.get<std::string>("expected_stage", "test");

  // Copy the value so its handle reports the current stage instead of the provider's stage.
  m.transform("copy_parallelism", [](std::size_t const value) { return value; })
    .input_family({.creator = "input", .layer = "job", .suffix = "max_parallelism"});

  m.observe("verify_expected",
            [expected_parallelism, expected_stage](handle<std::size_t> const value) {
              assert(*value == expected_parallelism);
              assert(value.stage() == expected_stage);
            })
    .input_family({.creator = "verify:copy_parallelism", .layer = "job"});
}
