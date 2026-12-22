// =======================================================================================
// This is a simple test to ensure that data products are "written" or "output" to an
// output node.
//
// N.B. Output nodes will eventually be replaced with preserver nodes.
// =======================================================================================

#include "phlex/concurrency.hpp"
#include "phlex/core/framework_graph.hpp"
#include "phlex/data_cell_index.hpp"
#include "phlex/experimental/product.hpp"
#include "phlex/experimental/product_specification.hpp"
#include "phlex/experimental/product_store.hpp"
#include "phlex/experimental/type_id.hpp"
#include "phlex/identifier.hpp"
#include "phlex/product_selector.hpp"
#include "phlex/provider_bundle.hpp"
#include "phlex/source.hpp"
#include "plugins/layer_generator.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <map>
#include <ranges>
#include <set>
#include <string>
#include <tuple>
#include <utility>

using namespace phlex;

namespace {
  class product_recorder {
  public:
    explicit product_recorder(std::set<std::string>& products) : products_{&products} {}

    void record(experimental::product_store const& store)
    {
      for (auto const& spec : store | std::views::keys) {
        products_->insert(spec.to_string());
      }
    }

  private:
    std::set<std::string>* products_;
  };

  constexpr std::string brahms() { return "Brahms"; }

  experimental::product_ptr give_me_a_name(data_cell_index const&)
  {
    return experimental::product_for(brahms());
  }

  class test_source : public detail::source {
    provider_bundles create_providers(product_selector const& selector) override
    {
      using namespace experimental;
      provider_bundles bundles;
      identifier const layer{"spill"};
      identifier const stage{"previous_process"};
      experimental::product_specification spec{
        "provide_name", "", experimental::make_type_id<std::string>()};

      if (selector.match(spec, layer, stage)) {
        bundles.push_back(provider_bundle{.provider_function = give_me_a_name,
                                          .max_concurrency = concurrency::unlimited,
                                          .spec = std::move(spec),
                                          .layer = layer,
                                          .stage = stage});
      }
      return bundles;
    }
  };
}

TEST_CASE("Output data products", "[graph]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("spill", {.parent_layer = "job", .count = 1u});

  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  g.add_source<test_source>("test_source");

  auto const provider = g.provide([](data_cell_index const&) -> int { return 17; })
                          .index_set("spill")
                          .output_product("input", "number_from_provider");

  g.transform(
     "square_number",
     [](int const number) -> int { return number * number; },
     concurrency::unlimited)
    .input_family(
      product_selector{.creator = "input", .layer = "spill", .suffix = "number_from_provider"})
    .output_product_suffixes("squared_number");

  // Create another node that requires a data product from an implicit provider.
  g.observe(
     "read_name", [](std::string const& name) { CHECK(name == brahms()); }, concurrency::unlimited)
    .input_family(product_selector{.creator = "provide_name", .layer = "spill"});

  std::set<std::string> products_from_nodes;
  g.make<product_recorder>(products_from_nodes)
    .output("record_numbers", &product_recorder::record, concurrency::serial);

  g.execute();

  CHECK(provider.execution_count() == 1u);
  CHECK(g.execution_count("square_number") == 1u);

  // The "record_numbers" output node should be executed three times:
  //   - once to receive the data store from the explicit provider,
  //   - once to receive the data store from the "provide_name" implicit provider,
  //   - once to receive the data store from the "square_number" transform.
  CHECK(g.execution_count("record_numbers") == 3u);
  CHECK(products_from_nodes == std::set<std::string>{"input/number_from_provider",
                                                     "provide_name/",
                                                     "square_number/squared_number"});
}

TEST_CASE("Multiple output products deliver each store once to each output", "[graph]")
{
  constexpr unsigned num_cells = 3u;
  auto gen = experimental::layer_generator::make();
  gen->add_layer("spill", {.parent_layer = "job", .count = num_cells});

  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  auto const provider = g.provide([](data_cell_index const&) -> int { return 17; })
                          .index_set("spill")
                          .output_product("input", "number");
  g.transform(
     "powers",
     [](int const number) { return std::tuple{number * number, number * number * number}; },
     concurrency::unlimited)
    .input_family(product_selector{.creator = "input", .layer = "spill", .suffix = "number"})
    .output_product_suffixes("squared", "cubed");

  using delivery_counts = std::map<std::pair<std::string, std::size_t>, unsigned>;
  struct store_recorder {
    explicit store_recorder(delivery_counts& counts) : counts{counts} {}

    void record(experimental::product_store const& store)
    {
      auto const creator = store.source().to_string();
      ++counts[{creator, store.index()->number()}];
      if (creator == "powers") {
        // Two products are produced by the "powers" transform.
        CHECK(store.size() == 2uz);
      }
      if (creator == "input") {
        // One product is supplied by the explicit provider with creator "input".
        CHECK(store.size() == 1uz);
      }
    }

    // We use a non-const reference (instead of a pointer) for simpler syntax.
    // Note that store_recorder does not need to be copyable and is used just for testing purposes.
    // NOLINTNEXTLINE(cppcoreguidelines-avoid-const-or-ref-data-members)
    delivery_counts& counts;
  };

  std::array<delivery_counts, 2> deliveries;
  g.make<store_recorder>(deliveries[0])
    .output("record_first", &store_recorder::record, concurrency::serial);
  g.make<store_recorder>(deliveries[1])
    .output("record_second", &store_recorder::record, concurrency::serial);

  g.execute();

  CHECK(provider.execution_count() == num_cells);
  CHECK(g.execution_count("powers") == num_cells);
  // Each output node should be executed twice for each data cell: once for the store from
  // the explicit provider and once for the store from the transform.
  CHECK(g.execution_count("record_first") == 2uz * num_cells);
  CHECK(g.execution_count("record_second") == 2uz * num_cells);
  for (auto const& counts : deliveries) {
    CHECK(counts.size() == 2uz * num_cells);
    for (std::size_t cell = 0; cell != num_cells; ++cell) {
      CHECK(counts.at({"input", cell}) == 1u);
      CHECK(counts.at({"powers", cell}) == 1u);
    }
  }
}
