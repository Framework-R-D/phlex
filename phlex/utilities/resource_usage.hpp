#ifndef PHLEX_UTILITIES_RESOURCE_USAGE_HPP
#define PHLEX_UTILITIES_RESOURCE_USAGE_HPP

// =======================================================================================
// The resource_usage class tracks the CPU time and real time during the lifetime of a
// resource_usage object.  The destructor will also report the maximum RSS of the process.
// =======================================================================================

#include "phlex/export/utilities.hpp"

#include <chrono>

namespace phlex::detail {
  class PHLEX_EXPORT_UTILITIES resource_usage {
  public:
    resource_usage() noexcept;
    ~resource_usage();
    resource_usage(resource_usage const&) = delete;
    resource_usage& operator=(resource_usage const&) = delete;
    resource_usage(resource_usage&&) = delete;
    resource_usage& operator=(resource_usage&&) = delete;

  private:
    std::chrono::time_point<std::chrono::steady_clock> begin_wall_;
    double begin_cpu_;
  };
}

#endif // PHLEX_UTILITIES_RESOURCE_USAGE_HPP
