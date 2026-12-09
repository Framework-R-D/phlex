# Phlex Local Checks

## Build and Test

- In `phlex-dev`, use the preconfigured environment from an interactive Bash session; do not assume a non-interactive shell sourced `/entrypoint.sh`. Elsewhere, follow the [scripts guide](../../../../scripts/README.md#build-and-test-verification) for setup. In the same shell that will build, verify the intended activation with `spack env status` and check the compiler and build tools (for an existing build, also check the configured compiler). If setup cannot activate the intended environment, report the blocker instead of using another one silently.
- For standalone and MPD commands, environment setup, and deliberate test-only reruns, use the [scripts guide](../../../../scripts/README.md#build-and-test-verification). In MPD, select the project and run a direct MPD test in the same shell invocation. List the exact selection first and reject zero matches.
- When configuring a build, consult [CMakePresets.json](../../../../CMakePresets.json) and [CMakeLists.txt](../../../../CMakeLists.txt) for current options and dependencies. The presets do not set `binaryDir`; use `cmake --preset default -B build` for a new default standalone build, or supply the appropriate explicit directory for a different preset.
- See the [runtime configuration guide](../../../../docs/source/guide/configuration.rst) for `PHLEX_PLUGIN_PATH` and `SPDLOG_LEVEL`. For embedded Python and `PYTHONPATH`, see the [Python interoperability skill](../../phlex-python-interop/SKILL.md).

## Other Verification Tasks

- For formatting and static hooks, use the checked-in [pre-commit config](../../../../.pre-commit-config.yaml). With `prek` or `pre-commit` available, run `run --files` followed by the changed file paths during development, and `run --all-files` before opening a PR. Some hooks rewrite files; inspect any changes before rerunning. If neither tool is available, see the [hook setup guide](../../../../DEVELOPING.md#pre-commit) or report the check as not run.
- Start with [DEVELOPING.md](../../../../DEVELOPING.md#building-with-coverage) for coverage modes, generated-file normalization, and uploads. The [scripts guide](../../../../scripts/README.md) covers reporting tools.
- Consult the [devcontainer guide](../../../../.devcontainer/README.md) and [devcontainer config](../../../../.devcontainer/devcontainer.json) for devcontainer or Podman changes. See [INSTALLATION.md](../../../../INSTALLATION.md) for end-user Spack setup or external recipe changes.
