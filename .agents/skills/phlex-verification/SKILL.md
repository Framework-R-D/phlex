---
name: phlex-verification
description: Configure, build, or verify Phlex in a standalone checkout, Spack MPD workspace, or devcontainer. Use for CTest selection, build options, hooks, coverage, or environment setup; use phlex-pr-workflow to run Actions with act.
---

# Phlex Build and Verification

1. Identify the workspace and build directory. Verify the intended toolchain in the shell that will build. If the setup uses Spack, also verify that the intended environment is active; a container or a successful setup message is not proof. See the [local setup guidance](references/local-checks.md#build-and-test).
2. Use `scripts/verify.sh` for the normal build and test gate. It builds, lists the selected tests, and then runs them, failing on an empty selection. Reserve test-only operations for an already current build.
3. Read [local verification details](references/local-checks.md) for the relevant invocation, or follow the canonical pointers there for CMake options, coverage, hooks, or packaging.
