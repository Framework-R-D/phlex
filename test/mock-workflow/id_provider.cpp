#include "phlex/model/data_cell_index.hpp"
#include "phlex/source.hpp"

PHLEX_REGISTER_PROVIDERS(s)
{
  using namespace phlex;
  s.provide([](data_cell_index const& id) { return id; }).output_product("input", "id", "event");
}
