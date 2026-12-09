# Phlex Python Conventions

## Read By Subtask

- **Formatter, linter, and type-checker settings**: consult [pyproject.toml](../../../../pyproject.toml) (`ruff`, `mypy`, `pytest-cov`, and Pyright/Pylance `extraPaths`).
- **Embedded Python C API plugin and hybrid workflows**: use [phlex-python-interop](../../phlex-python-interop/SKILL.md) when the task crosses the plugin boundary.

## Style, Typing, and Docstrings

- **Target version and annotations**: target Python 3.12+, begin modules with `from __future__ import annotations` for deferred annotation evaluation, and annotate signatures for `mypy`. For annotations consumed by the embedded plugin, follow the [converter rules](../../phlex-python-interop/references/plugin-contracts.md#type-converters-and-error-translation), which distinguish deferred names from actual type objects.
- **Formatting and linting**: use the Ruff settings in [pyproject.toml](../../../../pyproject.toml). `known-first-party` explicitly lists module names; add a new script module there if it needs first-party import sorting.

## Naming and Test Discovery

- **Identifiers**: follow PEP 8 (`CapWords` for classes, `snake_case` for functions, methods, variables, and module names).
- **Test module filenames**: name pytest files `test_*.py` and avoid names that shadow Python standard-library modules (such as `types.py`, `code.py`, or `test.py`), which break imports inside NumPy and embedded interpreters.
- **CTest registration**: add each new `scripts/test/test_<module>.py` module to `scripts_test_modules` in [scripts/test/CMakeLists.txt](../../../../scripts/test/CMakeLists.txt). Only listed modules can appear as `scripts:<module>` CTests (for example, `scripts:devcontainer_host`). If a listed test is missing, check that `BUILD_TESTING` is on and the CMake-selected Python can import pytest.

## Pyright Paths

- **Pyright `extraPaths` precedence**: `[tool.pyright]` in [pyproject.toml](../../../../pyproject.toml) overrides `python.analysis.extraPaths` in VS Code `settings.json` and `.code-workspace` files.
  Add import search paths directly in `pyproject.toml` using repo-relative or literal container paths (VS Code variables such as `${workspaceFolder}` are not expanded there).
