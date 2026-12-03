#ifndef PLUGINS_PYTHON_SRC_WRAP_HPP
#define PLUGINS_PYTHON_SRC_WRAP_HPP

// =======================================================================================
//
// Registration type wrappers.
//
// Design rationale
// ================
//
// The C++ and Python registration mechanisms are tailored to each language (e.g. the
// discovery of algorithm signatures is rather different). Furthermore, the Python side
// has its own registration pythonized module. Thus, it is not necessary to expose the
// full C++ registration types on the Python side and for the sake of efficiency, these
// wrappers provide a minimalistic interface.
//
// =======================================================================================

#include "phlex/configuration.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/module.hpp"
#include "phlex/source.hpp"

#include <Python.h>

#include <memory>
#include <string>

namespace phlex::experimental {

  // Create dict-like access to the configuration from Python.
  PyObject* wrap_configuration(configuration const& config); // returns new reference
  // PyType_Ready() modifies PyTypeObject in-place; the Python C API requires non-const.
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
  extern PyTypeObject phlex_config_type;
  struct py_config_map;

  // Phlex' module wrapper to register algorithms
  using phlex_module_t = phlex::detail::module_graph_proxy<phlex::detail::void_tag>;
  // The wrapper borrows the proxy only until invalidation after registration.
  PyObject* wrap_module(phlex_module_t const& mod); // returns new reference
  void invalidate_module(PyObject* module);
  // PyType_Ready() modifies PyTypeObject in-place; the Python C API requires non-const.
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
  extern PyTypeObject phlex_module_type;
  struct py_phlex_module;

  // Phlex' source wrapper to register providers
  using phlex_source_t = phlex::detail::providers_graph_proxy<phlex::detail::void_tag>;
  // The wrapper borrows the proxy only until invalidation after registration.
  PyObject* wrap_source(phlex_source_t const& source); // returns new reference
  void invalidate_source(PyObject* source);
  // PyType_Ready() modifies PyTypeObject in-place; the Python C API requires non-const.
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
  extern PyTypeObject phlex_source_type;
  struct py_phlex_source;

  // Python wrapper for data cell indices (returns a new reference)
  PyObject* wrap_dci(data_cell_index const& dci);
  // PyType_Ready() modifies PyTypeObject in-place; the Python C API requires non-const.
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
  extern PyTypeObject phlex_data_cell_index_type;

  // Python wrapper for Phlex handles
  // PyType_Ready() modifies PyTypeObject in-place; the Python C API requires non-const.
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
  extern PyTypeObject phlex_lifeline_type;
  // clang-format off
  struct py_lifeline {
    PyObject_HEAD
    PyObject* view;
    std::shared_ptr<void> source;
  };
  using py_lifeline_t = py_lifeline;
  // clang-format on

  // Error reporting helper.
  bool msg_from_py_error(std::string& msg, bool check_error = false);

  // RAII helper for GIL handling
  class py_gilraii {
    PyGILState_STATE gil_state_;

  public:
    py_gilraii();
    ~py_gilraii();
    py_gilraii(py_gilraii const&) = delete;
    py_gilraii& operator=(py_gilraii const&) = delete;
    py_gilraii(py_gilraii&&) = delete;
    py_gilraii& operator=(py_gilraii&&) = delete;
  };

  // GIL RAII cleanup; to be called post graph execution, but prior to Py_Finalize;
  // commented out since there's currently no cleanup procedure
  // void release_py_tstates();

  // RAII helper for Python owned returns
  struct py_decref {
    void operator()(PyObject* o) const noexcept { Py_DECREF(o); }
  };
  using py_owned = std::unique_ptr<PyObject, py_decref>;

} // namespace phlex::experimental

#endif // PLUGINS_PYTHON_SRC_WRAP_HPP
