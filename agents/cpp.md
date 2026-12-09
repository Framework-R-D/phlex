# Phlex C++ Conventions

## Read By Subtask

- **Formatting rules**: consult [../.clang-format](../.clang-format) (100-column limit, 2-space indent, `IncludeBlocks: Regroup`).
- **Static analysis and workflows**: read [../CLANG_TIDY_CONFIGURATION.md](../CLANG_TIDY_CONFIGURATION.md) and [../.clang-tidy](../.clang-tidy) when running `run-clang-tidy`, configuring the `clang-tidy` CMake preset, or adjusting check options.
- **Header guards**: when adding, moving, or renaming `.hpp` files, run `python3 scripts/fix_header_guards.py --root . phlex/module.hpp` from the repository root, substituting the changed header path. Use `--check` for a read-only check. The `fix-header-guards` hook in [../.pre-commit-config.yaml](../.pre-commit-config.yaml) runs the fixer on changed headers.

## Static Analysis Posture

`WarningsAsErrors` in [../.clang-tidy](../.clang-tidy) is currently empty while legacy findings are remediated.
Write all new and modified C++23 code to pass `.clang-tidy` cleanly without introducing new diagnostics.

## Files and Namespaces

- **Extensions**: `.hpp` for headers, `.cpp` for implementation files, and `*_test.cpp` for Catch2 unit tests.
- **Namespaces**: `phlex::` for core interfaces and `phlex::experimental::` for experimental facilities.

## Identifier Naming

Enforced by `readability-identifier-naming` in [../.clang-tidy](../.clang-tidy):

- **Default case**: use `lower_case` for namespaces, classes, structs, enums, enum enumerators, type aliases, functions, variables, parameters, and constants (follow `lower_case` on all new types even where older code still uses `PascalCase`).
- **Member suffixes**: append a trailing `_` to private, protected, and constant data members; omit trailing underscores on public non-const members, locals, parameters, and functions.
- **Exceptions**: use `CamelCase` for template parameters, `UPPER_CASE` for preprocessor macros, and hyphenated lowercase names for executables (e.g., `phlex-program`).
- **Functors**: pair agent-noun functor types with verb callables (e.g., `model_evaluator evaluate_model(...)`).

## Types, Qualifiers, and Ownership

- **Qualifiers and declarators**: use east-const (`int const x`, `T const&`) and left-aligned pointers/references (`T* p`, `T const& r`).
- **Enumerations**: use `enum class` rather than unscoped `enum`, and define dedicated `enum class` types instead of boolean parameters in function interfaces.
- **Ownership**: use `std::unique_ptr` for exclusive ownership, `std::shared_ptr` for shared ownership, and raw pointers or references strictly for non-owning access.
- **Portability**: favor standard C++23 and POSIX interfaces; isolate unavoidable platform differences (such as Linux vs. macOS/AppleClang) behind minimal `#if __linux__` / `#else` blocks with a comment stating why they differ.
