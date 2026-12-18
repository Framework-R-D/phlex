#include "phlex/concurrency.hpp"
#include "phlex/core/product_selector.hpp"
#include "phlex/core/source.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/product_specification.hpp"
#include "phlex/model/products.hpp"
#include "phlex/model/type_id.hpp"
#include "phlex/provider_bundle.hpp"
#include "phlex/source.hpp"
#include "phlex/utilities/max_allowed_parallelism.hpp"

#include <cstddef>
#include <string>
#include <utility>

namespace {
  class max_parallelism_source : public phlex::source {
  public:
    phlex::provider_bundles create_providers(phlex::product_selector const& selector) override
    {
      using namespace phlex::experimental;
      phlex::provider_bundles bundles;
      phlex::identifier const layer{"job"};
      phlex::identifier const stage{"stage0"};
      product_specification spec{"input", "max_parallelism", make_type_id<std::size_t>()};

      using phlex::detail::max_allowed_parallelism;
      if (selector.match(spec, layer, stage)) {
        bundles.push_back(phlex::provider_bundle{.provider_function =
                                                   [](phlex::data_cell_index const&) {
                                                     return product_for(
                                                       max_allowed_parallelism::active_value());
                                                   },
                                                 .max_concurrency = phlex::concurrency::unlimited,
                                                 .spec = std::move(spec),
                                                 .layer = layer,
                                                 .stage = stage});
      }
      return bundles;
    }
  };
}

PHLEX_REGISTER_SOURCE(s, config)
{
  s.add_source<max_parallelism_source>(config.get<std::string>("module_label"));
}
