#include "phlex/model/data_cell_index.hpp"
#include "phlex/source.hpp"

using namespace phlex;

namespace {
  struct signed_value_provider {
    static int provide_i(data_cell_index const& id) { return static_cast<int>(id.number()); }
  };
}

PHLEX_REGISTER_PROVIDERS(s)
{
  // Explicitly test s.make<T> syntax for provider registration, in addition to the lambda syntax.
  s.make<signed_value_provider>()
    .provide(&signed_value_provider::provide_i)
    .index_family("event")
    .output_product("input", "i");
  s.provide([](data_cell_index const& id) { return -static_cast<int>(id.number()); })
    .index_family("event")
    .output_product("input", "j");
}
