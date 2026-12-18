#include "phlex/core/framework_graph.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/handle.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <string>
#include <tuple>

using namespace phlex;
using namespace std::string_literals;

namespace {
  // Provider functions
  int provide_number(data_cell_index const&) { return 3; }
  double provide_temperature(data_cell_index const&) { return 98.5; }
  std::string provide_name(data_cell_index const&) { return "John"; }

  auto no_framework(int num, double temp, std::string const& name)
  {
    return std::make_tuple(num, temp, name);
  }

  auto no_framework_all_refs(int const& num, double const& temp, std::string const& name)
  {
    return std::make_tuple(num, temp, name);
  }

  auto no_framework_all_ptrs(int const* num, double const* temp, std::string const* name)
  {
    return std::make_tuple(*num, *temp, *name);
  }

  auto one_framework_arg(handle<int> num, double temp, std::string const& name)
  {
    return std::make_tuple(*num, temp, name);
  }

  auto all_framework_args(handle<int> const num,
                          handle<double> const temp,
                          handle<std::string> const name)
  {
    return std::make_tuple(*num, *temp, *name);
  }

  void verify_results(int number, double temperature, std::string const& name)
  {
    CHECK(number == 3);
    CHECK(temperature == 98.5);
    CHECK(name == "John");
  }

}

TEST_CASE("Call non-framework functions", "[programming model]")
{
  std::array const input_products{
    product_selector{.creator = "input", .layer = "job", .suffix = "number"},
    product_selector{.creator = "input", .layer = "job", .suffix = "temperature"},
    product_selector{.creator = "input", .layer = "job", .suffix = "name"}};
  std::array const product_suffixes = {"onumber"s, "otemperature"s, "oname"s};
  std::array const result{"result"s};

  auto g = phlex::detail::framework_graph::with_default_driver("test");

  // Register providers
  std::string const layer{"job"};
  g.provide(provide_number, concurrency::unlimited)
    .index_family(layer)
    .output_product("input", "number");
  g.provide(provide_temperature, concurrency::unlimited)
    .index_family(layer)
    .output_product("input", "temperature");
  g.provide(provide_name, concurrency::unlimited)
    .index_family(layer)
    .output_product("input", "name");

  SECTION("No framework")
  {
    g.transform("no_framework", no_framework)
      .input_family(input_products)
      .output_product_suffixes(product_suffixes);
  }
  SECTION("No framework, all references")
  {
    g.transform("no_framework_all_refs", no_framework_all_refs)
      .input_family(input_products)
      .output_product_suffixes(product_suffixes);
  }
  SECTION("No framework, all pointers")
  {
    g.transform("no_framework_all_ptrs", no_framework_all_ptrs)
      .input_family(input_products)
      .output_product_suffixes(product_suffixes);
  }
  SECTION("One framework argument")
  {
    g.transform("one_framework_arg", one_framework_arg)
      .input_family(input_products)
      .output_product_suffixes(product_suffixes);
  }
  SECTION("All framework arguments")
  {
    g.transform("all_framework_args", all_framework_args)
      .input_family(input_products)
      .output_product_suffixes(product_suffixes);
  }

  // The following is invoked for *each* section above
  g.observe("verify_results", verify_results).input_family(input_products);

  g.execute();
}
