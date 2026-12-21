#include "phlex/experimental/product_store.hpp"
#include "phlex/identifier.hpp"
#include "phlex/node_name.hpp"

#include <gsl/pointers>

#ifndef PHLEX_TEST_MODEL_USES_GSL
#error "phlex::model did not propagate the test GSL usage marker"
#endif

int main()
{
  phlex::node_name const creator{"producer"};
  phlex::identifier const stage{"inspection"};
  auto const store = phlex::experimental::product_store::base(gsl::make_not_null(&creator),
                                                              gsl::make_not_null(&stage));

  return store && store->source() == creator && store->stage() == stage ? 0 : 1;
}
