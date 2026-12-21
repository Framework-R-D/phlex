Unfolds
=======

.. note::

   This page describes Phlex ``main``, which will be released as v0.5.
   Other versions may behave differently; see
   `the tags <https://github.com/Framework-R-D/phlex/tags>`_ for the
   corresponding code.

An *unfold* generates a family of child data cells for a parent data cell,
in a new, lower data layer, and populates each child with data products
created from the parent's input products: for example, the events contained
in a spill, or the track seeds found in an event.
The parent data cell is not modified.
Downstream algorithms select the children's products in the child layer.

Registering an unfold
---------------------

An unfold is described by a class (the *unfolder*) and two operators: a
*predicate*, which says whether to create another child, and a *generator*,
which creates it:

.. code-block:: cpp

   #include "phlex/module.hpp"
   #include "phlex/product_selector.hpp"

   #include <cstddef>
   #include <tuple>
   #include <utility>
   #include <vector>

   class VectorSplitter {
   public:
     explicit VectorSplitter(std::vector<int> const& values) : values_{values} {}

     std::size_t initial_value() const { return 0; }
     bool predicate(std::size_t i) const { return i < values_.size(); }
     std::pair<std::size_t, int> generate(std::size_t i) const { return {i + 1, values_[i]}; }

   private:
     std::vector<int> const& values_;
   };

   PHLEX_REGISTER_ALGORITHMS(m)
   {
     using namespace phlex;

     m.unfold<VectorSplitter>("split",
                              &VectorSplitter::predicate,
                              &VectorSplitter::generate,
                              "number",                 // child layer
                              concurrency::unlimited)
       .input_family(product_selector{.creator = "input", .layer = "spill", .suffix = "numbers"})
       .output_product_suffixes("number");

     m.transform("square", [](int n) { return n * n; }, concurrency::unlimited)
       .input_family(product_selector{.creator = "splitter:split", .layer = "number", .suffix = "number"})
       .output_product_suffixes("squared");
   }

Here the plugin that registers ``split`` is configured with the label
``splitter``.

For each parent data cell, Phlex:

#. constructs a ``VectorSplitter`` from the products selected by
   ``input_family(...)``, passed to the constructor in order;
#. sets a running value to ``initial_value()``;
#. while the predicate returns ``true`` for the running value, calls the
   generator, ``generate(value)``, which returns the next running value and
   the products for a new child data cell.

Phlex deduces the unfolder's inputs from its constructor parameters, one
per selector.
Give the unfolder exactly one constructor: if it also has a default or a
shorter constructor, Phlex picks that one, and registration fails to
compile.

The predicate and the generator may be member-function pointers of the
unfolder, or callables that take the unfolder as their first argument, or
callables that take only the running value.
The generator may also take the new child's ``data_cell_index`` after the
running value.

The child layer does not need to be declared in the driver configuration;
it is created by the unfold.
Its products have the unfold's name as creator and the corresponding suffix
given to ``output_product_suffixes(...)``.

Generator return types
----------------------

The generator returns a ``std::pair`` or ``std::tuple`` whose first slot is
the next running value (the iterator or cursor). Phlex passes that value to
the predicate before creating the next child; it is not a data product.
Every subsequent slot becomes one independently selectable product in the
new child:

* ``std::pair<Cursor, U>`` creates one product of type ``U``.
* ``std::tuple<Cursor, U>`` creates one product of type ``U``.
* ``std::tuple<Cursor, U, V, W>`` creates three products, of types ``U``,
  ``V``, and ``W``.

Supply one suffix per product, in return-slot order, excluding the cursor.
For example, a generator returning a number and its square can use:

.. code-block:: cpp

   std::tuple<std::size_t, int, int> generate(std::size_t i) const
   {
     auto const n = values_[i];
     return {i + 1, n, n * n};
   }

Register its outputs with ``output_product_suffixes("number", "squared")``.
Downstream algorithms can select either product by its suffix in the child
layer.

Nested tuples are not flattened: both
``std::pair<Cursor, std::tuple<U, V>>`` and
``std::tuple<Cursor, std::tuple<U, V>>`` create one tuple-valued product,
not two separate products. That product requires one suffix and is consumed
as a ``std::tuple<U, V>``.

Behaviour to be aware of
------------------------

One call per parent
   The whole loop for one parent runs inside a single call of the node, and
   the ``concurrency`` argument limits how many parents are unfolded at the
   same time.
   Children are passed downstream as they are created, so downstream
   algorithms can start before the loop finishes.

Children are numbered from 0
   Child data cells are numbered 0, 1, 2, ... separately for each parent.

No children is allowed
   If the predicate returns ``false`` for the initial value, the parent has
   no children, and child-layer algorithms are not called for it.

No skipping
   Every successful predicate call creates a child.
   To leave out candidates, have the generator advance the running value past
   them (for example, store "index of the next accepted candidate" as the
   running value), rather than creating a child and discarding it later.

Products may refer to the inputs
   The unfolder is constructed and used within one call, while its input
   products are alive, so it may keep references to them, as above.
   The child products themselves must not refer to the unfolder.

Input layers
------------

Versions of Phlex before v0.5 reject an unfold whose input selectors name
different layers, throwing ``std::invalid_argument`` with the message
``Unfolds cannot yet accept multi-layer inputs``.
Phlex v0.5 (``main``) accepts such unfolds, as described below.

The parent of the generated children is the data cell in the deepest selected
input layer. The unfolder's constructor receives that cell's selected products
and any selected products from its nearest matching ancestors, in selector
order. Every input selector must name a data layer.

For example, this unfolder receives spill-level hits followed by job-level
geometry and generates seeds beneath each eligible spill:

.. code-block:: cpp

   #include "phlex/module.hpp"
   #include "phlex/product_selector.hpp"

   m.unfold<SeedFinder>("seeds", &SeedFinder::more, &SeedFinder::next, "seed")
     .input_family(product_selector{.creator = "hits", .layer = "spill"},
                   product_selector{.creator = "geometry", .layer = "job"});

Inputs from sibling branches are not combined; see
:doc:`product_selectors` for the ancestry rules. As for other multi-input
algorithms, selecting layers that occur in opposite orders on different
hierarchy paths, such as ``spill`` and ``run`` on both ``/job/spill/run`` and
``/job/run/spill``, fails graph construction with an ambiguous-configuration
error.

Algorithms downstream of an unfold may combine child-layer products with
products from the parent or higher layers.

Hierarchy construction
----------------------

An unfold may consume products from another unfold, forming successive child
layers. Registration order is independent of these dependencies.
Graph construction rejects cyclic layer production and output paths already
supplied by the driver or another unfold. These checks concern complete
hierarchy paths, not just layer names.

Resources
---------

``resource<T>{}`` arguments given after the selectors in
``input_family(...)`` are passed to the generator after its other
arguments, not to the unfolder's constructor
(`issue #946 <https://github.com/Framework-R-D/phlex/issues/946>`_).
