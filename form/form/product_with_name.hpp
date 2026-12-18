#ifndef FORM_FORM_PRODUCT_WITH_NAME_HPP
#define FORM_FORM_PRODUCT_WITH_NAME_HPP

#include <string>
#include <typeinfo>

namespace form::experimental {
  struct product_with_name {
    std::string label;
    void const* data;
    std::type_info const* type;
    // The configured product whose destinations this container uses, when it is one of
    // several containers written for that product.  Empty means 'label'.
    std::string configured_as{};
    // The creator the product is identified by in Phlex, when that is not the creator it is
    // written under. Empty means it is the same.
    std::string declared_creator{};
  };
}

#endif // FORM_FORM_PRODUCT_WITH_NAME_HPP
