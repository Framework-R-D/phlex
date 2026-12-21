# Phlex C++ Conventions

## Read By Subtask

- **Formatting rules**: use the checked-in [.clang-format](../../../../.clang-format) as the source of truth.
- **Static analysis and workflows**: read [the clang-tidy guide](../../../../CLANG_TIDY_CONFIGURATION.md) and [.clang-tidy](../../../../.clang-tidy) when running `run-clang-tidy`, configuring the preset, or adjusting check options.
- **Header guards**: when adding, moving, or renaming headers, run `python3 scripts/fix_header_guards.py --root . phlex/module.hpp` from the repository root, substituting the existing `.h` or `.hpp` path. A nonexistent path can produce a successful no-op. Use `--check` for read-only inspection. The `fix-header-guards` hook in [the pre-commit config](../../../../.pre-commit-config.yaml) runs the fixer on changed headers.

## Static Analysis Posture

Consult [.clang-tidy](../../../../.clang-tidy) for current check and enforcement settings and [test/.clang-tidy](../../../../test/.clang-tidy) for inherited settings and overrides under `test/`; do not introduce new diagnostics.

In test code that can run on a framework worker thread, use non-fatal `CHECK`-family assertions and follow the other restrictions in [Catch2 Assertions in Framework Tests](../../../../DEVELOPING.md#catch2-assertions-in-framework-tests).

## Files and Namespaces

- **Extensions**: `.hpp` for headers, `.cpp` for implementation files, and `*_test.cpp` for Catch2 unit tests.
- **Namespaces**: `phlex::` for core interfaces and `phlex::experimental::` for experimental facilities.

## Identifier Naming

Follow `readability-identifier-naming` in [.clang-tidy](../../../../.clang-tidy) when adding or renaming declarations:

- **Default case**: use `lower_case` for namespaces, classes, structs, enums, enum enumerators, type aliases, functions, variables, parameters, and constants (follow `lower_case` on all new types even where older code still uses `PascalCase`).
- **Member suffixes**: append a trailing `_` to private, protected, and constant data members; omit trailing underscores on public non-const members, locals, parameters, and functions.
- **Exceptions**: use `CamelCase` for template parameters, `UPPER_CASE` for preprocessor macros, and hyphenated lowercase names for executables (e.g., `phlex-program`).
- **Functors**: pair agent-noun functor types with verb callables (e.g., `model_evaluator evaluate_model(...)`).

## Types, Qualifiers, and Ownership

- **Qualifiers and declarators**: use east-const (`int const x`, `T const&`) and left-aligned pointers/references (`T* p`, `T const& r`).
- **Enumerations**: use `enum class` rather than unscoped `enum`, and define dedicated `enum class` types instead of boolean parameters in function interfaces.
- **Ownership**: use `std::unique_ptr` for exclusive ownership, `std::shared_ptr` for shared ownership, and raw pointers or references strictly for non-owning access.
- **Portability**: favor standard C++23 and POSIX interfaces; isolate unavoidable platform differences (such as Linux vs. macOS/AppleClang) behind minimal `#if __linux__` / `#else` blocks with a comment stating why they differ.
