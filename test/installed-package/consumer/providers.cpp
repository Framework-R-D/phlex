#include "phlex/data_cell_index.hpp"
#include "phlex/source.hpp"
#include "require_cxx23.hpp"

namespace {
  struct calibration {
    int offset;
  };

  struct value_provider {
    explicit value_provider(int offset) : offset_{offset} {}

    int value(phlex::data_cell_index const& index) const
    {
      return static_cast<int>(index.number()) + offset_;
    }

  private:
    int offset_;
  };
}

PHLEX_REGISTER_PROVIDERS(s, config)
{
  s.make<value_provider>(config.get<int>("offset", 1))
    .provide(&value_provider::value)
    .index_set("event")
    .output_product("input", "value");
  s.provide([](phlex::data_cell_index const& index, calibration const* calib) {
     return static_cast<int>(index.number()) + calib->offset;
   })
    .index_set("event", phlex::resource<calibration>{})
    .output_product("input", "number");
}
