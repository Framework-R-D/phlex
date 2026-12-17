#include "phlex/configuration.hpp"
#include "phlex/identifier.hpp"
#include "phlex/node_name.hpp"
#include "phlex/product_selector.hpp"

#include <boost/json/object.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>
#include <utility>
#include <vector>

using namespace phlex;
using namespace Catch::Matchers;

TEST_CASE("Check parameter-retrieval errors", "[config]")
{
  boost::json::object underlying_config;
  underlying_config["b"] = 2.5;
  configuration const config{underlying_config};

  CHECK(config.keys() == std::vector<std::string>{"b"});

  CHECK_THROWS_WITH(config.get<int>("a"), ContainsSubstring("Error retrieving parameter 'a'"));
  CHECK_THROWS_WITH(config.get<std::string>("b"),
                    ContainsSubstring("Error retrieving parameter 'b'"));
}

TEST_CASE("Retrieve value that is a configuration object", "[config]")
{
  boost::json::object underlying_config;
  underlying_config["nested_table"] = boost::json::object{};
  configuration const config{underlying_config};
  auto nested_table = config.get<configuration>("nested_table");
  CHECK(nested_table.keys().empty());
}

TEST_CASE("Retrieve product_selector", "[config]")
{
  boost::json::object input;
  input["creator"] = "tracks_alg";
  input["suffix"] = "tracks";
  input["layer"] = "job";

  boost::json::object unconstrained_input;
  boost::json::object qualified_input;
  qualified_input["creator"] = "reco:find_hits";

  boost::json::object malformed_input1;
  malformed_input1["creator"] = "test_alg";
  malformed_input1["suffix"] = 16.; // Should be string
  malformed_input1["layer"] = "job";

  boost::json::object malformed_input2;
  malformed_input2["creator"] = "hits";
  malformed_input2["layer"] = "";

  boost::json::object malformed_input3;
  malformed_input3["creator"] = "";
  malformed_input3["layer"] = "job";

  boost::json::object malformed_input4 = input;
  malformed_input4["stag"] = "simulation";

  boost::json::object malformed_input5;
  malformed_input5["creator"] = "hits";
  malformed_input5["suffix"] = "bad suffix";

  boost::json::object underlying_config;
  underlying_config["input"] = std::move(input);
  underlying_config["unconstrained"] = std::move(unconstrained_input);
  underlying_config["empty_suffix"] = boost::json::object{{"suffix", ""}};
  underlying_config["qualified"] = std::move(qualified_input);
  underlying_config["malformed1"] = std::move(malformed_input1);
  underlying_config["malformed2"] = std::move(malformed_input2);
  underlying_config["malformed3"] = std::move(malformed_input3);
  underlying_config["malformed4"] = std::move(malformed_input4);
  underlying_config["malformed5"] = std::move(malformed_input5);
  configuration const config{underlying_config};

  auto input_query = config.get<product_selector>("input");
  CHECK(input_query ==
        product_selector{.creator = "tracks_alg", .layer = "job", .suffix = "tracks"});
  auto unconstrained_query = config.get<product_selector>("unconstrained");
  CHECK_FALSE(unconstrained_query.creator);
  CHECK_FALSE(unconstrained_query.layer);
  CHECK_FALSE(unconstrained_query.suffix.has_value());
  auto const empty_suffix_query = config.get<product_selector>("empty_suffix");
  REQUIRE(empty_suffix_query.suffix.has_value());
  CHECK(empty_suffix_query.suffix->empty()); // NOLINT(bugprone-unchecked-optional-access)
  auto qualified_query = config.get<product_selector>("qualified");
  CHECK(qualified_query.creator == node_name{"reco:find_hits"});
  CHECK_THROWS_WITH(config.get<product_selector>("malformed1"),
                    ContainsSubstring("Error retrieving parameter 'malformed1'") &&
                      ContainsSubstring("not a string"));
  CHECK_THROWS_WITH(config.get<product_selector>("malformed2"),
                    ContainsSubstring("Error retrieving parameter 'malformed2'") &&
                      ContainsSubstring("Invalid product selector field \"layer\": "
                                        "Invalid identifier \"\": an identifier " +
                                        std::string{phlex::detail::identifier_rule}));
  CHECK_THROWS_WITH(config.get<product_selector>("malformed3"),
                    ContainsSubstring("Error retrieving parameter 'malformed3'") &&
                      ContainsSubstring("Invalid product selector field \"creator\": "
                                        "Invalid node name \"\": it is empty"));
  CHECK_THROWS_WITH(config.get<product_selector>("malformed4"),
                    ContainsSubstring("Error retrieving parameter 'malformed4'") &&
                      ContainsSubstring("Product selector contains unrecognized keys"));
  CHECK_THROWS_WITH(config.get<product_selector>("malformed5"),
                    ContainsSubstring("Error retrieving parameter 'malformed5'") &&
                      ContainsSubstring("Invalid product selector field \"suffix\": "
                                        "Invalid identifier \"bad suffix\": an identifier " +
                                        std::string{phlex::detail::identifier_rule}));
}
