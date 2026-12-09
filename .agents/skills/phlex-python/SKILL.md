---
name: phlex-python
description: Write or review Phlex Python scripts and unit tests, or change Ruff, mypy, Pyright, or pytest configuration. Use phlex-python-interop when the task involves embedded Python, converters, or hybrid workflows.
---

# Phlex Python Tooling

1. Read [Python tooling and test registration](references/tooling.md) for conventions and canonical settings.
2. For a new script-test module, register it in CMake and check that the selected CTest lists it. A passing pytest run alone does not establish CTest registration.
3. For a behavior change crossing the embedded plugin boundary, use [phlex-python-interop](../phlex-python-interop/SKILL.md) for runtime contracts.
