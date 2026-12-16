#include "phlex/concurrency.hpp"
#include "phlex/configuration.hpp"
#include "phlex/core/framework_graph.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/handle.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/module.hpp"

#include <boost/json/object.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <string>
#include <tuple>
#include <utility>

using namespace std::string_literals;
using namespace phlex;

namespace {
  struct test_struct {
    // Explicitly test registration of static member function.
    static auto no_framework(int num, double temp, std::string const& name)
    {
      return std::make_tuple(num, temp, name);
    }

    // NOLINTBEGIN(readability-convert-member-functions-to-static)
    // This is a test struct, so it is not important that these functions are non-static.
    auto no_framework_all_refs(int const& num, double const& temp, std::string const& name)
    {
      return std::make_tuple(num, temp, name);
    }

    auto no_framework_all_ptrs(int const* num, double const* temp, std::string const* name) const
    {
      return std::make_tuple(*num, *temp, *name);
    }

    auto one_framework_arg(handle<int> num, double temp, std::string const& name) const
    {
      return std::make_tuple(*num, temp, name);
    }

    auto all_framework_args(handle<int> const num,
                            handle<double> const temp,
                            handle<std::string> const name) const
    {
      return std::make_tuple(*num, *temp, *name);
    }
    // NOLINTEND(readability-convert-member-functions-to-static)
  };

  void verify_results(int number, double temperature, std::string const& name)
  {
    CHECK(number == 3);
    CHECK(temperature == 98.5);
    CHECK(name == "John");
  }

  auto make_product_selector(experimental::identifier suffix)
  {
    return product_selector{.layer = "job", .suffix = std::move(suffix)};
  }

  auto make_product_selector(experimental::node_name creator, experimental::identifier suffix)
  {
    return product_selector{
      .creator = std::move(creator), .layer = "job", .suffix = std::move(suffix)};
  }

  auto input_products()
  {
    return std::array{make_product_selector("input", "number"),
                      make_product_selector("input", "temperature"),
                      make_product_selector("input", "name")};
  }

  void register_input_providers(auto& graph)
  {
    graph
      .provide(
        "provide_number", [](data_cell_index const&) { return 3; }, concurrency::unlimited)
      .output_product("input", "number", "job");
    graph
      .provide(
        "provide_temperature", [](data_cell_index const&) { return 98.5; }, concurrency::unlimited)
      .output_product("input", "temperature", "job");
    graph
      .provide(
        "provide_name",
        [](data_cell_index const&) { return std::string{"John"}; },
        concurrency::unlimited)
      .output_product("input", "name", "job");
  }

  auto transformed_product_suffixes()
  {
    return std::array<std::string, 3>{
      "transformed_number"s, "transformed_temperature"s, "transformed_name"s};
  }
}

TEST_CASE("Call non-framework functions", "[programming model]")
{
  auto const products = input_products();

  auto g = phlex::detail::framework_graph::with_default_driver("test");
  register_input_providers(g);

  SECTION("No framework, static member function")
  {
    g.transform("no_framework", &test_struct::no_framework, concurrency::unlimited)
      .input_family(products)
      .output_product_suffixes(transformed_product_suffixes());
  }

  auto glueball = g.make<test_struct>();
  SECTION("No framework, all references")
  {
    glueball
      .transform(
        "no_framework_all_refs", &test_struct::no_framework_all_refs, concurrency::unlimited)
      .input_family(products)
      .output_product_suffixes(transformed_product_suffixes());
  }
  SECTION("No framework, all pointers")
  {
    glueball
      .transform(
        "no_framework_all_ptrs", &test_struct::no_framework_all_ptrs, concurrency::unlimited)
      .input_family(products)
      .output_product_suffixes(transformed_product_suffixes());
  }
  SECTION("One framework argument")
  {
    glueball.transform("one_framework_arg", &test_struct::one_framework_arg, concurrency::unlimited)
      .input_family(products)
      .output_product_suffixes(transformed_product_suffixes());
  }
  SECTION("All framework arguments")
  {
    glueball
      .transform("all_framework_args", &test_struct::all_framework_args, concurrency::unlimited)
      .input_family(products)
      .output_product_suffixes(transformed_product_suffixes());
  }

  // The following is invoked for *each* section above
  g.observe("verify_results", verify_results)
    .input_family(make_product_selector("transformed_number"),
                  make_product_selector("transformed_temperature"),
                  make_product_selector("transformed_name"));

  g.execute();
}

TEST_CASE("Reuse bound glue object for multiple transforms", "[programming model]")
{
  auto const products = input_products();

  auto g = phlex::detail::framework_graph::with_default_driver("test");
  register_input_providers(g);

  auto glueball = g.make<test_struct>();
  glueball.transform("first_transform", &test_struct::no_framework, concurrency::unlimited)
    .input_family(products)
    .output_product_suffixes(transformed_product_suffixes());
  glueball.transform("second_transform", &test_struct::no_framework, concurrency::unlimited)
    .input_family(products)
    .output_product_suffixes(transformed_product_suffixes());

  g.observe("verify_first", verify_results, concurrency::unlimited)
    .input_family(make_product_selector("first_transform", "transformed_number"),
                  make_product_selector("first_transform", "transformed_temperature"),
                  make_product_selector("first_transform", "transformed_name"));
  g.observe("verify_second", verify_results, concurrency::unlimited)
    .input_family(make_product_selector("second_transform", "transformed_number"),
                  make_product_selector("second_transform", "transformed_temperature"),
                  make_product_selector("second_transform", "transformed_name"));

  g.execute();

  CHECK(g.execution_count("first_transform") == 1);
  CHECK(g.execution_count("second_transform") == 1);
}

TEST_CASE("Internal helper qualifies algorithm names with module proxy plugin label",
          "[programming model]")
{
  boost::json::object raw_config;
  raw_config["module_label"] = "reco";
  configuration const config{raw_config};

  auto g = phlex::detail::framework_graph::with_default_driver("test");
  auto const proxy = g.module_proxy(config);
  auto const bound = proxy.make<test_struct>();

  CHECK(phlex::detail::internal::make_node_name(proxy, "find_hits") ==
        experimental::node_name{"reco:find_hits"});
  CHECK(phlex::detail::internal::make_node_name(bound, "find_hits") ==
        experimental::node_name{"reco:find_hits"});
}
