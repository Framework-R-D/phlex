#ifndef PHLEX_APP_RUN_HPP
#define PHLEX_APP_RUN_HPP

#include "phlex/export/run_phlex.hpp"

#include <boost/json.hpp>
#include <oneapi/tbb/info.h>

#include <optional>
#include <string>

namespace phlex::detail {
  struct overridable_configuration {
    std::optional<std::string> stage;
    int max_parallelism{oneapi::tbb::info::default_concurrency()};
  };

  PHLEX_EXPORT_RUN_PHLEX void run(boost::json::object const& configurations,
                                  overridable_configuration const& overrides);
}

#endif // PHLEX_APP_RUN_HPP
