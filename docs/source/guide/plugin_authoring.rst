Plugin authoring
================

Phlex loads C++ plugins at runtime.
Phlex has four plugin roles:

* Algorithms are registered in plugins through the module role
* Explicit providers and implicit sources use the source role
* Resource plugins register job resources
* Drivers supply data-cell indices

Plugins may implement more than one role.

Headers to include
------------------

.. list-table::
   :header-rows: 1

   * - Authoring task
     - Header
     - Exported target
   * - Register algorithms, including transforms, folds, unfolds, observers, predicates, and output callbacks
     - ``#include <phlex/module.hpp>``
     - ``phlex::module``
   * - Register explicit providers with ``PHLEX_REGISTER_PROVIDERS``
     - ``#include <phlex/source.hpp>``
     - ``phlex::source``
   * - Define and register an implicit source with ``PHLEX_REGISTER_SOURCE``
     - ``#include <phlex/source.hpp>`` and ``#include <phlex/provider_bundle.hpp>``
     - ``phlex::source``
   * - Register job resources with ``PHLEX_REGISTER_RESOURCES``
     - ``#include <phlex/resource.hpp>``
     - ``phlex::resource``
   * - Declare ``resource<T>{}`` inputs in an algorithm
     - ``#include <phlex/module.hpp>``
     - ``phlex::module``
   * - Register a driver with ``PHLEX_REGISTER_DRIVER``
     - ``#include <phlex/driver.hpp>``
     - ``phlex::driver``
   * - Read plugin configuration with ``phlex::configuration``
     - ``#include <phlex/configuration.hpp>``
     - Use the target for the plugin role.
   * - Name a ``phlex::product_selector`` directly
     - ``#include <phlex/product_selector.hpp>``
     - Use the target for the plugin role; there is no selector-only target.
   * - Use a data-cell index in a provider or driver callback
     - ``#include <phlex/data_cell_index.hpp>``
     - Use ``phlex::source`` or ``phlex::driver`` for the plugin role.

Each role target supplies the framework's compile and link requirements.
Link each role target privately to the plugin that implements that role.
Code that uses ``resource<T>{}`` in a module depends on ``phlex::module`` and
does not need ``phlex::resource`` unless it also registers resources.

The headers listed above are intended for explicit inclusion.
Some supporting implementation headers are installed with Phlex, but their
installation is not a support contract for including them directly.
Use documented entry points rather than headers under ``phlex/core/``,
``phlex/model/``, or ``phlex/detail/``.

Experimental and optional facilities
-------------------------------------

The ``phlex::source`` target and ``phlex/source.hpp`` are the authoring entry
points for explicit and implicit providers.
Provider product-construction interfaces that use ``phlex::experimental``
types, including product specifications, erased products, and implicit-provider
callbacks, are experimental and may change.
The ``output(...)`` algorithm callback is registered through
``phlex/module.hpp``, but its ``phlex::experimental::product_store`` interface
is experimental as well.

FORM is an optional experimental integration, disabled by default with
``PHLEX_USE_FORM=OFF``.
Jobs with FORM enabled configure the built-in ``form_source`` and
``form_module`` plugins for input and output; this built-in path does not
require linking an additional plugin against ``phlex::form``.

Writing a plugin target
-----------------------

Use CMake's ``MODULE`` library type for each runtime-loadable plugin.
This CMake library type is distinct from Phlex's module registration role and
the ``phlex::module`` target.
Link each plugin privately to the Phlex target for its registration role:

.. code-block:: cmake

   find_package(phlex CONFIG REQUIRED)

   add_library(read_hits MODULE read_hits.cpp)
   target_link_libraries(read_hits PRIVATE phlex::source)

Phlex loads the resulting plugin at runtime through the configured plugin
mechanism; configuration selects it with the corresponding ``cpp`` entry.
Do not link another target to a plugin library.
If multiple plugins or programs need the same implementation, put that code in
a separate ``SHARED`` or ``STATIC`` helper library and link the plugin targets
to the helper instead.
A static helper linked into a plugin may need ``POSITION_INDEPENDENT_CODE``.
Phlex exports role targets, not a public CMake function for creating plugins.
