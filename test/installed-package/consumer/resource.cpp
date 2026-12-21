#include "phlex/resource.hpp"

#include "phlex/configuration.hpp"
#include "require_cxx23.hpp"

#include <array>
#include <cstddef>

namespace {
  struct configured_resource {
    explicit configured_resource(std::size_t size) : size{size} {}
    std::size_t size;
  };

  struct serialized_resource {
    using token_type = serialized_resource const*;
  };

  struct pooled_resource {
    static std::array<int, 2> tokens() { return {1, 2}; }
  };
}

PHLEX_REGISTER_RESOURCES(r, config)
{
  // keys() also requires the out-of-line configuration library API.
  r.add_unlimited_resource<configured_resource>(config.keys().size());
  r.add_serialized_resource<serialized_resource>();
  r.add_pooled_resource<pooled_resource>();
}
