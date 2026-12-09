---
name: phlex-verification
description: Configure, build, or verify Phlex in a standalone checkout, Spack MPD workspace, or devcontainer. Use for CTest selection, build options, hooks, coverage, or environment setup; use phlex-pr-workflow to run Actions with act.
---

# Phlex Build and Verification

1. Identify the actual workspace and build directory. Use the preconfigured environment in `phlex-dev`; elsewhere, follow the setup procedure for the current checkout in the [scripts guide](../../../scripts/README.md).
2. Use `scripts/verify.sh` for the normal build and test gate. It builds, lists the selected tests, and then runs them, failing on an empty selection. Reserve test-only operations for an already current build.
3. Read [local verification details](references/local-checks.md) for the relevant invocation, or follow the canonical pointers there for CMake options, coverage, hooks, or packaging.
