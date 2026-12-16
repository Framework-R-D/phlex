#ifndef PHLEX_APP_PLUGIN_RESOURCE_HPP
#define PHLEX_APP_PLUGIN_RESOURCE_HPP

namespace phlex::detail {

  // TBB resource to manage the Python GIL. This lives in "app" to make it
  // available on loading the Python plugin without requiring a corresponding
  // entry in the configuration.
  struct gil_resource {
    using token_type = gil_resource const*;
  };

} // phlex::detail

#endif // PHLEX_APP_PLUGIN_RESOURCE_HPP
