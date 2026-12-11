---
name: phlex-python-interop
description: Work on Phlex's embedded Python C API plugin or hybrid Python, C++, and Jsonnet workflows. Use for GIL and reference ownership, NumPy array lifetimes, product annotations and converters, runtime imports, and tests under test/python.
---

# Phlex Python Interoperability

1. Read [plugin contracts and hybrid tests](references/plugin-contracts.md) before touching the C API, a converter, or a hybrid workflow.
2. Trace annotations through normalization and converter lookup; verify actual dtype, ownership, and lifetime on both sides of the call. Do not assume Python built-in types match C++ product types by width.
3. Use the linked CTest registrations and existing hybrid workflow to select or extend a representative integration case. Use [phlex-verification](../phlex-verification/SKILL.md) to verify the build and selected tests.
