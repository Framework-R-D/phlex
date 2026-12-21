#include "phlex/source.hpp"

#include "phlex/data_cell_index.hpp"
#include "phlex/experimental/product.hpp"
#include "phlex/experimental/product_specification.hpp"
#include "phlex/experimental/type_id.hpp"
#include "phlex/provider_bundle.hpp"
#include "require_cxx23.hpp"

#include <string>
#include <utility>

namespace {
  class implicit_source final : public phlex::source {
  public:
    phlex::provider_bundles create_providers(phlex::product_selector const& selector) override
    {
      using namespace phlex::experimental;
      product_specification spec{"input", "value", make_type_id<int>()};
      if (!selector.match(spec, "event", "input_stage")) {
        return {};
      }
      return {{.provider_function =
                 [](phlex::data_cell_index const& index) {
                   return product_for(static_cast<int>(index.number()));
                 },
               .max_concurrency = phlex::concurrency::unlimited,
               .spec = std::move(spec),
               .layer = "event",
               .stage = "input_stage"}};
    }
  };
}

PHLEX_REGISTER_SOURCE(s, config)
{
  s.add_source<implicit_source>(config.get<std::string>("module_label"));
}
