// Copyright (C) 2025 ...

#ifndef FORM_PERSISTENCE_IPERSISTENCE_WRITER_HPP
#define FORM_PERSISTENCE_IPERSISTENCE_WRITER_HPP

#include "core/cell_index.hpp"
#include "core/placement.hpp"
#include "core/product_identity.hpp"
#include "core/token.hpp"

#include <memory>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

namespace form::experimental::config {
  struct tech_setting_config;
}

namespace form::detail::experimental {

  // Persistence is an executor: FORM owns the product configuration and hands persistence
  // fully-resolved placements. Persistence turns those into storage-layer calls and enforces the
  // token invariant; it holds no product config of its own.
  class i_persistence_writer {
  public:
    i_persistence_writer() = default;
    virtual ~i_persistence_writer() = default;

    virtual void configure_tech_settings(
      form::experimental::config::tech_setting_config const& tech_config_settings) = 0;

    // Create the given product containers. FORM resolves each (creator, stage, label) to a placement
    // and calls this only with containers it has not created before. Persistence adds the matching
    // "index" container to each product's row space itself, so FORM stays opaque to it.
    virtual void create_containers(
      std::vector<std::pair<placement, std::type_info const*>> const& containers) = 0;

    // Write one product and return a token locating it: placement plus 0-based row (entry) number
    // Throws if backend isn't row-addressed, causing token read lookup to fail.
    virtual token register_write(product_identity const& product,
                                 placement const& plcmnt,
                                 void const* data,
                                 std::type_info const& type) = 0;

    // Record the creator a product is identified by outside FORM, when it is not the creator the
    // product is written under. It goes into the product dictionary, so it may be recorded at any
    // time before finalize(). The default ignores it, which suits writers with no dictionary.
    virtual void record_declared_creator(product_identity const& /*product*/,
                                         std::string const& /*declared_creator*/)
    {
    }
    // Record the origin of a product, if it was imported. Empty string means imported with
    // unknown origin. Not recorded for locally produced products. The default ignores it.
    virtual void record_product_origin(product_identity const& /*product*/,
                                       std::string const& /*origin*/)
    {
    }
    // Commit product destination's current row and record the cell in its navigation container.
    // Persistence owns the navigation container.
    virtual void commit_place(placement const& plcmnt, cell_index const& cell) = 0;

    // Finish the output by writing the accumulated navigation tables and product dictionary.
    // May throw on finalization errors. The destructor calls finalize() as a safety net and
    // suppresses exceptions. Idempotent; a failed call is not retried by the destructor.
    virtual void finalize() = 0;
  };

  std::unique_ptr<i_persistence_writer> create_persistence_writer();

} // namespace form::detail::experimental

#endif // FORM_PERSISTENCE_IPERSISTENCE_WRITER_HPP
