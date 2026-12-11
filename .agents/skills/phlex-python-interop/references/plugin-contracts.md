# Phlex Python/C++ Integration Conventions

## Read By Subtask

- **Plugin architecture and hybrid workflow overview**: use the architecture and configuration sections of [the plugin README](../../../../plugins/python/README.md). For converter lookup, use the rules below.
- **Registration wrappers, GIL guard, and owned handles**: read [wrap.hpp](../../../../plugins/python/src/wrap.hpp).
- **Callback dispatch and type converters**: read [modulewrap.cpp](../../../../plugins/python/src/modulewrap.cpp) and [the annotation normalizer](../../../../plugins/python/python/phlex/_typing.py).
- **Runtime imports**: for manual runs, put only user module directories (such as test sources and generated outputs) on `PYTHONPATH`. When Phlex initializes Python, [pymodule.cpp](../../../../plugins/python/src/pymodule.cpp) adds `CMAKE_PREFIX_PATH`-derived `site-packages`; it does not explicitly activate a virtual environment or perform this setup for an already-initialized interpreter. The [CTest environment](../../../../test/python/CMakeLists.txt) separately adds the selected interpreter's `Python_SITELIB` and `Python_SITEARCH`.
- **Virtual-environment dependencies in manual runs**: when Phlex initializes Python, add the virtual environment's root to the runtime `CMAKE_PREFIX_PATH` (for example, `export CMAKE_PREFIX_PATH="${CMAKE_PREFIX_PATH:+$CMAKE_PREFIX_PATH:}/path/to/venv"`). The plugin looks for `<prefix>/lib/pythonX.Y/site-packages`, where `X.Y` is the Python version Phlex was built against. Use a compatible environment with that layout; activation alone is not sufficient. If Python is already initialized, configure imports in that interpreter instead.
- **Dependencies reached through `.pth` files**: adding the virtual environment to `CMAKE_PREFIX_PATH` only inserts its `site-packages` directory into `sys.path`; it does not process `.pth` files. Prefer a regular, non-editable installation that puts packages directly in `site-packages`, especially for dependencies Phlex imports during initialization, such as NumPy. If an import in your own module needs a `.pth` file, call [`site.addsitedir()`](https://docs.python.org/3.12/library/site.html#site.addsitedir) with the trusted environment's `site-packages` path before that import. Only use trusted directories because `.pth` files can execute Python code.

## Hybrid Workflow Test Structure

Use [pyadd.jsonnet](../../../../test/python/pyadd.jsonnet) and [the CTest registrations](../../../../test/python/CMakeLists.txt) as a worked example:

1. **Driver and source plugins**: [`generate_layers`](../../../../plugins/generate_layers.cpp) provides the layer driver; `cppsource4py`, built from [source.cpp](../../../../test/python/source.cpp), provides input products.
2. **Jsonnet configuration** (`*.jsonnet`): wires the computation graph, module plugins, and node parameters.
3. **Python module**: implements the registered Python algorithms. Name it so it does not shadow a standard-library module.

## GIL, Reference Counting, and GC Types

The Python plugin uses the **Python C API** directly (rather than `pybind11`) for explicit control over interpreter lifetimes and parallel execution:

- **GIL acquisition**: hold the GIL across Python C API calls and reference-count updates using the `phlex::experimental::py_gilraii` RAII guard in [wrap.hpp](../../../../plugins/python/src/wrap.hpp).
- **Reference ownership**: manage owned `PyObject*` pointers with `phlex::experimental::py_owned` (`std::unique_ptr<PyObject, py_decref>`) or balanced `Py_INCREF` / `Py_DECREF` calls while holding the GIL.
- **Zero-copy NumPy views**: the framework holds the backing C++ vector through `py_lifeline` during the callback and passes the ndarray view, not its lifeline wrapper. Treat the input view as read-only and borrowed for the callback. To keep the data afterward, make a copy inside the callback; saving the view does not extend the lifetime of the backing storage.
- **GC-tracked extension types**: when defining types with `Py_TPFLAGS_HAVE_GC`, implement `tp_traverse` and `tp_clear`, and call `PyObject_GC_UnTrack` before deallocation.

## Type Converters and Error Translation

- **Converter registration**: `scalar_converters` and `vector_converters` in [modulewrap.cpp](../../../../plugins/python/src/modulewrap.cpp) dispatch via `converter_lookup::dispatch` on normalized annotation keys (such as `"bool"`, `"int32_t"`, `"float"`, `"double"`, and `"[float]"`).
  When adding support for a C++ type, register both scalar and collection converters as needed and add a round-trip test in `test/python/`.
- **Exact dtype matching**: converter lookup requires exact type correspondence. Built-in Python `float` selects C++ `float`; actual `numpy.float32` and `numpy.float64` type objects select C++ `float` and `double`, respectively. With `from __future__ import annotations`, write `value: double` without quotes for a C++ `double` scalar: Python stores the key `"double"` directly. Do not use `value: np.float64` or `value: numpy.float64` with deferred annotations; the normalizer does not receive the module globals. Without deferred annotations, `value: "double"` supplies the same key.
- **Evaluated NumPy annotations**: for callbacks using qualified types such as `npt.NDArray[np.float64]`, use the actual type object. Omit `from __future__ import annotations` in such modules and do not quote those annotations. The bridge passes only the annotation to the normalizer, so a deferred expression using a module alias cannot be resolved there.

To keep a deferred scalar annotation lint-clean, define `double` as a type alias only under `TYPE_CHECKING`. This gives static tools a type without introducing a runtime name for the plugin to resolve:

```python
"""Example callback for a C++ double product."""

from __future__ import annotations

from typing import TYPE_CHECKING

if TYPE_CHECKING:
    double = float


def consume(value: double) -> None:
    """Print the product value."""
    print(value)
```

- **Error handling**:
  - From C++ callbacks and converters invoked by the framework graph, extract active Python errors with `msg_from_py_error(...)` and throw `std::runtime_error`.
  - From C API functions returning `PyObject*`, set exceptions via `PyErr_SetString` or `PyErr_Format` and return `nullptr`.
  - Call `PyErr_Clear()` explicitly when recovering from an expected lookup miss (such as probing an optional attribute).
