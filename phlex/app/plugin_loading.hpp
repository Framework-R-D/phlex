#ifndef PHLEX_APP_PLUGIN_LOADING_HPP
#define PHLEX_APP_PLUGIN_LOADING_HPP

#include "phlex/core/fwd.hpp"
#include "phlex/driver.hpp"
#include "phlex/export/run_phlex.hpp"

#include <boost/json.hpp>

namespace phlex::detail {
  namespace internal {
    // Adjust_config adds the module_label as a parameter, and it checks if the 'py'
    // parameter exists, inserting the 'cpp: "pymodule"' configuration if necessary.
    PHLEX_EXPORT_RUN_PHLEX boost::json::object adjust_config(std::string const& label,
                                                             boost::json::object raw_config);
  }

  PHLEX_EXPORT_RUN_PHLEX void load_module(framework_graph& g,
                                          std::string const& label,
                                          boost::json::object config);
  PHLEX_EXPORT_RUN_PHLEX void load_resource(framework_graph& g,
                                            std::string const& label,
                                            boost::json::object config);
  PHLEX_EXPORT_RUN_PHLEX void load_source(framework_graph& g,
                                          std::string const& label,
                                          boost::json::object config);
  PHLEX_EXPORT_RUN_PHLEX void load_driver(framework_graph& g, boost::json::object const& config);
}

#endif // PHLEX_APP_PLUGIN_LOADING_HPP
