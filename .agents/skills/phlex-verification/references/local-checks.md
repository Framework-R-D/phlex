# Phlex Local Checks

## Build and Test

- For standalone and MPD commands, environment setup, and deliberate test-only reruns, use the [scripts guide](../../../../scripts/README.md#build-and-test-verification). In MPD, select the project and run a direct MPD test in the same shell invocation. List the exact selection first and reject zero matches.
- When configuring a build, consult [CMakePresets.json](../../../../CMakePresets.json) and [CMakeLists.txt](../../../../CMakeLists.txt) for current options and dependencies. The presets do not set `binaryDir`; use `cmake --preset default -B build` for a new default standalone build, or supply the appropriate explicit directory for a different preset.
- See the [runtime configuration guide](../../../../docs/source/guide/configuration.rst) for `PHLEX_PLUGIN_PATH` and `SPDLOG_LEVEL`. For embedded Python and `PYTHONPATH`, see the [Python interoperability skill](../../phlex-python-interop/SKILL.md).

## Other Verification Tasks

- For formatting and static hooks, use the checked-in [pre-commit config](../../../../.pre-commit-config.yaml). With `prek` or `pre-commit` already available, run `run --files` followed by the changed file paths during development, and `run --all-files` before opening a PR.
- Start with [DEVELOPING.md](../../../../DEVELOPING.md#building-with-coverage) for coverage modes, generated-file normalization, and uploads. The [scripts guide](../../../../scripts/README.md) covers reporting tools.
- Consult the [devcontainer guide](../../../../.devcontainer/README.md) and [devcontainer config](../../../../.devcontainer/devcontainer.json) for devcontainer or Podman changes. See [INSTALLATION.md](../../../../INSTALLATION.md) for end-user Spack setup or external recipe changes.
