#include "phlex/core/framework_graph.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "plugins/layer_generator.hpp"

#include <catch2/catch_test_macros.hpp>

#include <functional>
#include <memory>
#include <numeric>
#include <vector>

using namespace phlex;

namespace {
  struct abstract {
    virtual int value() const = 0;
    virtual ~abstract() = default;
  };
  struct derived_a : abstract {
    int value() const override { return 1; }
  };
  struct derived_b : abstract {
    int value() const override { return 2; }
  };

  auto make_derived_as_abstract()
  {
    std::vector<std::unique_ptr<abstract>> vec;
    vec.reserve(2);
    vec.push_back(std::make_unique<derived_a>());
    vec.push_back(std::make_unique<derived_b>());
    return vec;
  }

  int read_abstract(std::vector<std::unique_ptr<abstract>> const& vec)
  {
    return std::transform_reduce(
      vec.begin(), vec.end(), 0, std::plus{}, [](auto const& ptr) -> int { return ptr->value(); });
  }
}

TEST_CASE("Test vector of abstract types")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 1u, .start_at = 1u});

  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  auto const provider = g.provide([](data_cell_index const&) { return make_derived_as_abstract(); })
                          .index_family("event")
                          .output_product("dummy", "thing");
  g.transform("read_thing", read_abstract)
    .input_family(product_selector{.creator = "dummy", .layer = "event", .suffix = "thing"})
    .output_product_suffixes("sum");
  g.observe(
     "verify_sum", [](int sum) { CHECK(sum == 3); }, concurrency::serial)
    .input_family(product_selector{.creator = "read_thing", .layer = "event", .suffix = "sum"});
  g.execute();

  CHECK(provider.execution_count() == 1);
  CHECK(g.execution_count("read_thing") == 1);
}
