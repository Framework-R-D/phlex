Product selectors
=================

An algorithm states which data products it receives with one
``phlex::product_selector`` per input, passed to ``input_family(...)``:

.. code-block:: cpp

   m.transform("fit", fit, concurrency::unlimited)
     .input_family(product_selector{.creator = "finder", .layer = "event", .suffix = "seeds"},
                   product_selector{.creator = "geometry", .layer = "job"});

Every field is optional, and an unset field matches any value.
The product type is not written in the selector: Phlex takes it from the
type of the corresponding algorithm parameter.
Types are compared by their structure rather than by name, so two distinct
C++ types can match a selector.
Use additional fields if this causes an ambiguity.

Fields
------

``creator``
   Matches either the *label* of the plugin that created the product (its
   key in the ``modules`` table) or the name of the algorithm that created
   it.
   For products of explicit providers and sources, it matches the creator
   name the provider declared.

``layer``
   The data layer of the product, as a layer path.
   A complete path such as ``/job/run/event`` selects that layer only.
   A partial path such as ``run/event`` or ``event`` selects every layer whose
   path ends with it, which matters when distinct layers share a name, such as
   ``/job/mc_sample/event`` and ``/job/run/event``.
   See `When the layer is required`_ below.

``suffix``
   The suffix given to ``output_product_suffixes(...)`` by the creating
   algorithm.
   An algorithm that does not call ``output_product_suffixes(...)`` creates
   its products with the empty suffix.
   Use ``suffix`` to disambiguate products that could not otherwise be
   disambiguated with other fields, for example when a ``transform``
   creates two products of the same type (or compatible types).

``stage``
   The stage that created the product; ``"CURRENT"`` means the job's own
   stage.
   Products from earlier stages can only come from providers.

An empty string is not accepted for ``creator`` or ``layer``.

When the layer is required
--------------------------

The layer may be omitted only for a single-input transform, observer or
predicate.
The selector then matches the product in whichever layer it is created;
for a product supplied by a provider, the provider's layer is used.
For transforms, outputs are dynamically placed into the same layer as the
input product (i.e. the output layer may change from iteration to
iteration).
For algorithms with more than one input, and for every fold and unfold,
each selector must name a layer; otherwise registration fails with
``Must specify layers in the product selectors for node ...``.

Products are delivered only from the layer the selector names.
For products created by algorithms in the job, the layer is checked as
products arrive, not when the graph is built.
A selector that names the wrong layer therefore does not cause an error;
the algorithm is simply never called.
(If no algorithm or provider can create a selected product at all, the job
fails with ``No provider found for the following required products``.)
If an algorithm unexpectedly does not run, check its layers, and run with
``SPDLOG_LEVEL=debug`` to see how its inputs were connected.

Ambiguous selectors
-------------------

If a selector matches products created by algorithms in the job, and specifying a
suffix, creator or type would narrow the matches, the selector is ambiguous.
Graph construction then fails with ``Ambiguous product selector -- see errors``.
The preceding log messages list the candidates and name the field to add.
Matching products that differ only in their layer are allowed.
The algorithm then runs for every data cell that holds a matching product:
only cells of the selector's layer if it names one, otherwise cells of any
of those layers.

Providers are stricter.
If a selector matches more than one explicit provider, graph construction
fails with ``Multiple explicit providers found``, even when the providers
differ only in their layer; set ``layer`` (or another field) to pick one.
Likewise, at most one implicit provider supplied by a source may match.

Selectors in configuration files
--------------------------------

A selector can be read directly from a plugin's configuration, where it is
an object with any of the keys ``creator``, ``layer``, ``suffix`` and
``stage``:

.. code-block:: jsonnet

   {
     modules: {
       fit: {
         cpp: 'track_fit',
         seeds: { creator: 'finder', layer: 'event', suffix: 'seeds' },
         geometry: { creator: 'geometry', layer: 'job' },
       },
     },
   }

.. code-block:: cpp

   PHLEX_REGISTER_ALGORITHMS(m, config)
   {
     m.transform("fit", fit, phlex::concurrency::unlimited)
       .input_family(config.get<phlex::product_selector>("seeds"),
                     config.get<phlex::product_selector>("geometry"));
   }

A JSON array of selector objects can be read as
``std::array<phlex::product_selector, N>``.
Only the first ``N`` elements are read: extra elements are ignored without
an error, and an array with fewer than ``N`` elements makes ``get`` throw.
Missing keys leave the corresponding fields unset.
Other keys are currently ignored without an error, so a misspelled key
(``suffx``) silently widens the selector
(`issue #1035 <https://github.com/Framework-R-D/phlex/issues/1035>`_).

Designated initializers
-----------------------

``product_selector`` is meant to be initialized with a subset of its fields.
With ``-Wextra``, GCC and Clang warn about the omitted fields
(``-Wmissing-field-initializers``).
The warning is expected; projects that build with ``-Werror`` may want
``-Wno-missing-field-initializers``.
