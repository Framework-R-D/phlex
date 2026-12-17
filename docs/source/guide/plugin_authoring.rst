Plugin authoring
================

Phlex loads C++ plugins at runtime.
Use the documented entry-point header and exported CMake target for the role
the plugin performs.

Supported authoring entry points
--------------------------------

.. list-table::
   :header-rows: 1

   * - Authoring task
     - Direct include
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

The role target supplies the framework's compile and link requirements.
Link the target privately to the plugin that implements that role.
If one plugin implements multiple registration roles, link the target for each role.
Code that uses ``resource<T>{}`` in a module depends on ``phlex::module`` and
does not need ``phlex::resource`` unless it also registers resources.

The documented direct includes are entry points, not a promise that every
installed header is a supported direct include.
Nested headers needed to implement these entry points are installed with Phlex,
but installation alone does not establish a direct-include contract.
Use the paths listed above rather than including headers under
``phlex/core/``, ``phlex/model/``, or ``phlex/detail/`` directly.

Experimental and optional facilities
-------------------------------------

The ``phlex::source`` target and ``phlex/source.hpp`` are the authoring entry
points for explicit and implicit providers.
Provider product-construction interfaces that use ``phlex::experimental``
types, including product specifications, erased products, and implicit-provider
callbacks, remain experimental and may change before promotion.
The ``output(...)`` algorithm callback is registered through
``phlex/module.hpp``, but its ``phlex::experimental::product_store`` interface
is experimental as well.
These classifications do not make nested implementation headers additional
supported direct includes.

FORM is an optional experimental integration, disabled by default with
``PHLEX_USE_FORM=OFF``.
When enabled, its exported target is ``phlex::form`` and its installed header paths
remain under ``include/phlex/form/``.
FORM is not required for the core plugin roles above.

Writing a plugin target
-----------------------

Create a loadable plugin with CMake's ``MODULE`` library type and link its role
target privately:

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

For example, an algorithm plugin uses ``phlex::module``:

.. code-block:: cmake

   add_library(track_finder MODULE track_finder.cpp)
   target_link_libraries(track_finder PRIVATE phlex::module)
