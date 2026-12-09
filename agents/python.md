# Phlex Python Conventions

## Read By Subtask

- **Formatter, linter, and type-checker settings**: consult [../pyproject.toml](../pyproject.toml) (`ruff`, `mypy`, `pytest-cov`, and Pyright/Pylance `extraPaths`).
- **Embedded Python C API plugin and hybrid workflows**: read [python-cpp.md](python-cpp.md) when touching `plugins/python/` or `test/python/`.

## Style, Typing, and Docstrings

- **Target version and annotations**: target Python 3.12+, begin modules with `from __future__ import annotations` for deferred annotation evaluation, and annotate signatures for `mypy`.
- **Formatting and linting**: use the Ruff settings in [../pyproject.toml](../pyproject.toml). `known-first-party` explicitly lists module names; add a new script module there if it needs first-party import sorting.

## Naming and Test Discovery

- **Identifiers**: follow PEP 8 (`CapWords` for classes, `snake_case` for functions, methods, variables, and module names).
- **Test module filenames**: name pytest files `test_*.py` and avoid names that shadow Python standard-library modules (such as `types.py`, `code.py`, or `test.py`), which break imports inside NumPy and embedded interpreters.
- **CTest registration**: add each new `scripts/test/test_<module>.py` module to `scripts_test_modules` in [../scripts/test/CMakeLists.txt](../scripts/test/CMakeLists.txt). Only listed modules are registered as individual CTests named `scripts:<module>` (for example, `scripts:devcontainer_host`).

## Pyright and Runtime Paths

- **Pyright `extraPaths` precedence**: `[tool.pyright]` in [../pyproject.toml](../pyproject.toml) overrides `python.analysis.extraPaths` in VS Code `settings.json` and `.code-workspace` files.
  Add import search paths directly in `pyproject.toml` using repo-relative or literal container paths (VS Code variables such as `${workspaceFolder}` are not expanded there).
- **Runtime `PYTHONPATH`**: include only directories containing user Python modules loaded by Phlex (such as test source directories or generated build directories); `pymodule.cpp` configures prefix and virtual-environment `site-packages`.
