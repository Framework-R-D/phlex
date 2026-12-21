#include "phlex/concurrency.hpp"
#include "phlex/configuration.hpp"
#include "phlex/core/framework_graph.hpp"
#include "phlex/core/make_computational_edges.hpp"
#include "phlex/core/node_catalog.hpp"
#include "phlex/core/observer_node.hpp"
#include "phlex/core/provider_node.hpp"
#include "phlex/core/resource/catalog.hpp"
#include "phlex/data_cell_index.hpp"
#include "phlex/experimental/product.hpp"
#include "phlex/experimental/product_specification.hpp"
#include "phlex/experimental/product_store.hpp"
#include "phlex/experimental/type_id.hpp"
#include "phlex/handle.hpp"
#include "phlex/identifier.hpp"
#include "phlex/metaprogramming/delegate.hpp"
#include "phlex/node_name.hpp"
#include "phlex/product_selector.hpp"
#include "phlex/provider_bundle.hpp"
#include "phlex/source.hpp"
#include "plugins/layer_generator.hpp"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <oneapi/tbb/flow_graph.h>
#include <spdlog/spdlog.h>

#include <atomic>
#include <cstddef>
#include <map>
#include <memory>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

using namespace phlex;
using Catch::Matchers::ContainsSubstring;

namespace {
  template <typename T>
  concept move_only_builder = std::is_move_constructible_v<T> && !std::is_copy_constructible_v<T> &&
                              !std::is_copy_assignable_v<T> && !std::is_move_assignable_v<T>;

  template <typename Registration>
  concept accepts_output_product = requires(Registration registration) {
    registration.output_product("vertices_maker", "happy_vertices", "previous_process");
  };

  struct vertex_collection {
    std::size_t data;
    static auto make(std::size_t i) { return vertex_collection{i}; }
  };

  // Provider algorithms
  vertex_collection give_me_vertices(data_cell_index const& id)
  {
    spdlog::info("give_me_vertices: {}", id.number());
    return vertex_collection::make(id.number());
  }

  // Type-erased provider function
  experimental::product_ptr give_me_vertices_erased(data_cell_index const& id)
  {
    spdlog::info("give_me_vertices_erased: {}", id.number());
    return experimental::product_for(vertex_collection::make(id.number()));
  }

  experimental::product_ptr give_me_count_erased(data_cell_index const& id)
  {
    return experimental::product_for(static_cast<int>(id.number()));
  }

  // Vertices source for implicit provider test
  class vertices_source : public phlex::source {
  public:
    vertices_source(std::string_view stage_name = "previous_process",
                    node_name creator = "vertices_maker") :
      stage_{stage_name}, creator_{std::move(creator)}
    {
    }
    provider_bundles create_providers(product_selector const& selector) override
    {
      using namespace experimental;
      provider_bundles bundles;
      identifier const layer{"spill"};
      experimental::product_specification spec{
        creator_, "happy_vertices", experimental::make_type_id<vertex_collection>()};

      if (selector.match(spec, layer, stage_)) {
        bundles.push_back(provider_bundle{.provider_function = give_me_vertices_erased,
                                          .max_concurrency = concurrency::unlimited,
                                          .spec = std::move(spec),
                                          .layer = layer,
                                          .stage = stage_});
      }

      experimental::product_specification int_spec{
        creator_, "num_happy_vertices", experimental::make_type_id<int>()};
      if (selector.match(int_spec, layer, stage_)) {
        bundles.push_back(provider_bundle{.provider_function = give_me_count_erased,
                                          .max_concurrency = concurrency::unlimited,
                                          .spec = std::move(int_spec),
                                          .layer = layer,
                                          .stage = stage_});
      }
      return bundles;
    }

  private:
    identifier stage_;
    node_name creator_;
  };

  class current_stage_source : public phlex::source {
  public:
    provider_bundles create_providers(product_selector const& selector) override
    {
      experimental::product_specification spec{
        "vertices_maker", "happy_vertices", experimental::make_type_id<vertex_collection>()};
      CHECK(selector.match(spec, "job", "CURRENT"));
      return {{.provider_function = give_me_vertices_erased,
               .max_concurrency = concurrency::unlimited,
               .spec = std::move(spec),
               .layer = "job",
               .stage = "CURRENT"}};
    }
  };

  class inconsistent_concurrency_source : public phlex::source {
  public:
    provider_bundles create_providers(product_selector const& selector) override
    {
      experimental::product_specification spec{
        "vertices_maker", "happy_vertices", experimental::make_type_id<vertex_collection>()};
      if (!selector.match(spec, "spill", "previous_process")) {
        return {};
      }
      return {{.provider_function = give_me_vertices_erased,
               .max_concurrency = calls_++ == 0 ? concurrency::serial : concurrency::unlimited,
               .spec = std::move(spec),
               .layer = "spill",
               .stage = "previous_process"}};
    }

  private:
    unsigned calls_{};
  };

  class missing_product_source : public phlex::source {
  public:
    provider_bundles create_providers(product_selector const& selector) override
    {
      experimental::product_specification spec{
        "vertices_maker", "happy_vertices", experimental::make_type_id<vertex_collection>()};
      if (selector.creator && selector.match(spec, "spill", "previous_process")) {
        return {{.provider_function = give_me_vertices_erased,
                 .max_concurrency = concurrency::unlimited,
                 .spec = std::move(spec),
                 .layer = "spill",
                 .stage = "previous_process"}};
      }
      return {};
    }
  };

  class omitted_creator_vertices_source : public phlex::source {
  public:
    provider_bundles create_providers(product_selector const& selector) override
    {
      experimental::product_specification spec{
        "vertices_maker", "happy_vertices", experimental::make_type_id<vertex_collection>()};
      if (!selector.creator && selector.match(spec, "spill", "previous_process")) {
        return {{.provider_function = give_me_vertices_erased,
                 .max_concurrency = concurrency::unlimited,
                 .spec = std::move(spec),
                 .layer = "spill",
                 .stage = "previous_process"}};
      }
      return {};
    }
  };

  // Deliberately bypass selector matching so graph startup can validate the reply.
  class fixed_reply_source : public phlex::source {
  public:
    explicit fixed_reply_source(provider_bundles bundles) : bundles_{std::move(bundles)} {}

    provider_bundles create_providers(product_selector const&) override { return bundles_; }

  private:
    provider_bundles bundles_;
  };

  enum class small_count : unsigned char { one = 1 };

  class exact_count_source : public phlex::source {
  public:
    provider_bundles create_providers(product_selector const& selector) override
    {
      auto count = []<class T>(T value) -> provider_bundles {
        return {{.provider_function =
                   [value](data_cell_index const&) { return experimental::product_for(value); },
                 .max_concurrency = concurrency::unlimited,
                 .spec = {"input:count", "count", experimental::make_type_id<T>()},
                 .layer = "job",
                 .stage = "previous_process"}};
      };
      if (!selector.type.has_exact_type()) {
        return {};
      }
      if (selector.type.exact_compare(experimental::make_type_id<small_count>())) {
        return count(small_count::one);
      }
      if (selector.type.exact_compare(experimental::make_type_id<unsigned char>())) {
        return count(static_cast<unsigned char>(1));
      }
      return {};
    }
  };

  unsigned pass_on(vertex_collection const& vertices) { return vertices.data; }

  struct recorded_store {
    node_name creator;
    identifier stage;
    identifier layer;
    std::vector<experimental::product_specification> specs;
  };

  class store_recorder {
  public:
    explicit store_recorder(std::vector<recorded_store>& stores) : stores_{&stores} {}

    void record(experimental::product_store const& store)
    {
      stores_->push_back({.creator = store.source(),
                          .stage = store.stage(),
                          .layer = store.layer_name(),
                          .specs = store | std::views::keys | std::ranges::to<std::vector>()});
    }

  private:
    std::vector<recorded_store>* stores_;
  };

  class same_type_vertices_source : public phlex::source {
  public:
    provider_bundles create_providers(product_selector const& selector) override
    {
      using namespace experimental;
      provider_bundles bundles;
      identifier const layer{"spill"};
      identifier const stage{"previous_process"};

      for (auto const* suffix : {"happy_vertices", "other_vertices"}) {
        product_specification spec{"vertices_maker", suffix, make_type_id<vertex_collection>()};
        if (selector.match(spec, layer, stage)) {
          bundles.push_back(provider_bundle{.provider_function = give_me_vertices_erased,
                                            .max_concurrency = concurrency::unlimited,
                                            .spec = std::move(spec),
                                            .layer = layer,
                                            .stage = stage});
        }
      }
      return bundles;
    }
  };

  class empty_suffix_vertices_source : public phlex::source {
  public:
    provider_bundles create_providers(product_selector const& selector) override
    {
      using namespace experimental;
      provider_bundles bundles;
      identifier const layer{"spill"};
      identifier const stage{"previous_process"};

      product_specification vertices_spec{"vertices_maker", "", make_type_id<vertex_collection>()};
      if (selector.match(vertices_spec, layer, stage)) {
        bundles.push_back(provider_bundle{.provider_function = give_me_vertices_erased,
                                          .max_concurrency = concurrency::unlimited,
                                          .spec = std::move(vertices_spec),
                                          .layer = layer,
                                          .stage = stage});
      }

      product_specification count_spec{"vertices_maker", "", make_type_id<int>()};
      if (selector.match(count_spec, layer, stage)) {
        bundles.push_back(provider_bundle{.provider_function = give_me_count_erased,
                                          .max_concurrency = concurrency::unlimited,
                                          .spec = std::move(count_spec),
                                          .layer = layer,
                                          .stage = stage});
      }
      return bundles;
    }
  };

  class non_aggregate_tracks {
  public:
    explicit non_aggregate_tracks(std::size_t count) : count_{count} {}
    std::size_t count() const noexcept { return count_; }

  private:
    std::size_t count_;
  };

  class non_aggregate_clusters {
  public:
    explicit non_aggregate_clusters(double energy) : energy_{energy} {}
    double energy() const noexcept { return energy_; }

  private:
    double energy_;
  };

  class non_aggregate_products_source : public phlex::source {
  public:
    provider_bundles create_providers(product_selector const& selector) override
    {
      using namespace experimental;
      provider_bundles bundles;
      identifier const layer{"spill"};
      identifier const stage{"previous_process"};

      auto give_tracks = [](data_cell_index const& id) {
        return product_for(non_aggregate_tracks{id.number() + 3u});
      };
      auto give_clusters = [](data_cell_index const& id) {
        return product_for(non_aggregate_clusters{static_cast<double>(id.number()) + 1.5});
      };

      product_specification tracks_spec{"vertices_maker", "", make_type_id<non_aggregate_tracks>()};
      if (selector.match(tracks_spec, layer, stage) &&
          (!selector.type.has_exact_type() || selector.type.exact_compare(tracks_spec.type()))) {
        bundles.push_back(provider_bundle{.provider_function = give_tracks,
                                          .max_concurrency = concurrency::unlimited,
                                          .spec = std::move(tracks_spec),
                                          .layer = layer,
                                          .stage = stage});
      }

      product_specification clusters_spec{
        "vertices_maker", "", make_type_id<non_aggregate_clusters>()};
      if (selector.match(clusters_spec, layer, stage) &&
          (!selector.type.has_exact_type() || selector.type.exact_compare(clusters_spec.type()))) {
        bundles.push_back(provider_bundle{.provider_function = give_clusters,
                                          .max_concurrency = concurrency::unlimited,
                                          .spec = std::move(clusters_spec),
                                          .layer = layer,
                                          .stage = stage});
      }
      return bundles;
    }
  };
}

TEST_CASE("Provider nodes preserve the bundle origin and advertised product creator")
{
  tbb::flow::graph graph;
  experimental::product_specification const spec{
    "reco:vertices_maker", "happy_vertices", experimental::make_type_id<vertex_collection>()};
  provider_bundle const bundle{.provider_function = give_me_vertices_erased,
                               .max_concurrency = concurrency::unlimited,
                               .spec = spec,
                               .layer = "spill",
                               .stage = "previous_process"};

  detail::implicit_provider_node const node{graph, bundle, "reader", "input"};
  CHECK_THAT(
    node.origin(),
    ContainsSubstring("provider_test.cpp:" + std::to_string(bundle.location.line()) + ":"));
  CHECK(node.output_product() == spec);

  detail::implicit_provider_node const same_name{graph, bundle, "reader", "reader"};
  CHECK_THAT(same_name.origin(), ContainsSubstring("Source plugin 'reader', source location "));
}

TEST_CASE("Explicit providers")
{
  constexpr auto num_spills{3u};

  auto gen = experimental::layer_generator::make();
  gen->add_layer("spill", {.parent_layer = "job", .count = num_spills, .start_at = 1u});

  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);

  auto registration = g.provide(give_me_vertices, concurrency::unlimited);
  static_assert(move_only_builder<decltype(registration)>);
  // A legacy layer argument must not silently become the product stage.
  static_assert(!accepts_output_product<decltype(registration)>);
  auto output = registration.index_set("spill");
  static_assert(move_only_builder<decltype(output)>);
  static_assert(accepts_output_product<decltype(output)>);
  auto const provider = output.output_product("vertices_maker", "happy_vertices");

  g.transform("passer", pass_on, concurrency::unlimited)
    .input_family(
      product_selector{.creator = "vertices_maker", .layer = "spill", .suffix = "happy_vertices"});
  g.observe(
     "verify_explicit_stage",
     [](handle<vertex_collection> h) { CHECK(h.stage() == "test"); },
     concurrency::unlimited)
    .input_family(
      product_selector{.creator = "vertices_maker", .layer = "spill", .suffix = "happy_vertices"});
  g.observe(
     "verify_named_stage",
     [](handle<vertex_collection> h) { CHECK(h.stage() == "test"); },
     concurrency::unlimited)
    .input_family(product_selector{
      .creator = "vertices_maker", .layer = "spill", .suffix = "happy_vertices", .stage = "test"});
  g.execute();

  CHECK(g.execution_count("passer") == num_spills);
  CHECK(provider.execution_count() == num_spills);
  CHECK(g.execution_count("verify_explicit_stage") == num_spills);
  CHECK(g.execution_count("verify_named_stage") == num_spills);
}

TEST_CASE("Specifying current stage does not match a provider from another stage")
{
  auto g = phlex::detail::framework_graph::with_default_driver("test");
  g.provide(give_me_vertices, concurrency::unlimited)
    .index_set("job")
    .output_product("vertices_maker", "happy_vertices", "previous_process");

  std::string_view stage_name;
  SECTION("Specify named current stage") { stage_name = "test"; }
  SECTION("Specify CURRENT stage") { stage_name = "CURRENT"; }

  // The following is run for *both* sections above.
  g.observe(
     "observer", [](vertex_collection const&) {}, concurrency::unlimited)
    .input_family(product_selector{.creator = "vertices_maker",
                                   .layer = "job",
                                   .suffix = "happy_vertices",
                                   .stage = identifier{stage_name}});

  CHECK_THROWS_WITH(g.execute(),
                    ContainsSubstring("No provider found for the following required products:"));
}

TEST_CASE("Explicit Provider Ambiguity")
{
  auto g = phlex::detail::framework_graph::with_default_driver("test");

  // Distinct products can still match a selector that omits the stage.
  g.provide(give_me_vertices, concurrency::unlimited)
    .index_set("job")
    .output_product("vertices_maker", "happy_vertices", "previous_process");
  g.provide(give_me_vertices, concurrency::unlimited)
    .index_set("job")
    .output_product("vertices_maker", "happy_vertices");

  g.transform("passer", pass_on, concurrency::unlimited)
    .input_family(
      product_selector{.creator = "vertices_maker", .layer = "job", .suffix = "happy_vertices"});

  CHECK_THROWS_WITH(
    g.execute(),
    ContainsSubstring("Multiple explicit providers found for <suffix happy_vertices") &&
      ContainsSubstring("by creator vertices_maker") && ContainsSubstring("in layer job") &&
      ContainsSubstring("Provider, source location ") && ContainsSubstring("provider_test.cpp:") &&
      ContainsSubstring("spec: vertices_maker/happy_vertices"));
}

TEST_CASE("Implicit providers")
{
  constexpr auto num_spills{3u};

  auto gen = experimental::layer_generator::make();
  gen->add_layer("spill", {.parent_layer = "job", .count = num_spills, .start_at = 1u});

  std::atomic<std::size_t> calls{};
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  provider_bundle const bundle{
    .provider_function =
      [&calls](data_cell_index const& id) {
        ++calls;
        return give_me_vertices_erased(id);
      },
    .max_concurrency = concurrency::unlimited,
    .spec = {"vertices_maker", "happy_vertices", experimental::make_type_id<vertex_collection>()},
    .layer = "spill",
    .stage = "previous_process"};
  g.add_source<fixed_reply_source>("vertices_source", provider_bundles{bundle});

  g.transform("passer", pass_on, concurrency::unlimited)
    .input_family(
      product_selector{.creator = "vertices_maker", .layer = "spill", .suffix = "happy_vertices"});

  g.observe(
     "verify_implicit_stage",
     [](handle<vertex_collection> h) { CHECK(h.stage() == "previous_process"); },
     concurrency::unlimited)
    .input_family(
      product_selector{.creator = "vertices_maker", .layer = "spill", .suffix = "happy_vertices"});
  g.execute();

  CHECK(calls.load() == num_spills);
  CHECK(g.execution_count("passer") == num_spills);
  CHECK(g.execution_count("verify_implicit_stage") == num_spills);
}

TEST_CASE("Repeated implicit candidates must have consistent concurrency")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("spill", {.parent_layer = "job", .count = 1u});
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  g.add_source<inconsistent_concurrency_source>("source");
  auto const selector =
    product_selector{.creator = "vertices_maker", .layer = "spill", .suffix = "happy_vertices"};
  g.observe("first", [](vertex_collection const&) {}).input_family(selector);
  g.observe("second", [](vertex_collection const&) {}).input_family(selector);
  CHECK_THROWS_WITH(g.execute(), ContainsSubstring("inconsistent concurrency"));
}

TEST_CASE("An independently unresolved input cannot reuse another input's provider")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("spill", {.parent_layer = "job", .count = 1u});
  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(gen);
  g.add_source<missing_product_source>("source");
  auto const narrow = product_selector{.creator = "vertices_maker", .layer = "spill"};
  auto const broad = product_selector{.layer = "spill"};
  std::string unmatched;
  std::string matched;
  SECTION("Narrow first")
  {
    matched = "a_narrow";
    unmatched = "z_broad";
    g.observe(matched, [](vertex_collection const&) {}).input_family(narrow);
    g.observe(unmatched, [](vertex_collection const&) {}).input_family(broad);
  }
  SECTION("Broad first")
  {
    unmatched = "a_broad";
    matched = "z_narrow";
    g.observe(unmatched, [](vertex_collection const&) {}).input_family(broad);
    g.observe(matched, [](vertex_collection const&) {}).input_family(narrow);
  }
  CHECK_THROWS_WITH(g.execute(),
                    ContainsSubstring("No provider found") &&
                      ContainsSubstring("Node '" + unmatched + "' requires product") &&
                      !ContainsSubstring(matched));
}

TEST_CASE("Implicit provider cannot use the reserved CURRENT stage")
{
  auto g = phlex::detail::framework_graph::with_default_driver("test");
  g.add_source<current_stage_source>("current_stage_source");
  g.observe(
     "observer", [](vertex_collection const&) {}, concurrency::unlimited)
    .input_family(
      product_selector{.creator = "vertices_maker", .layer = "job", .suffix = "happy_vertices"});

  CHECK_THROWS_WITH(g.execute(),
                    ContainsSubstring("Implicit provider for product") &&
                      ContainsSubstring("has stage 'CURRENT', which is reserved"));
}

TEST_CASE("An implicit source resolves CURRENT in the graph stage")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("spill", {.parent_layer = "job", .count = 1u});
  auto g = phlex::detail::framework_graph::without_driver("this_process");
  g.add_driver(gen);
  g.add_source<vertices_source>("source", "this_process");
  g.observe("observer", [](handle<vertex_collection> h) { CHECK(h.stage() == "this_process"); })
    .input_family({.creator = "vertices_maker", .layer = "spill", .stage = "CURRENT"});
  g.execute();
  CHECK(g.execution_count("observer") == 1);
}

TEST_CASE("An implicit source cannot return a nonmatching bundle")
{
  auto g = phlex::detail::framework_graph::with_default_driver("test");
  g.add_source<fixed_reply_source>(
    "wrong_source",
    provider_bundles{{.provider_function = give_me_vertices_erased,
                      .max_concurrency = concurrency::unlimited,
                      .spec = {"other:vertices",
                               "happy_vertices",
                               experimental::make_type_id<vertex_collection>()},
                      .layer = "job",
                      .stage = "previous_process"}});
  g.observe("observer", [](vertex_collection const&) {})
    .input_family({.creator = "reco:vertices", .layer = "job", .suffix = "happy_vertices"});

  CHECK_THROWS_WITH(g.execute(),
                    ContainsSubstring("does not match") && ContainsSubstring("wrong_source") &&
                      ContainsSubstring("other:vertices/happy_vertices") &&
                      ContainsSubstring("reco:vertices"));
}

TEST_CASE("An implicit bundle must advertise an exact type even when it is the only candidate")
{
  auto g = phlex::detail::framework_graph::with_default_driver("test");
  g.add_source<fixed_reply_source>(
    "untyped_source",
    provider_bundles{{.provider_function = give_me_count_erased,
                      .max_concurrency = concurrency::unlimited,
                      .spec = {"input:count", "count", experimental::type_id{}},
                      .layer = "job",
                      .stage = "previous_process"}});
  g.observe("observer", [](int) {})
    .input_family({.creator = "input:count", .layer = "job", .suffix = "count"});

  CHECK_THROWS_WITH(g.execute(),
                    ContainsSubstring("missing exact C++ type") &&
                      ContainsSubstring("untyped_source"));
}

TEST_CASE("An implicit bundle must match the input's known exact C++ type")
{
  enum class count : unsigned char { one = 1 };
  auto g = phlex::detail::framework_graph::with_default_driver("test");
  g.add_source<fixed_reply_source>(
    "wrong_type",
    provider_bundles{
      {.provider_function =
         [](data_cell_index const&) { return experimental::product_for(count::one); },
       .max_concurrency = concurrency::unlimited,
       .spec = {"input:count", "count", experimental::make_type_id<count>()},
       .layer = "job",
       .stage = "previous_process"}});
  g.observe("observer", [](unsigned char) {})
    .input_family({.creator = "input:count", .layer = "job", .suffix = "count"});

  CHECK_THROWS_WITH(g.execute(),
                    ContainsSubstring("exact C++ type mismatch") &&
                      ContainsSubstring("wrong_type") && ContainsSubstring("unsigned char"));
}

// Under Phlex's current structural type_id model, make_type_id<small_count>() maps the enum to its
// underlying type (unsigned char), so product_specification::operator== treats small_count and
// unsigned char as the same structural specification even though their exact C++ types differ.
// Because products::find_product() and resolve_in_store() currently compare product_specification
// structurally, find_shared_provider() rejects a source that advertises conflicting exact C++ types
// for the same structural specification rather than allowing runtime misrouting.
TEST_CASE("Repeated implicit candidates must advertise consistent exact C++ types")
{
  auto g = phlex::detail::framework_graph::with_default_driver("test");
  g.add_source<exact_count_source>("counts");
  auto const input = product_selector{.creator = "input:count", .layer = "job", .suffix = "count"};
  g.observe("a_enum", [](small_count) {}).input_family(input);
  g.observe("b_byte", [](unsigned char) {}).input_family(input);

  CHECK_THROWS_WITH(g.execute(),
                    ContainsSubstring("inconsistent exact C++ types") &&
                      ContainsSubstring("counts") && ContainsSubstring("input:count/count"));
}

TEST_CASE("Throw when two sources with the same name are registered")
{
  auto g = phlex::detail::framework_graph::with_default_driver("test");
  g.add_source<vertices_source>("vertices_source");
  g.add_source<vertices_source>("vertices_source");

  CHECK_THROWS_WITH(g.execute(),
                    ContainsSubstring("Source with name 'vertices_source' already exists"));
}

TEST_CASE("Throw when no provider found for required product")
{
  auto g = phlex::detail::framework_graph::with_default_driver("test");

  // Register an observer that needs a product from a creator that does not exist in the graph.
  // Since there is no matching provider, make_computational_edges should throw listing all
  // unmatched products.
  g.observe(
     "observer", [](unsigned int const) {}, concurrency::unlimited)
    .input_family(product_selector{.creator = "nonexistent_creator", .layer = "job"});

  CHECK_THROWS_WITH(g.execute(),
                    ContainsSubstring("No provider found for the following required products:") &&
                      ContainsSubstring("nonexistent_creator") && ContainsSubstring("job"));
}

TEST_CASE("Throw when two implicit providers are found for the same product")
{
  auto g = phlex::detail::framework_graph::with_default_driver("test");

  // Register two sources that can provide the same product
  g.add_source<vertices_source>("vertices_source_1");
  g.add_source<vertices_source>("vertices_source_2");

  g.transform("passer", pass_on, concurrency::unlimited)
    .input_family(
      product_selector{.creator = "vertices_maker", .layer = "spill", .suffix = "happy_vertices"});

  CHECK_THROWS_WITH(
    g.execute(),
    ContainsSubstring("Multiple implicit providers found for product '<suffix happy_vertices") &&
      ContainsSubstring("by creator vertices_maker") && ContainsSubstring("in layer spill") &&
      ContainsSubstring("node 'passer'") &&
      ContainsSubstring("Source 'vertices_source_1', source location ") &&
      ContainsSubstring("Source 'vertices_source_2', source location ") &&
      ContainsSubstring("vertices_maker/happy_vertices") &&
      ContainsSubstring("stage: previous_process"));
}

TEST_CASE("A single source can return duplicate or ambiguous implicit candidates")
{
  auto g = phlex::detail::framework_graph::with_default_driver("test");
  provider_bundle const bundle{
    .provider_function = give_me_vertices_erased,
    .max_concurrency = concurrency::unlimited,
    .spec = {"reco:vertices", "happy_vertices", experimental::make_type_id<vertex_collection>()},
    .layer = "job",
    .stage = "previous_process"};
  g.observe("observer", [](vertex_collection const&) {}).input_family({.creator = "reco:vertices"});

  SECTION("Identical candidates are duplicates")
  {
    g.add_source<fixed_reply_source>("duplicate_source", provider_bundles{bundle, bundle});
    CHECK_THROWS_WITH(g.execute(),
                      ContainsSubstring("duplicate implicit candidate") &&
                        ContainsSubstring("provider_test.cpp:") &&
                        ContainsSubstring("duplicate_source") &&
                        ContainsSubstring("reco:vertices/happy_vertices"));
  }

  SECTION("Distinct candidates are ambiguous")
  {
    auto other = bundle;
    SECTION("Different layers") { other.layer = "spill"; }
    SECTION("Different stages") { other.stage = "another_process"; }
    g.add_source<fixed_reply_source>("source", provider_bundles{bundle, other});
    CHECK_THROWS_WITH(g.execute(), ContainsSubstring("Multiple implicit providers found"));
  }
}

TEST_CASE("An untyped selector distinguishes implicit candidates by exact C++ type")
{
  exact_count_source counts;
  auto const enums = counts.create_providers({.type = experimental::make_type_id<small_count>()});
  auto const bytes = counts.create_providers({.type = experimental::make_type_id<unsigned char>()});
  REQUIRE(enums.size() == 1u);
  REQUIRE(bytes.size() == 1u);
  REQUIRE(enums.front().spec == bytes.front().spec);

  tbb::flow::graph graph;
  detail::resource_catalog resources;
  detail::node_catalog nodes;
  nodes.sources["counts"].instance =
    std::make_unique<fixed_reply_source>(provider_bundles{enums.front(), bytes.front()});

  // Normal registration would infer the selector's exact type from the observer parameter.
  detail::algorithm_bits alg{std::shared_ptr<detail::void_tag>{}, [](small_count) {}};
  nodes.observers.try_emplace("observer",
                              std::make_unique<detail::observer_node<decltype(alg)>>(
                                "observer",
                                1u,
                                std::vector<std::string>{},
                                graph,
                                std::move(alg),
                                product_selectors{{.creator = "input:count", .layer = "job"}},
                                resources));
  std::map<std::string, detail::filter> filters;
  CHECK_THROWS_WITH(detail::make_computational_edges(nodes, filters, graph, "test"),
                    ContainsSubstring("Multiple implicit providers found"));
}

TEST_CASE("An unused explicit provider stays idle alongside an implicit provider")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("spill", {.parent_layer = "job", .count = 1u});

  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(std::move(gen));
  auto const unused = g.provide(give_me_vertices, concurrency::unlimited)
                        .index_set("job")
                        .output_product("other_creator", "other_vertices");
  g.add_source<vertices_source>("vertices_source");
  g.transform("passer", pass_on, concurrency::unlimited)
    .input_family(
      product_selector{.creator = "vertices_maker", .layer = "spill", .suffix = "happy_vertices"});

  g.execute();
  CHECK(unused.execution_count() == 0);
  CHECK(g.execution_count("passer") == 1);
}

TEST_CASE("Implicit providers can supply multiple products from one creator")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("spill", {.parent_layer = "job", .count = 1u});

  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(std::move(gen));
  g.add_source<vertices_source>("duplicate_vertices_source");

  g.transform("passer", pass_on, concurrency::unlimited)
    .input_family(
      product_selector{.creator = "vertices_maker", .layer = "spill", .suffix = "happy_vertices"});
  g.observe(
     "observer",
     [](handle<int> count) {
       CHECK(*count == 0);
       CHECK(count.creator().algorithm == "vertices_maker");
       CHECK(count.creator().plugin.empty());
     },
     concurrency::unlimited)
    .input_family(product_selector{
      .creator = "vertices_maker", .layer = "spill", .suffix = "num_happy_vertices"});

  g.execute();
  CHECK(g.execution_count("passer") == 1);
  CHECK(g.execution_count("observer") == 1);
}

TEST_CASE("Implicit providers for same-creator products with distinct suffixes preserve the "
          "product creator in product_store")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("spill", {.parent_layer = "job", .count = 1u});

  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(std::move(gen));
  g.add_source<same_type_vertices_source>("vertices_source");

  g.observe(
     "observe_happy", [](vertex_collection const&) {}, concurrency::unlimited)
    .input_family(
      product_selector{.creator = "vertices_maker", .layer = "spill", .suffix = "happy_vertices"});
  g.observe(
     "observe_other", [](vertex_collection const&) {}, concurrency::unlimited)
    .input_family(
      product_selector{.creator = "vertices_maker", .layer = "spill", .suffix = "other_vertices"});

  std::vector<recorded_store> stores;
  g.make<store_recorder>(stores).output(
    "record_stores", &store_recorder::record, concurrency::serial);

  g.execute();

  REQUIRE(stores.size() == 2u);
  std::set<std::string> seen_products;
  for (auto const& store : stores) {
    REQUIRE(store.specs.size() == 1u);
    auto const& spec = store.specs.front();
    INFO("Product specification: " << spec.to_string());
    CHECK(store.creator.to_string() == "vertices_maker");
    CHECK(store.creator == spec.creator());
    CHECK(store.stage == "previous_process");
    CHECK(store.layer == "spill");
    seen_products.insert(spec.to_string());
  }
  CHECK(seen_products ==
        std::set<std::string>{"vertices_maker/happy_vertices", "vertices_maker/other_vertices"});
}

TEST_CASE("Implicit providers for same-creator products with distinct types and empty suffixes "
          "preserve the product creator in product_store")
{
  auto gen = experimental::layer_generator::make();
  gen->add_layer("spill", {.parent_layer = "job", .count = 1u});

  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(std::move(gen));
  g.add_source<empty_suffix_vertices_source>("vertices_source");

  g.observe(
     "observe_vertices", [](vertex_collection const&) {}, concurrency::unlimited)
    .input_family(product_selector{.creator = "vertices_maker", .layer = "spill", .suffix = ""});
  g.observe(
     "observe_count", [](int) {}, concurrency::unlimited)
    .input_family(product_selector{.creator = "vertices_maker", .layer = "spill", .suffix = ""});

  std::vector<recorded_store> stores;
  g.make<store_recorder>(stores).output(
    "record_stores", &store_recorder::record, concurrency::serial);

  g.execute();

  REQUIRE(stores.size() == 2u);
  bool saw_vertices = false;
  bool saw_count = false;
  for (auto const& store : stores) {
    REQUIRE(store.specs.size() == 1u);
    auto const& spec = store.specs.front();
    REQUIRE(spec.type().has_exact_type());
    INFO("Product type: " << spec.type().exact_name());
    saw_vertices = saw_vertices || (spec.type().exact_type() == typeid(vertex_collection));
    saw_count = saw_count || (spec.type().exact_type() == typeid(int));
    CHECK(spec.suffix().text().empty());
    CHECK(store.creator.to_string() == "vertices_maker");
    CHECK(store.creator == spec.creator());
    CHECK(store.stage == "previous_process");
    CHECK(store.layer == "spill");
  }
  CHECK(saw_vertices);
  CHECK(saw_count);
}

TEST_CASE("Providers with indistinguishable output products are rejected")
{
  SECTION("Explicit provider plugins with an active consumer")
  {
    auto g = phlex::detail::framework_graph::with_default_driver("test");
    for (auto const* label : {"first_reader", "second_reader"}) {
      configuration const config{{{"module_label", label}}};
      detail::providers_graph_proxy<detail::void_tag> const proxy{g.registration_bundle(config)};
      proxy.provide(give_me_vertices)
        .index_set("job")
        .output_product("vertices_maker", "happy_vertices");
    }
    g.observe("observer", [](vertex_collection const&) {}).input_family({.layer = "job"});
    CHECK_THROWS_WITH(g.execute(),
                      ContainsSubstring("indistinguishable data products") &&
                        ContainsSubstring("Provider plugin 'first_reader', source location ") &&
                        ContainsSubstring("Provider plugin 'second_reader', source location ") &&
                        ContainsSubstring("provider_test.cpp:"));
  }

  SECTION("Explicit providers without consumers")
  {
    auto g = phlex::detail::framework_graph::with_default_driver("test");
    g.provide(give_me_vertices, concurrency::unlimited)
      .index_set("job")
      .output_product("vertices_maker", "happy_vertices");
    g.provide(give_me_vertices, concurrency::unlimited)
      .index_set("job")
      .output_product("vertices_maker", "happy_vertices");

    CHECK_THROWS_WITH(g.execute(),
                      ContainsSubstring("indistinguishable") &&
                        ContainsSubstring("vertices_maker/happy_vertices"));
  }

  SECTION("Unconsumed explicit providers alongside an active consumer")
  {
    auto g = phlex::detail::framework_graph::with_default_driver("test");
    g.provide(give_me_vertices, concurrency::unlimited)
      .index_set("job")
      .output_product("vertices_maker", "happy_vertices");
    g.provide(give_me_vertices, concurrency::unlimited)
      .index_set("job")
      .output_product("vertices_maker", "happy_vertices");
    g.provide(give_me_vertices, concurrency::unlimited)
      .index_set("job")
      .output_product("other_maker", "other_vertices");
    g.observe(
       "observer", [](vertex_collection const&) {}, concurrency::unlimited)
      .input_family(
        product_selector{.creator = "other_maker", .layer = "job", .suffix = "other_vertices"});

    CHECK_THROWS_WITH(g.execute(),
                      ContainsSubstring("indistinguishable") &&
                        ContainsSubstring("vertices_maker/happy_vertices"));
  }

  SECTION("Implicit providers from different sources")
  {
    auto gen = experimental::layer_generator::make();
    gen->add_layer("spill", {.parent_layer = "job", .count = 1u});

    auto g = phlex::detail::framework_graph::without_driver("test");
    g.add_driver(std::move(gen));
    configuration const config{{{"module_label", "archive"}}};
    detail::source_graph_proxy<detail::void_tag> const proxy{g.registration_bundle(config)};
    proxy.add_source<missing_product_source>("first_source");
    g.add_source<omitted_creator_vertices_source>("second_source");

    // Both observers are required: first_source (missing_product_source) replies only when
    // selector.creator is set, while second_source (omitted_creator_vertices_source) replies only
    // when selector.creator is omitted. Registering both lets each single-input query resolve
    // uniquely to one source, producing two provider_nodes from different sources whose
    // vertices_maker/happy_vertices outputs are indistinguishable and therefore rejected by
    // check_distinguishable_providers().
    g.observe(
       "observe_with_creator", [](vertex_collection const&) {}, concurrency::unlimited)
      .input_family(product_selector{
        .creator = "vertices_maker", .layer = "spill", .suffix = "happy_vertices"});
    g.observe(
       "observe_without_creator", [](vertex_collection const&) {}, concurrency::unlimited)
      .input_family(product_selector{.layer = "spill", .suffix = "happy_vertices"});

    CHECK_THROWS_WITH(g.execute(),
                      ContainsSubstring("indistinguishable") &&
                        ContainsSubstring("vertices_maker/happy_vertices") &&
                        ContainsSubstring("Source plugin 'archive' (source 'first_source')") &&
                        ContainsSubstring("Source 'second_source', source location ") &&
                        ContainsSubstring("provider_test.cpp:"));
  }
}

TEST_CASE("Providers for same-creator products with distinct non-aggregate C++ types and empty "
          "suffixes resolve independently")
{
  REQUIRE_FALSE(experimental::make_type_id<non_aggregate_tracks>().valid());
  REQUIRE_FALSE(experimental::make_type_id<non_aggregate_clusters>().valid());

  auto gen = experimental::layer_generator::make();
  gen->add_layer("spill", {.parent_layer = "job", .count = 1u});

  auto g = phlex::detail::framework_graph::without_driver("test");
  g.add_driver(std::move(gen));

  SECTION("Explicit providers")
  {
    g.provide([](data_cell_index const& id) { return non_aggregate_tracks{id.number() + 3u}; },
              concurrency::unlimited)
      .index_set("spill")
      .output_product("vertices_maker", "", "previous_process");
    g.provide(
       [](data_cell_index const& id) {
         return non_aggregate_clusters{static_cast<double>(id.number()) + 1.5};
       },
       concurrency::unlimited)
      .index_set("spill")
      .output_product("vertices_maker", "", "previous_process");
  }

  SECTION("Implicit providers") { g.add_source<non_aggregate_products_source>("products_source"); }

  g.observe(
     "observe_tracks",
     [](non_aggregate_tracks const& tracks) { CHECK(tracks.count() == 3u); },
     concurrency::unlimited)
    .input_family(product_selector{.creator = "vertices_maker", .layer = "spill", .suffix = ""});
  g.observe(
     "observe_clusters",
     [](non_aggregate_clusters const& clusters) { CHECK(clusters.energy() == 1.5); },
     concurrency::unlimited)
    .input_family(product_selector{.creator = "vertices_maker", .layer = "spill", .suffix = ""});

  std::vector<recorded_store> stores;
  g.make<store_recorder>(stores).output(
    "record_stores", &store_recorder::record, concurrency::serial);

  g.execute();

  REQUIRE(stores.size() == 2u);
  bool saw_tracks = false;
  bool saw_clusters = false;
  for (auto const& store : stores) {
    REQUIRE(store.specs.size() == 1u);
    auto const& spec = store.specs.front();
    REQUIRE(spec.type().has_exact_type());
    saw_tracks = saw_tracks || (spec.type().exact_type() == typeid(non_aggregate_tracks));
    saw_clusters = saw_clusters || (spec.type().exact_type() == typeid(non_aggregate_clusters));
    CHECK(spec.suffix().text().empty());
    CHECK(store.creator.to_string() == "vertices_maker");
    CHECK(store.creator == spec.creator());
    CHECK(store.stage == "previous_process");
    CHECK(store.layer == "spill");
  }
  CHECK(saw_tracks);
  CHECK(saw_clusters);
}
