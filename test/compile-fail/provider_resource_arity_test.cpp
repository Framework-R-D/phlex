#include "phlex/core/framework_graph.hpp"
#include "phlex/model/data_cell_index.hpp"

int main()
{
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.provide([](phlex::data_cell_index const&, int token) { return token; })
    .index_set("job")
    .output_product("input", "");
}
