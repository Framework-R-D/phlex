#include "phlex/data_cell_index.hpp"
#include "phlex/source.hpp"
#include "require_cxx23.hpp"

namespace {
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
    .index_family("event")
    .output_product("input", "value");
  s.provide([](phlex::data_cell_index const& index) { return index.number(); })
    .index_family("event")
    .output_product("input", "number");
}
