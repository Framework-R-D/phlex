# Phlex Python/C++ Integration Conventions

## Read By Subtask

- **Plugin architecture and hybrid workflow overview**: read [../plugins/python/README.md](../plugins/python/README.md).
- **Registration wrappers, GIL guard, and owned handles**: read [../plugins/python/src/wrap.hpp](../plugins/python/src/wrap.hpp).
- **Callback dispatch and type converters**: read [../plugins/python/src/modulewrap.cpp](../plugins/python/src/modulewrap.cpp).
- **Language-specific style rules**: read [cpp.md](cpp.md) for C++ code and [python.md](python.md) for Python code.

## Hybrid Workflow Test Structure

Use [pyadd.jsonnet](../test/python/pyadd.jsonnet) and [the CTest registrations](../test/python/CMakeLists.txt) as a worked example:

1. **Driver and source plugins**: [`generate_layers`](../plugins/generate_layers.cpp) provides the layer driver; `cppsource4py`, built from [source.cpp](../test/python/source.cpp), provides input products.
2. **Jsonnet configuration** (`*.jsonnet`): wires the computation graph, module plugins, and node parameters.
3. **Python module**: implements the registered Python algorithms. Name it so it does not shadow a standard-library module.

## GIL, Reference Counting, and GC Types

The Python plugin uses the **Python C API** directly (rather than `pybind11`) for explicit control over interpreter lifetimes and parallel execution:

- **GIL acquisition**: hold the GIL across all Python C API calls and reference-count updates using the `phlex::experimental::py_gilraii` RAII guard ([../plugins/python/src/wrap.hpp](../plugins/python/src/wrap.hpp)).
- **Reference ownership**: manage owned `PyObject*` pointers with `phlex::experimental::py_owned` (`std::unique_ptr<PyObject, py_decref>`) or balanced `Py_INCREF` / `Py_DECREF` calls while holding the GIL.
- **Zero-copy NumPy views**: the framework holds the backing C++ vector through `py_lifeline` during the callback and passes the ndarray view, not its lifeline wrapper. Treat the input view as read-only and borrowed for the callback. To keep the data afterward, make a copy inside the callback; saving the view does not extend the lifetime of the backing storage.
- **GC-tracked extension types**: when defining types with `Py_TPFLAGS_HAVE_GC`, implement `tp_traverse` and `tp_clear`, and call `PyObject_GC_UnTrack` before deallocation.

## Type Converters and Error Translation

- **Converter registration**: `scalar_converters` and `vector_converters` in [../plugins/python/src/modulewrap.cpp](../plugins/python/src/modulewrap.cpp) dispatch via `converter_lookup::dispatch` on normalized annotation keys (such as `"bool"`, `"int32_t"`, `"float"`, `"double"`, and `"[float]"`).
  When adding support for a C++ type, register both scalar and collection converters as needed and add a round-trip test in `test/python/`.
- **Exact dtype matching**: converter lookup requires exact type correspondence. Built-in Python `float` and `numpy.float32` select C++ `float`; annotate C++ `double` products with `numpy.float64` or `"double"`.
- **Error handling**:
  - From C++ callbacks and converters invoked by the framework graph, extract active Python errors with `msg_from_py_error(...)` and throw `std::runtime_error`.
  - From C API functions returning `PyObject*`, set exceptions via `PyErr_SetString` or `PyErr_Format` and return `nullptr`.
  - Call `PyErr_Clear()` explicitly when recovering from an expected lookup miss (such as probing an optional attribute).
