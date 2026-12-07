# Phlex Python Conventions

## Read By Subtask

- **Formatter, linter, and type-checker settings**: consult [../pyproject.toml](../pyproject.toml) (`ruff`, `mypy`, `pytest-cov`, and Pyright/Pylance `extraPaths`).
- **Embedded Python C API plugin and hybrid workflows**: read [python-cpp.md](python-cpp.md) when touching `plugins/python/` or `test/python/`.

## Style, Typing, and Docstrings

- **Target version and annotations**: target Python 3.12+, begin modules with `from __future__ import annotations` for deferred annotation evaluation, and annotate signatures for `mypy`.
- **Formatting and linting**: `ruff` ([../pyproject.toml](../pyproject.toml)) enforces a 99-character line limit, double-quoted strings, Google-style docstrings, and import sorting (modules in `scripts/` are listed under `known-first-party` so `scripts/test/` imports sort cleanly).

## Naming and Test Discovery

- **Identifiers**: follow PEP 8 (`CapWords` for classes, `snake_case` for functions, methods, variables, and module names).
- **Test module filenames**: name pytest files `test_*.py` and avoid names that shadow Python standard-library modules (such as `types.py`, `code.py`, or `test.py`), which break imports inside NumPy and embedded interpreters.
- **CTest registration**: each `scripts/test/test_<module>.py` file is registered as an individual CTest named `scripts:<module>` (for example, `scripts:devcontainer_host`).

## Pyright and Runtime Paths

- **Pyright `extraPaths` precedence**: `[tool.pyright]` in [../pyproject.toml](../pyproject.toml) overrides `python.analysis.extraPaths` in VS Code `settings.json` and `.code-workspace` files.
  Add import search paths directly in `pyproject.toml` using repo-relative or literal container paths (VS Code variables such as `${workspaceFolder}` are not expanded there).
- **Runtime `PYTHONPATH`**: include only directories containing user Python modules loaded by Phlex (such as test source directories or generated build directories); `pymodule.cpp` configures prefix and virtual-environment `site-packages`.
