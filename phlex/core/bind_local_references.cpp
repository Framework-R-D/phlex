#include "phlex/core/bind_local_references.hpp"

#include <boost/core/demangle.hpp>
#include <fmt/format.h>

#include <cstddef>
#include <stdexcept>
#include <typeinfo>

namespace phlex::detail::internal {
  void check_local_target(phlex::experimental::local_reference const& local,
                          target_kind kind,
                          std::size_t size,
                          std::size_t slot,
                          std::type_info const& referenced)
  {
    if (local.element) {
      if (kind != target_kind::element_collection) {
        throw std::runtime_error(
          fmt::format("Cannot bind local element reference: output product {} is not a "
                      "std::vector<{}>.",
                      slot,
                      boost::core::demangle(referenced.name())));
      }
      if (*local.element >= size) {
        throw std::runtime_error(fmt::format(
          "Cannot bind local reference: element {} is out of range for output product {} "
          "(size {}).",
          *local.element,
          slot,
          size));
      }
      return;
    }
    if (kind != target_kind::whole_product) {
      throw std::runtime_error(
        fmt::format("Cannot bind local whole-product reference: output product {} is not of "
                    "type {}.",
                    slot,
                    boost::core::demangle(referenced.name())));
    }
  }
}
