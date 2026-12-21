Providers and sources
=====================

Data products that no algorithm in the job creates, such as products read
from a file or generated events, enter the graph through *providers*.
A provider is called once for each data cell of its layer and returns the
product for that data cell.
Providers run only when some algorithm needs their product.

There are two ways to supply providers.
Both kinds of plugin are configured in the top-level ``sources`` table.

Explicit providers
------------------

A plugin with a ``PHLEX_REGISTER_PROVIDERS`` entry point (from
``phlex/source.hpp``) registers one provider per product:

.. code-block:: cpp

   #include "phlex/configuration.hpp"
   #include "phlex/data_cell_index.hpp"
   #include "phlex/identifier.hpp"
   #include "phlex/source.hpp"

   #include <string>

   PHLEX_REGISTER_PROVIDERS(m, config)
   {
     auto const layer = config.get<std::string>("layer");

     m.provide([](phlex::data_cell_index const& id) -> int { return id.number(); })
       .index_set(layer)
       .output_product("input", "i");
   }

Providers have no execution name.
``index_set(layer)`` selects the data layer whose indices Phlex passes to the provider.
``output_product(creator, suffix, stage)`` declares the delivered product.
Algorithms select this example's product with ``.creator = "input"`` and ``.suffix = "i"`` in that layer.
``stage`` defaults to the job's stage.

If two providers produce indistinguishable data products, Phlex reports the product, both plugin labels when available, and the source locations of both declarations.
For explicit providers the location points to the ``output_product`` call; for implicit providers it points to the construction of the ``provider_bundle``.

An explicit provider can declare :doc:`resources` after the layer in ``index_set``.
Phlex passes them after the data-cell index in declaration order.
For example, suppose ``input_file`` is a registered serialized resource with ``token_type`` equal to ``input_file*``:

.. code-block:: cpp

   m.provide([](phlex::data_cell_index const& id, input_file* file) {
               return file->read_hits(id.number());
             }, phlex::concurrency::unlimited)
     .index_set("event", phlex::resource<input_file>{})
     .output_product("reader", "hits");

Even with ``concurrency::unlimited``, only one provider or other algorithm declaring this resource can use the file at a time.

Sources and implicit providers
------------------------------

A *source* does not supply products itself: it is a factory for providers.
At graph-construction time it decides which products its providers can
supply and creates an implicit provider for each.
It derives from ``phlex::source`` and is registered with
``PHLEX_REGISTER_SOURCE``:

.. code-block:: cpp

   #include "phlex/concurrency.hpp"
   #include "phlex/configuration.hpp"
   #include "phlex/data_cell_index.hpp"
   #include "phlex/experimental/product.hpp"
   #include "phlex/experimental/product_specification.hpp"
   #include "phlex/experimental/type_id.hpp"
   #include "phlex/identifier.hpp"
   #include "phlex/product_selector.hpp"
   #include "phlex/provider_bundle.hpp"
   #include "phlex/source.hpp"

   #include <cstddef>
   #include <string>
   #include <utility>
   #include <vector>

   class tracks_source : public phlex::source {
   public:
     tracks_source(std::string file, phlex::identifier stage) :
       file_{std::move(file)}, stage_{std::move(stage)} {}

     phlex::provider_bundles create_providers(phlex::product_selector const& selector) override
     {
       using namespace phlex::experimental;
       phlex::identifier const layer{"event"};
       product_specification spec{"reader", "tracks", make_type_id<std::vector<Track>>()};
       if (not selector.match(spec, layer, stage_)) {
         return {};
       }
       return {{.provider_function = [this](phlex::data_cell_index const& id) {
                  return product_for(read_tracks(id.number()));
                },
                .max_concurrency = phlex::concurrency::serial,
                .spec = std::move(spec),
                .layer = layer,
                .stage = stage_}};
     }

   private:
     std::vector<Track> read_tracks(std::size_t event) const;
     std::string file_;
     phlex::identifier stage_;
   };

   PHLEX_REGISTER_SOURCE(s, config)
   {
     s.add_source<tracks_source>(config.get<std::string>("module_label"),
                                 config.get<std::string>("file"),
                                 config.get<phlex::identifier>("stage"));
   }

The arguments after the name in ``add_source<T>(name, args...)`` are
passed to the source's constructor.
The name must be unique in the job (registering a second source under the
same name fails), and it is what a driver's ``uses_sources`` list refers to.
Using the entry's ``module_label``, as above, keeps it unique when the
plugin is configured more than once and makes it the same as the label in
the ``sources`` table.

How ``create_providers`` is called
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

While building the graph, Phlex collects every product selector that no
algorithm and no explicit provider satisfies.
For each such product selector, Phlex calls ``create_providers()`` on every source,
obtaining a ``provider_bundle`` for each product that the source can supply that
matches the selector.
Phlex may share providers among inputs that select the same source, creator,
suffix, layer, stage, and exact C++ type.
Repeated queries must be safe and consistent: for the same product, the
callables must behave equivalently for a given cell and use the same
concurrency limit.

- The selector's fields may be unset: depending on what the algorithm asked
  for, it may have no creator, suffix, layer or stage.
  Use ``selector.match(spec, layer, stage)`` to test a candidate product,
  instead of reading the fields directly.
  Converting an unset ``selector.layer`` to an identifier throws
  ``std::logic_error``.
- At most one bundle may match a selector across all sources; otherwise
  graph construction fails with an error. Duplicate bundles from one source,
  or bundles with indistinguishable product metadata from different sources,
  also cause graph construction to fail.
- Each bundle must satisfy the selector and advertise an exact C++ type.
  When the input's exact type is known, the bundle must agree with it.
- A source may supply multiple products with the same creator.
  Selectors must still distinguish them when otherwise ambiguous, for
  example by suffix or type.
- Phlex replaces a selector's ``"CURRENT"`` stage with the job's stage before
  querying the source. The bundle must still name the product's actual stage;
  it cannot return ``"CURRENT"``.

Each distinct selected product gets a provider node with its own
``max_concurrency``.
Providers returned by the same source can therefore run at the same time
as each other, even if each is ``concurrency::serial``.
If they share state, such as an open file, protect it inside the source.

``source::indices()`` is not called by the framework.
A driver that lists the source in its ``uses_sources`` configuration can
call it to learn which data cells the source holds.
Overriding it is optional.

Experimental provider interfaces
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

``provider_bundle`` and ``provider_bundles`` are in the ``phlex`` namespace.
The provider product-construction interfaces that use ``phlex::experimental``
types (``product_specification``, ``make_type_id``, ``product_for``,
``product_ptr`` and ``provider_function``) are experimental and may change.
Code that names ``provider_function`` directly can include ``phlex/experimental/provider_function.hpp``.
Code that names ``suffix_t`` directly can include ``phlex/experimental/product_specification.hpp``.
Code written for Phlex v0.3 that spells them with ``phlex::detail`` must be
updated.
