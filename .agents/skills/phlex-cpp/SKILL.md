---
name: phlex-cpp
description: Write or review Phlex C++23 sources, headers, and Catch2 tests. Use for header guards, C++ naming and ownership, clang-format, and clang-tidy; use phlex-python-interop for Python C API or converter behavior.
---

# Phlex C++

1. Read [C++ conventions](references/conventions.md) before changing or reviewing C++ code. Use the linked configuration files for the current formatting and static-analysis settings.
2. When adding, moving, or renaming a header, check its path-based guard using the documented fixer. Check ownership and namespace conventions when editing public interfaces.
3. For a change spanning the Python plugin boundary, also use [phlex-python-interop](../phlex-python-interop/SKILL.md). For build and test commands, use [phlex-verification](../phlex-verification/SKILL.md).
