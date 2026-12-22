#include "phlex/core/framework_graph.hpp"
#include "phlex/core/resource_api.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "test/resources_for_testing.hpp"

int main()
{
  using phlex::test::custom_token_resource;
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_serialized_resource<custom_token_resource>();
  g.provide([](phlex::data_cell_index const&, int a, int b) { return a + b; })
    .index_set(
      "job", phlex::resource<custom_token_resource>{}, phlex::resource<custom_token_resource>{})
    .output_product("input", "");
}
