Folds
=====

A *fold* combines input products from multiple data cells into a result.
For example, it can sum values from all events in a run and publish the
sum as a data product for that run's data cell. Unlike an :doc:`unfold <unfolds>`,
a fold does not create child data cells.

Registering a fold
------------------

This example assumes an upstream provider or algorithm publishes an
``unsigned int`` product with creator ``input`` and suffix ``number`` on
each ``event`` data cell of a ``job/run/event`` layer path.
Both folds use the same inputs, but they publish results at different layers:

.. code-block:: cpp

   #include "phlex/module.hpp"
   #include "phlex/product_selector.hpp"

   PHLEX_REGISTER_ALGORITHMS(m)
   {
     using namespace phlex;

     auto add = [](unsigned int& sum, unsigned int number) { sum += number; };
     auto const number = product_selector{.creator = "input", .layer = "event", .suffix = "number"};

     m.fold("run_add", add, concurrency::serial, "run")
       .input_family(number)
       .output_product_suffixes("run_sum");

     m.fold("job_add", add)
       .input_family(number)
       .output_product_suffixes("job_sum");
   }

The fold function returns ``void`` and takes its accumulator as a non-const
lvalue reference before the input products. The product parameters match the
selectors in ``input_family(...)`` in order. Every input
:doc:`selector <product_selectors>` must name a layer, even for a fold
with only one input.

Partitioning and results
------------------------

The fourth argument to ``fold(...)`` is the *partition layer*. Phlex
creates a separate accumulator for each data cell in that layer and
publishes the result there after processing that partition. In the example,
``run_add`` uses only events descending from the current run. ``job_add``
omits the partition argument, so it defaults to ``job`` and combines events
across all runs.

Phlex value-initializes the accumulator if no initializer arguments are
given, so the sums in this example start at zero. To start each run's sum at 10 instead,
pass the initial value after the partition layer:
``m.fold("run_add", add, concurrency::serial, "run", 10u)``.

Downstream algorithms select the result using the fold's name as the
creator, the partition layer, and the output suffix. For example, select
the per-run result with:

.. code-block:: cpp

   #include "phlex/product_selector.hpp"

   product_selector{.creator = "<plugin label>:run_add", .layer = "run", .suffix = "run_sum"}

A result can also be the input to another fold, such as a job-level fold
that sums the run-level results.

Concurrency
-----------

The default is ``concurrency::serial``, so the example can safely update an
ordinary integer. With a concurrency limit greater than one, several calls
can update the *same* accumulator at once. Use an accumulator that supports
concurrent updates, such as ``std::atomic<unsigned int>`` for this sum.
Phlex publishes the value of that atomic as an ``unsigned int``, not as
an atomic object. See :doc:`concurrency` for details.

Alternatively, keep the ``unsigned int`` accumulator and use
``std::atomic_ref`` if the accumulator meets its alignment requirement.
Use ``std::atomic_ref`` for all accesses during concurrent updates:

.. code-block:: cpp

   #include <atomic>

   auto add = [](unsigned int& sum, unsigned int number) {
     std::atomic_ref(sum) += number;  // Update sum atomically.
   };
