#include "phlex/driver.hpp"

#include "phlex/data_cell_index.hpp"
#include "require_cxx23.hpp"

PHLEX_REGISTER_DRIVER(d, config)
{
  if (config.get<bool>("use_cursor", true)) {
    return d.driver(phlex::fixed_hierarchy{{"job", "event"}},
                    [](phlex::data_cell_cursor const job) { job.yield_child("event", 0); });
  }
  return d.driver(phlex::fixed_hierarchy{{"job", "event"}},
                  [](phlex::data_cell_yielder const yield) {
                    auto const job = phlex::data_cell_index::job();
                    yield(job);
                    yield(job->make_child("event", 0));
                  });
}
