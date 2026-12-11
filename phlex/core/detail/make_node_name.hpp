#ifndef PHLEX_CORE_DETAIL_MAKE_NODE_NAME_HPP
#define PHLEX_CORE_DETAIL_MAKE_NODE_NAME_HPP

#include "phlex/export/core.hpp"

// This simple utility is placed in an implementation file to avoid including the
// phlex/configuration.hpp in framework code.

#include <string_view>

namespace phlex {
  class configuration;
}

namespace phlex::experimental {
  class node_name;
  namespace internal {
    PHLEX_EXPORT_CORE node_name make_node_name(configuration const* config, std::string_view name);
  }
}

#endif // PHLEX_CORE_DETAIL_MAKE_NODE_NAME_HPP
