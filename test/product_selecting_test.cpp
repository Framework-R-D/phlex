#include "phlex/concurrency.hpp"
#include "phlex/core/framework_graph.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/core/source.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/handle.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/model/products.hpp"
#include "phlex/model/type_id.hpp"
#include "phlex/provider_bundle.hpp"
#include "plugins/layer_generator.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fmt/format.h>

#include <atomic>
#include <string>
#include <tuple>
#include <utility>

using namespace phlex;
using namespace std::string_literals;

namespace {
  // Provider functions
  int provide_idx(data_cell_index const& dci) { return static_cast<int>(dci.number()); }
  int provide_number(data_cell_index const&) { return 3; }
  double provide_temperature(data_cell_index const& dci)
  {
    return static_cast<double>(dci.number()) * 100.0;
  }
  std::string provide_name(data_cell_index const& dci)
  {
    return fmt::format("John the {}th", dci.number());
  }

  experimental::product_ptr provide_archived_count(data_cell_index const& dci)
  {
    return experimental::product_for(static_cast<int>(dci.number()));
  }

  class archived_count_source : public source {
  public:
    explicit archived_count_source(experimental::provider_function provide) :
      provide_{std::move(provide)}
    {
    }

    provider_bundles create_providers(product_selector const& selector) override
    {
      phlex::experimental::product_specification spec{
        "archived_input", "archived_count", phlex::experimental::make_type_id<int>()};
      if (!selector.match(spec, "event", "previous_process")) {
        return {};
      }
      return {{.provider_function = provide_,
               .max_concurrency = concurrency::unlimited,
               .spec = std::move(spec),
               .layer = "event",
               .stage = "previous_process"}};
    }

  private:
    experimental::provider_function provide_;
  };

  class competing_source : public source {
  public:
    provider_bundles create_providers(product_selector const& selector) override
    {
      provider_bundles result;
      for (auto const* creator : {"reco:find_hits", "other:find_hits"}) {
        experimental::product_specification spec{
          creator, "hits", experimental::make_type_id<int>()};
        if (selector.match(spec, "event", "previous_process")) {
          result.push_back({.provider_function = provide_archived_count,
                            .max_concurrency = concurrency::unlimited,
                            .spec = std::move(spec),
                            .layer = "event",
                            .stage = "previous_process"});
        }
      }
      return result;
    }
  };

  class copy_temperature_once {
  public:
    explicit copy_temperature_once(double const temperature) : temperature_{temperature} {}
    static bool initial_value() { return true; }
    static bool predicate(bool const emit) { return emit; }
    auto unfold(bool const) const { return std::pair{false, temperature_}; }

  private:
    double temperature_;
  };
}

TEST_CASE("Querying products in different ways", "[graph]")
{
  constexpr int num_events = 25;
  std::atomic<int> archived_calls{};
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = num_events});
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  g.add_source<archived_count_source>("archived_count_source",
                                      [&archived_calls](data_cell_index const& dci) {
                                        ++archived_calls;
                                        return provide_archived_count(dci);
                                      });

  // Register providers
  g.provide(provide_number, concurrency::unlimited)
    .index_family("job")
    .output_product("input", "number");
  g.provide(provide_idx, concurrency::unlimited)
    .index_family("event")
    .output_product("input", "evt_number");
  auto const input_temperature = g.provide(provide_temperature, concurrency::unlimited)
                                   .index_family("event")
                                   .output_product("input", "temperature");
  auto const thermometer = g.provide(provide_temperature, concurrency::unlimited)
                             .index_family("event")
                             .output_product("thermometer", "temperature");
  g.provide(provide_name, concurrency::unlimited)
    .index_family("event")
    .output_product("give_name", "name");

  // Duplicate with transform
  g.transform("duplicate_temperature", [](double const& t) { return t; })
    .input_family(product_selector{.creator = "input", .suffix = "temperature"})
    .output_product_suffixes("temperature");

  SECTION("All fields")
  {
    g.transform("all_fields", [](int const& i) { return i + 1; })
      .input_family(product_selector{
        .creator = "input", .layer = "event", .suffix = "evt_number", .stage = "CURRENT"})
      .output_product_suffixes("event_number");
    g.execute();
    CHECK(g.execution_count("all_fields") == num_events);
  }

  SECTION("Graph stage name selects current producers")
  {
    g.transform("named_stage", [](int const& i) { return i + 1; })
      .input_family(product_selector{
        .creator = "input", .layer = "event", .suffix = "evt_number", .stage = "test"})
      .output_product_suffixes("event_number");
    g.execute();
    CHECK(g.execution_count("named_stage") == num_events);
  }

  SECTION("Creator and suffix without layer")
  {
    g.transform("creator_and_suffix_without_layer", [](int const& i) { return i + 1; })
      .input_family(product_selector{.creator = "input", .suffix = "number"})
      .output_product_suffixes("job_number");
    g.execute();
    CHECK(g.execution_count("creator_and_suffix_without_layer") == 1);
  }

  SECTION("Creator and layer, distinguished by type")
  {
    g.transform("name_by_creator_and_layer", [](std::string const& str) { return str; })
      .input_family(product_selector{.creator = "give_name", .layer = "event"})
      .output_product_suffixes("event_name");
    g.observe(
       "verify_name",
       [](std::string const& str, int const& n) { CHECK(str == fmt::format("John the {}th", n)); })
      .input_family(product_selector{.creator = "give_name", .layer = "event"},
                    product_selector{.creator = "input", .layer = "event"});
    g.execute();
    CHECK(g.execution_count("name_by_creator_and_layer") == num_events);
  }

  SECTION("Layer alone, distinguished by type")
  {
    g.transform("name_by_layer_and_type", [](std::string const& str) { return str; })
      .input_family(product_selector{.layer = "event"})
      .output_product_suffixes("new_name");
    g.execute();
    CHECK(g.execution_count("name_by_layer_and_type") == num_events);
  }

  SECTION("Creator only without layer")
  {
    g.transform("temperature_by_creator_without_layer", [](double const& d) { return d; })
      .input_family(product_selector{.creator = "input"})
      .output_product_suffixes("event_temp");
    g.execute();
    CHECK(input_temperature.execution_count() == num_events);
    CHECK(thermometer.execution_count() == 0);
    CHECK(g.execution_count("temperature_by_creator_without_layer") == num_events);
  }

  SECTION("Creator only without layer, after transform")
  {
    g.transform("temperature_from_transform_without_layer", [](double const& d) { return d; })
      .input_family(product_selector{.creator = "duplicate_temperature"})
      .output_product_suffixes("event_temp");
    g.execute();
    CHECK(g.execution_count("temperature_from_transform_without_layer") == num_events);
  }

  SECTION("Predicate and observer inputs without layer")
  {
    g.predicate(
       "even_event_temperature",
       [](double const temperature) { return static_cast<int>(temperature / 100.0) % 2 == 0; },
       concurrency::unlimited)
      .input_family(product_selector{.creator = "input", .suffix = "temperature"});
    g.observe(
       "observe_even_event_temperature", [](double const) {}, concurrency::unlimited)
      .input_family(product_selector{.creator = "input", .suffix = "temperature"})
      .experimental_when("even_event_temperature");
    g.execute();
    CHECK(input_temperature.execution_count() == num_events);
    CHECK(g.execution_count("even_event_temperature") == num_events);
    CHECK(g.execution_count("observe_even_event_temperature") == 13);
  }

  SECTION("Unfold inputs without layer are rejected")
  {
    CHECK_THROWS_WITH(
      g.unfold<copy_temperature_once>("copy_temperature_once",
                                      &copy_temperature_once::predicate,
                                      &copy_temperature_once::unfold,
                                      concurrency::unlimited,
                                      "temperature_copy")
        .input_family(product_selector{.creator = "input", .suffix = "temperature"})
        .output_product_suffixes("temperature"),
      "Must specify layers in the product selectors for node copy_temperature_once:\n"
      "  (Only invalid selectors are listed)\n"
      "  - <suffix temperature (of type <double>) by creator input (of stage [ANY]) in layer "
      "[ANY]>");
  }

  SECTION("Shared implicit provider inputs without layer")
  {
    auto const archived_count =
      product_selector{.creator = "archived_input", .suffix = "archived_count"};
    g.transform("copy_archived_count", [](int const count) { return count; })
      .input_family(archived_count)
      .output_product_suffixes("archived_count_copy");
    g.observe(
       "observe_archived_count",
       [](handle<int> const count) { CHECK(count.stage() == "previous_process"); },
       concurrency::unlimited)
      .input_family(archived_count);
    g.execute();
    CHECK(archived_calls.load() == num_events);
    CHECK(g.execution_count("copy_archived_count") == num_events);
    CHECK(g.execution_count("observe_archived_count") == num_events);
  }

  SECTION("Products from this job, using layer only")
  {
    g.fold(
       "duplicate_temperature",
       [](std::atomic<double>& summary, double temp) { summary += temp; },
       concurrency::unlimited,
       "job")
      .input_family(product_selector{.creator = "input", .layer = "event"})
      .output_product_suffixes("temperature");

    g.transform("layer_only", [](double const& d) { return d; })
      .input_family(product_selector{.layer = "job"})
      .output_product_suffixes("job_temp");
    g.execute();
    CHECK(g.execution_count("layer_only") == 1);
  }

  SECTION("Ambiguous product selector with different suffixes is rejected")
  {
    g.transform("both_temperatures", [](double const& t) { return std::tuple{t, t}; })
      .input_family(product_selector{.creator = "input", .suffix = "temperature"})
      .output_product_suffixes("temperature_c", "temperature_f");
    g.observe("ambiguous_suffix", [](double const&) {})
      .input_family(product_selector{.creator = "both_temperatures"});
    CHECK_THROWS_WITH(g.execute(), "Ambiguous product selector -- see errors");
  }

  SECTION("Ambiguous product selector with different creators is rejected")
  {
    g.transform("another_temperature", [](double const& t) { return t; })
      .input_family(product_selector{.creator = "input", .suffix = "temperature"})
      .output_product_suffixes("temperature");
    g.observe("ambiguous_creator", [](double const&) {})
      .input_family(product_selector{.suffix = "temperature"});
    CHECK_THROWS_WITH(g.execute(), "Ambiguous product selector -- see errors");
  }
}

TEST_CASE("Implicit provider selection is independent of input order", "[graph]")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("event", {.parent_layer = "job", .count = 1});
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  g.add_source<competing_source>("competing");
  auto const narrow =
    product_selector{.creator = "reco:find_hits", .layer = "event", .suffix = "hits"};
  auto const broad = product_selector{.layer = "event", .suffix = "hits"};
  SECTION("Narrow input first")
  {
    g.observe("a_narrow", [](int) {}).input_family(narrow);
    g.observe("z_broad", [](int) {}).input_family(broad);
  }
  SECTION("Broad input first")
  {
    g.observe("a_broad", [](int) {}).input_family(broad);
    g.observe("z_narrow", [](int) {}).input_family(narrow);
  }
  CHECK_THROWS_WITH(g.execute(), Catch::Matchers::ContainsSubstring("Multiple implicit providers"));
}
