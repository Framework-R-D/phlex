concurrency
============

.. note::

   This page describes Phlex ``main``, which will be released as v0.5.
   Phlex v0.4.3 may behave differently; see the ``v0.4.3`` tag for its code.

This value sets a per-node limit. Declared serialized and pooled resources
can impose additional limits shared across nodes, even with
``concurrency::unlimited``.
See :doc:`../guide/concurrency` and :doc:`../guide/resources`.

.. doxygenstruct:: phlex::concurrency
   :members:
   :undoc-members:
