#include "phlex/core/index_router.hpp"
#include "phlex/core/message.hpp"
#include "phlex/model/data_cell_counts.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/flush_messages.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/layer_path.hpp"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <oneapi/tbb/flow_graph.h>

#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

using namespace phlex;

TEST_CASE("Unresolved provider layers do not receive concrete indices", "[graph]")
{
  tbb::flow::graph graph;
  tbb::flow::queue_node<detail::index_message> first_unresolved{graph};
  tbb::flow::queue_node<detail::index_message> second_unresolved{graph};
  tbb::flow::queue_node<detail::index_message> resolved{graph};
  detail::index_router router{graph};
  router.finalize(graph,
                  {experimental::layer_path{"/job/run"}},
                  {},
                  {{"first_unresolved", {.input_product = {}, .port = &first_unresolved}},
                   {"second_unresolved", {.input_product = {}, .port = &second_unresolved}},
                   {"resolved", {.input_product = {.layer = "run"}, .port = &resolved}}},
                  {},
                  {});

  auto const job = data_cell_index::job();
  auto const run = job->make_child("run", 0);
  router.route(job, {});
  router.route(run, {});
  graph.wait_for_all();

  detail::index_message message;
  REQUIRE(resolved.try_get(message));
  CHECK(message.index == run);
  CHECK_FALSE(resolved.try_get(message));
  CHECK_FALSE(first_unresolved.try_get(message));
  CHECK_FALSE(second_unresolved.try_get(message));
}

TEST_CASE("Index routing requires an explicit driver hierarchy", "[graph]")
{
  tbb::flow::graph graph;
  detail::index_router router{graph};
  CHECK_THROWS_WITH(router.finalize(graph, {}, {}, {}, {}, {}),
                    "Cannot finalize index_router with an empty driver hierarchy.");
  CHECK_NOTHROW(router.finalize(graph, {experimental::layer_path{"/job"}}, {}, {}, {}, {}));
  CHECK_NOTHROW(router.route(data_cell_index::job(), {}));
  CHECK_THROWS_WITH(router.route(data_cell_index::job()->make_child("run", 0), {}),
                    "Index layer path '/job/run' is not in the established layer hierarchy.");
  graph.wait_for_all();
}

TEST_CASE("Index routing rejects undeclared layer paths", "[graph]")
{
  tbb::flow::graph graph;
  tbb::flow::queue_node<detail::index_message> indices{graph};
  detail::index_router router{graph};
  router.finalize(
    graph,
    {experimental::layer_path{"/job/run/event"}, experimental::layer_path{"/job/spill"}},
    {},
    {{"dummy", {.input_product = {.layer = "event"}, .port = &indices}}},
    {},
    {});

  auto job = data_cell_index::job();
  auto run = job->make_child("run", 0);
  CHECK_NOTHROW(router.route(run->make_child("event", 0), {}));
  auto unknown = job->make_child("spill", 0)->make_child("event", 0);
  CHECK_THROWS_WITH(
    router.route(unknown, {}),
    "Index layer path '/job/spill/event' is not in the established layer hierarchy.");
  graph.wait_for_all();
}

TEST_CASE("Index routing roots relative driver paths at the job layer", "[graph]")
{
  tbb::flow::graph graph;
  detail::index_router router{graph};
  router.finalize(graph, {experimental::layer_path{"run/event"}}, {}, {}, {}, {});

  auto const job = data_cell_index::job();
  auto const run = job->make_child("run", 0);
  auto const event = run->make_child("event", 0);
  CHECK_NOTHROW(router.route(job, {}));
  CHECK_NOTHROW(router.route(run, {}));
  CHECK_NOTHROW(router.route(event, {}));
  CHECK_THROWS_WITH(router.route(job->make_child("event", 0), {}),
                    "Index layer path '/job/event' is not in the established layer hierarchy.");
  graph.wait_for_all();
}

TEST_CASE("Index routing accepts data cells from chained unfolds", "[graph][unfold]")
{
  using namespace phlex::experimental::literals;
  tbb::flow::graph graph;
  tbb::flow::queue_node<detail::index_message> indices{graph};
  detail::index_router router{graph};
  router.finalize(
    graph,
    {experimental::layer_path{"/job/spill"}},
    {{.name = "a_split_b",
      .input_layers = {experimental::layer_path{"a"}, experimental::layer_path{"spill"}},
      .output_layer = "b"_id},
     {.name = "z_split_a",
      .input_layers = {experimental::layer_path{"spill"}},
      .output_layer = "a"_id}},
    {{"dummy", {.input_product = {.layer = "spill"}, .port = &indices}}},
    {},
    {});

  auto spill = data_cell_index::job()->make_child("spill", 0);
  auto a = spill->make_child("a", 0);
  auto b = a->make_child("b", 0);
  CHECK_NOTHROW(router.route(spill, {}));
  CHECK_NOTHROW(router.route(a, {}));
  CHECK_NOTHROW(router.route(b, {}));
  graph.wait_for_all();
}

TEST_CASE("Unfold hierarchy rejects cyclic layer production", "[graph][unfold]")
{
  using namespace phlex::experimental::literals;
  tbb::flow::graph graph;
  tbb::flow::queue_node<detail::index_message> indices{graph};
  detail::index_router router{graph};
  detail::index_router::unfold_data unfolds;
  std::string expected_error;

  SECTION("Self-cycle")
  {
    unfolds = {{.name = "split_run",
                .input_layers = {experimental::layer_path{"run"}},
                .output_layer = "run"_id}};
    expected_error =
      "Unfold layer hierarchy expansion exceeded max depth 3 (initial deepest 2 + 1 unfold "
      "node(s)). Offending unfold: split_run";
  }

  SECTION("Two-unfold cycle")
  {
    unfolds = {{.name = "split_spill",
                .input_layers = {experimental::layer_path{"run"}},
                .output_layer = "spill"_id},
               {.name = "split_run",
                .input_layers = {experimental::layer_path{"spill"}},
                .output_layer = "run"_id}};
    expected_error =
      "Unfold layer hierarchy expansion exceeded max depth 4 (initial deepest 2 + 2 unfold "
      "node(s)). Offending unfold: split_spill";
  }

  CHECK_THROWS_WITH(
    router.finalize(graph,
                    {experimental::layer_path{"/job/run"}},
                    unfolds,
                    {{"dummy", {.input_product = {.layer = "run"}, .port = &indices}}},
                    {},
                    {}),
    expected_error);
}

TEST_CASE("Unfold hierarchy rejects driver output layer collisions", "[graph][unfold]")
{
  using namespace phlex::experimental::literals;
  using experimental::layer_path;
  tbb::flow::graph graph;
  tbb::flow::queue_node<detail::index_message> indices{graph};
  detail::index_router router{graph};
  auto const driver_path = GENERATE(experimental::layer_path{"/job/run/spill"},
                                    experimental::layer_path{"/job/run/spill/event"});
  CAPTURE(driver_path);

  CHECK_THROWS_WITH(
    router.finalize(graph,
                    {driver_path},
                    {{.name = "split",
                      .input_layers = {experimental::layer_path{"run"}},
                      .output_layer = "spill"_id}},
                    {{"dummy", {.input_product = {.layer = "run"}, .port = &indices}}},
                    {},
                    {}),
    "Unfold 'split' specifies output layer '/job/run/spill' already declared by the driver.");
}

TEST_CASE("Unfold hierarchy rejects duplicate output layers", "[graph][unfold]")
{
  using namespace phlex::experimental::literals;
  using experimental::layer_path;
  tbb::flow::graph graph;
  tbb::flow::queue_node<detail::index_message> indices{graph};
  detail::index_router router{graph};

  auto const driver_path =
    GENERATE(experimental::layer_path{"/job/run"}, experimental::layer_path{"/job"});
  CAPTURE(driver_path);
  detail::index_router::unfold_data unfolds{{.name = "split_a",
                                             .input_layers = {experimental::layer_path{"run"}},
                                             .output_layer = "spill"_id},
                                            {.name = "split_b",
                                             .input_layers = {experimental::layer_path{"run"}},
                                             .output_layer = "spill"_id}};
  if (driver_path == experimental::layer_path{"/job"}) {
    unfolds.push_back({.name = "split_run",
                       .input_layers = {experimental::layer_path{"job"}},
                       .output_layer = "run"_id});
  }

  CHECK_THROWS_WITH(
    router.finalize(graph,
                    {driver_path},
                    unfolds,
                    {{"dummy", {.input_product = {.layer = "run"}, .port = &indices}}},
                    {},
                    {}),
    "Unfolds 'split_a' and 'split_b' specify the same output layer '/job/run/spill'.");
}

TEST_CASE("Counting layers on other branches do not produce end tokens", "[graph]")
{
  tbb::flow::graph graph;
  tbb::flow::queue_node<detail::index_message> indices{graph};
  tbb::flow::queue_node<detail::indexed_end_token> tokens{graph};
  detail::index_router router{graph};
  router.finalize(
    graph,
    {experimental::layer_path{"/job/run/calib"}, experimental::layer_path{"/job/spill/event"}},
    {},
    {},
    {},
    {{"fold",
      {{.layer = experimental::layer_path{"run"},
        .counting_layer = experimental::layer_path{"event"},
        .token_port = &tokens,
        .index_port = &indices}}}});

  auto const job = data_cell_index::job();
  auto const run = job->make_child("run", 0);
  router.route(job, {});
  router.route(run, {});
  graph.wait_for_all();
  detail::index_message message;
  REQUIRE(indices.try_get(message));
  CHECK(message.index == run);
  CHECK_FALSE(indices.try_get(message));
  detail::indexed_end_token token;
  CHECK_FALSE(tokens.try_get(token));

  auto run_counts = std::make_shared<detail::data_cell_counts>();
  run_counts->emplace(run->make_child("calib", 0)->layer_hash(), 0);
  auto job_counts = std::make_shared<detail::data_cell_counts>();
  job_counts->emplace(run->layer_hash(), 1);
  job_counts->emplace(job->make_child("spill", 0)->layer_hash(), 0);
  router.drain({{.index = run, .counts = run_counts}, {.index = job, .counts = job_counts}});
  graph.wait_for_all();
  CHECK_FALSE(tokens.try_get(token));
}

TEST_CASE("Duplicate counting paths deliver one combined end token", "[graph][issue955]")
{
  auto const [description, top_count, nested_count] =
    GENERATE(Catch::Generators::table<char const*, unsigned int, unsigned int>(
      {{"Both event paths populated", 2u, 3u},
       {"Top-level event path empty", 0u, 3u},
       {"Nested event path empty", 2u, 0u},
       {"Both event paths empty", 0u, 0u}}));
  CAPTURE(description, top_count, nested_count);

  tbb::flow::graph graph;
  tbb::flow::queue_node<detail::index_message> indices{graph};
  tbb::flow::queue_node<detail::indexed_end_token> tokens{graph};
  detail::index_router router{graph};
  router.finalize(
    graph,
    {experimental::layer_path{"/job/event"}, experimental::layer_path{"/job/run/event"}},
    {},
    {{"dummy", {.input_product = {.layer = "job"}, .port = &indices}}},
    {},
    {{"fold",
      {{.layer = experimental::layer_path{"job"},
        .counting_layer = experimental::layer_path{"event"},
        .token_port = &tokens,
        .index_port = &indices}}}});

  auto job = data_cell_index::job();
  auto run = job->make_child("run", 0);
  router.route(job, {});
  router.route(run, {});
  auto job_counts = std::make_shared<detail::data_cell_counts>();
  job_counts->emplace(job->make_child("event", 0)->layer_hash(), top_count);
  job_counts->emplace(run->layer_hash(), 1);
  router.drain({{.index = job, .counts = job_counts}});
  graph.wait_for_all();
  detail::indexed_end_token token;
  CHECK_FALSE(tokens.try_get(token));

  auto run_counts = std::make_shared<detail::data_cell_counts>();
  run_counts->emplace(run->make_child("event", 0)->layer_hash(), nested_count);
  router.drain({{.index = run, .counts = run_counts}});
  graph.wait_for_all();
  REQUIRE(tokens.try_get(token));
  CHECK(token.index == job);
  CHECK(std::cmp_equal(token.count, top_count + nested_count));
  CHECK_FALSE(tokens.try_get(token));
}

TEST_CASE("Counting layers outside the join's input chain are not counted", "[graph]")
{
  tbb::flow::graph graph;
  tbb::flow::queue_node<detail::index_message> job_indices{graph};
  tbb::flow::queue_node<detail::index_message> run_indices{graph};
  tbb::flow::queue_node<detail::index_message> event_indices{graph};
  tbb::flow::queue_node<detail::indexed_end_token> job_tokens{graph};
  tbb::flow::queue_node<detail::indexed_end_token> run_tokens{graph};
  tbb::flow::queue_node<detail::indexed_end_token> event_tokens{graph};
  detail::index_router router{graph};
  // The join takes job, run and event, so only /job/run/event lies on its input chain.
  router.finalize(
    graph,
    {experimental::layer_path{"/job/run/event"}, experimental::layer_path{"/job/mc/event"}},
    {},
    {},
    {},
    {{"join",
      {{.layer = experimental::layer_path{"job"},
        .token_port = &job_tokens,
        .index_port = &job_indices},
       {.layer = experimental::layer_path{"run"},
        .token_port = &run_tokens,
        .index_port = &run_indices},
       {.layer = experimental::layer_path{"event"},
        .token_port = &event_tokens,
        .index_port = &event_indices}}}});

  auto const job = data_cell_index::job();
  auto const run = job->make_child("run", 0);
  auto const mc = job->make_child("mc", 0);
  router.route(job, {});
  router.route(run, {});
  router.route(mc, {});

  auto job_counts = std::make_shared<detail::data_cell_counts>();
  job_counts->emplace(run->layer_hash(), 1);
  job_counts->emplace(mc->layer_hash(), 1);
  auto run_counts = std::make_shared<detail::data_cell_counts>();
  run_counts->emplace(run->make_child("event", 0)->layer_hash(), 2);
  auto mc_counts = std::make_shared<detail::data_cell_counts>();
  mc_counts->emplace(mc->make_child("event", 0)->layer_hash(), 5);
  router.drain({{.index = run, .counts = run_counts},
                {.index = mc, .counts = mc_counts},
                {.index = job, .counts = job_counts}});
  graph.wait_for_all();

  detail::indexed_end_token token;
  REQUIRE(job_tokens.try_get(token));
  CHECK(token.index == job);
  CHECK(token.count == 2);
}

TEST_CASE("The deepest layer is compared only along branches containing every layer", "[graph]")
{
  // /job/run/subrun/calib is deeper than /job/calib/step, but only the latter contains both
  // "calib" and "calib/step". The "calib" slot must therefore count "calib/step" cells.
  tbb::flow::graph graph;
  tbb::flow::queue_node<detail::index_message> calib_indices{graph};
  tbb::flow::queue_node<detail::index_message> step_indices{graph};
  tbb::flow::queue_node<detail::indexed_end_token> calib_tokens{graph};
  tbb::flow::queue_node<detail::indexed_end_token> step_tokens{graph};
  detail::index_router router{graph};
  router.finalize(graph,
                  {experimental::layer_path{"/job/calib/step"},
                   experimental::layer_path{"/job/run/subrun/calib"}},
                  {},
                  {},
                  {},
                  {{"join",
                    {{.layer = experimental::layer_path{"calib"},
                      .counting_layer = std::nullopt,
                      .token_port = &calib_tokens,
                      .index_port = &calib_indices},
                     {.layer = experimental::layer_path{"calib/step"},
                      .counting_layer = std::nullopt,
                      .token_port = &step_tokens,
                      .index_port = &step_indices}}}});

  auto const job = data_cell_index::job();
  auto const calib = job->make_child("calib", 0);
  router.route(job, {});
  router.route(calib, {});

  auto calib_counts = std::make_shared<detail::data_cell_counts>();
  calib_counts->emplace(calib->make_child("step", 0)->layer_hash(), 2);
  auto job_counts = std::make_shared<detail::data_cell_counts>();
  job_counts->emplace(calib->layer_hash(), 1);
  router.drain({{.index = calib, .counts = calib_counts}, {.index = job, .counts = job_counts}});
  graph.wait_for_all();

  detail::indexed_end_token token;
  REQUIRE(calib_tokens.try_get(token));
  CHECK(token.index == calib);
  CHECK(std::cmp_equal(token.count, 2));
}

TEST_CASE("Joining layers on sibling branches is rejected when finalizing", "[graph]")
{
  tbb::flow::graph graph;
  tbb::flow::queue_node<detail::index_message> spill_indices{graph};
  tbb::flow::queue_node<detail::index_message> run_indices{graph};
  tbb::flow::queue_node<detail::indexed_end_token> spill_tokens{graph};
  tbb::flow::queue_node<detail::indexed_end_token> run_tokens{graph};
  detail::index_router router{graph};
  CHECK_THROWS_AS(router.finalize(graph,
                                  {experimental::layer_path{"/job/spill/event"},
                                   experimental::layer_path{"/job/run/event"}},
                                  {},
                                  {},
                                  {},
                                  {{"join",
                                    {{.layer = experimental::layer_path{"spill/event"},
                                      .counting_layer = std::nullopt,
                                      .token_port = &spill_tokens,
                                      .index_port = &spill_indices},
                                     {.layer = experimental::layer_path{"run/event"},
                                      .counting_layer = std::nullopt,
                                      .token_port = &run_tokens,
                                      .index_port = &run_indices}}}}),
                  std::runtime_error);
}
