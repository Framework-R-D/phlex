#include "phlex/model/identifier.hpp"
#include "phlex/model/node_name.hpp"
#include "phlex/model/product_store.hpp"

#include <gsl/pointers>

#ifndef PHLEX_TEST_MODEL_USES_GSL
#error "phlex::model did not propagate the test GSL usage marker"
#endif

int main()
{
  phlex::experimental::node_name const creator{"producer"};
  phlex::experimental::identifier const stage{"inspection"};
  auto const store = phlex::experimental::product_store::base(gsl::make_not_null(&creator),
                                                              gsl::make_not_null(&stage));

  return store && store->source() == creator && store->stage() == stage ? 0 : 1;
}
