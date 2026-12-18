#ifndef TEST_PRODUCTS_FOR_OUTPUT_HPP
#define TEST_PRODUCTS_FOR_OUTPUT_HPP

#include "phlex/experimental/product_store.hpp"

#include <fmt/std.h>
#include <spdlog/spdlog.h>

#include <sstream>

namespace phlex::experimental::test {
  struct products_for_output {
    static void save(product_store const& store)
    {
      std::ostringstream oss;
      oss << "Saving data for store id: " << store.index()
          << " from source: " << store.source().to_string();
      for (auto const& [spec, _] : store) {
        oss << "\n -> Product spec: " << spec.to_string();
      }
      spdlog::debug(oss.str());
    }
  };

}

#endif // TEST_PRODUCTS_FOR_OUTPUT_HPP
