#include "phlex/core/detail/make_node_name.hpp"

#include "phlex/configuration.hpp"
#include "phlex/model/node_name.hpp"

#include <optional>
#include <string_view>

namespace phlex::detail {
  std::optional<std::string_view> plugin_label(configuration const* config)
  {
    if (config) {
      return config->get<std::string_view>("module_label");
    }
    return std::nullopt;
  }

  node_name make_node_name(configuration const* config, std::string_view name)
  {
    return node_name::create(plugin_label(config), name);
  }
}
