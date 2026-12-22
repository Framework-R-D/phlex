Resources
=========

.. note::

   This page describes Phlex ``main``, which will be released as v0.5.
   Other versions may behave differently; see
   `the tags <https://github.com/Framework-R-D/phlex/tags>`_ for the
   corresponding code.

A *resource* is an object that the framework owns for the whole job and
hands to the algorithms that declare they use it, such as a calibration
service, a geometry, or a library that may only be used by one caller at a
time.
Resources were introduced in Phlex v0.4.0.

Kinds of resources
------------------

Unlimited resources
   Any number of calls may use the resource at the same time.
   Algorithms receive a ``T const*``.

Serialized resources
   Across *all* algorithms that declare the resource, at most one call
   holding it runs at a time.
   Algorithms receive the resource's single token, whose type is specified
   by ``T::token_type``.
   This is the framework's way to protect a non-thread-safe library that
   several algorithms share.

Pooled resources
   A fixed pool of tokens bounds simultaneous calls across *all* algorithms
   that declare the resource. Each call receives one acquired token.
   The pool is supplied by the resource's ``tokens()`` function and populated
   during registration.

Limited resources constrain simultaneous calls, not the threads they run on
or the order of calls or token acquisition.

Each resource type may be registered only once per job.

Registering resources
---------------------

Resources are registered by a plugin that uses ``PHLEX_REGISTER_RESOURCES``
from ``phlex/resource.hpp`` and links to the ``phlex::resource`` CMake
target:

.. code-block:: cpp

   #include "phlex/configuration.hpp"
   #include "phlex/resource.hpp"

   #include <utility>
   #include <vector>

   struct calibration {
     explicit calibration(int version) : version{version} {}
     int version;
   };

   struct legacy_generator {
     using token_type = legacy_generator*;
     // ... wraps a library that is not thread-safe
   };

   class worker_slots {
   public:
     explicit worker_slots(std::vector<int> ids) : ids_{std::move(ids)} {}
     std::vector<int> const& tokens() const { return ids_; }

   private:
     std::vector<int> ids_;
   };

   PHLEX_REGISTER_RESOURCES(r, config)
   {
     r.add_unlimited_resource<calibration>(config.get<int>("version"));
     r.add_serialized_resource<legacy_generator>();
     r.add_pooled_resource<worker_slots>(config.get<std::vector<int>>("slots"));
   }

Define the resource types in a header that is included both by the plugin
that registers them and by every algorithm module that uses them, as
``test/plugins/resources_for_testing.hpp`` does.
Header-only types like these need no separate shared library.

The arguments of ``add_unlimited_resource``, ``add_serialized_resource`` and
``add_pooled_resource`` are forwarded to the resource's constructor.

Resource plugins are configured in the top-level ``resources`` table and
are loaded before all other plugins.
Only C++ resource plugins are supported:

.. code-block:: jsonnet

   {
     resources: {
       services: { cpp: 'my_resources', version: 3, slots: [11, 29] },
     },
   }

Using resources
---------------

Both ``phlex/module.hpp`` and ``phlex/source.hpp`` provide ``phlex::resource<T>``.
Module algorithms pass ``resource<T>{}`` after all product selectors in ``input_family(...)`` and receive the resources after the product parameters.
Explicit providers pass ``resource<T>{}`` after the layer in ``index_set(...)`` and receive the resources after the data-cell index.
See :doc:`sources_and_providers` for a provider example.
In both cases, resource arguments follow declaration order.
Link modules against ``phlex::module`` and providers against ``phlex::source``.
Only plugins that register resources need ``phlex/resource.hpp`` and the ``phlex::resource`` target.
Each resource type may appear only once per node;
use the non-const resource type for ``T``:

.. code-block:: cpp

   #include "phlex/module.hpp"
   #include "phlex/product_selector.hpp"

   m.transform(
      "generate",
      [](int seed, calibration const* calib, legacy_generator* gen) -> double { /* ... */ },
      concurrency::unlimited)
     .input_family(product_selector{.creator = "seeds", .layer = "event"},
                   resource<calibration>{},
                   resource<legacy_generator>{});

An algorithm using ``worker_slots`` receives an integer token:

.. code-block:: cpp

   #include "phlex/module.hpp"
   #include "phlex/product_selector.hpp"

   m.observe("use_slot", [](int input, int slot) { /* ... */ }, concurrency::unlimited)
     .input_family(product_selector{.creator = "seeds", .layer = "event"},
                   resource<worker_slots>{});

Here ``slot`` is either ``11`` or ``29``. The two-token pool permits at most
two simultaneous calls across all algorithms declaring ``worker_slots``.
A node's calls are bounded by its own ``concurrency`` argument and every
limited resource it declares. A serialized resource supplies one token;
a pooled resource supplies as many tokens as its registered range contains.
These limits still apply with ``concurrency::unlimited``.
Using a resource type that no plugin registered is an error.

Resource type requirements
--------------------------

Unlimited resources
   The type must define neither a ``token_type`` member nor a callable
   no-argument ``tokens()`` member.

Serialized resources
   The type must define ``token_type`` and must not provide a callable
   no-argument ``tokens()`` member. Phlex constructs its token as:

   - a pointer to the resource, if ``T*`` converts to ``token_type``
     (for example ``using token_type = T const*;``);
   - a copy of the resource, if ``token_type`` is ``T`` itself, in which
     case ``T`` must be copy-constructible;
   - otherwise, the result of ``T::token()``, which must return something
     convertible to ``token_type`` and be either a ``static`` member
     function or a ``const``-qualified member function.
     A ``token()`` that is neither is rejected by ``add_serialized_resource``.
     This restriction applies only when Phlex calls ``token()``. When ``T*``
     converts to ``token_type``, registration uses the resource address and
     ignores ``token()``, so a non-const ``token()`` is accepted.

Pooled resources
   The type supplies an input range through a ``static`` or
   ``const``-qualified ``tokens()`` function; no ``token_type`` alias is required.
   The token type is the range's value type. Tokens must be copy-constructible,
   move-assignable, and constructible from the range's references.

   Phlex calls ``tokens()`` once during registration and constructs each pool
   token from the range's reference type, forwarding it unchanged.
   Which constructor runs depends on the token type and that reference type.
   Typically, a non-const rvalue reference selects the move constructor, while
   an lvalue reference or a ``const`` rvalue reference selects the copy
   constructor. A move iterator can therefore move from the elements it
   references, including resource-owned elements (for example, those of a
   ``mutable`` member), but a move iterator over ``const`` elements typically copies them.
   The limiter owns the constructed tokens.
   Temporary ranges and views are supported.
   Return explicit pointer values when tokens must refer to resource-owned
   objects: a token constructed from an object reference holds a new object,
   not a reference to the original.
   An empty pool throws ``std::runtime_error`` during registration.

Limitations
-----------

- Implicit providers returned by a source cannot declare resources.
- Output modules registered with ``output(...)`` cannot use resources,
  because they have no ``input_family(...)``.
- Algorithms written in Python cannot use resources.
- For an unfold, the resource parameters go to the unfold function, not to
  the unfolder's constructor
  (`issue #946 <https://github.com/Framework-R-D/phlex/issues/946>`_).
- Phlex v0.5 (``main``) needs `oneTBB 2023.2.0 or later
  <https://github.com/uxlfoundation/oneTBB/releases/tag/v2023.2.0>`_
  for the preview ``flow::resource_limiter`` API, including its range-based
  constructor. CMake configuration requires this version or later.
  The ``phlex::core`` target defines ``TBB_PREVIEW_FLOW_GRAPH_RESOURCE_LIMITING``
  for its users.
