// Copyright (C) 2025 ...

#ifndef FORM_CORE_PRODUCT_IDENTITY_HPP
#define FORM_CORE_PRODUCT_IDENTITY_HPP

#include <compare>
#include <string>

/* @file product_identity.hpp
 * @brief Logical identity of a written product, independent of its storage location.
 */
namespace form::detail::experimental {

  struct product_identity {
    std::string creator;
    std::string stage;
    std::string label;

    auto operator<=>(product_identity const&) const = default;
  };

  /// The two creators of a stored product. `written` is the creator in its product_identity: the
  /// node whose products are written together, one row per data cell. `declared` is the creator
  /// the product is identified by outside FORM, which several writing nodes may share.
  struct product_creators {
    std::string written;
    std::string declared;
    /// Producing job, or empty when the file does not record it.
    std::string origin{};

    auto operator<=>(product_creators const&) const = default;
  };

} // namespace form::detail::experimental

#endif // FORM_CORE_PRODUCT_IDENTITY_HPP
