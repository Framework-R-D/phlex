# Phlex

Phlex (**P**arallel, **h**ierarchical, and **l**ayered **ex**ecution) is a C++23 and Python data-processing framework for high-energy physics (DUNE), built on an Intel oneTBB DAG execution engine with a type-safe product store, runtime-configurable data-layer hierarchies, dynamic plugin loading, and Jsonnet workflow configuration.
Source code is licensed under Apache 2.0 at [Framework-R-D/phlex](https://github.com/Framework-R-D/phlex).

## Read By Task

- **C++ code**: read [agents/cpp.md](agents/cpp.md) before writing or reviewing C++ headers, sources, or Catch2 tests.
- **Python code**: read [agents/python.md](agents/python.md) before writing or reviewing Python scripts, tests, or [pyproject.toml](pyproject.toml) configuration.
- **Python/C++ plugin and hybrid workflows**: read [agents/python-cpp.md](agents/python-cpp.md) and [plugins/python/README.md](plugins/python/README.md) when working on `plugins/python/`, C API/NumPy type converters, or `test/python/` integration workflows.
- **Environment, verification, and utility scripts**: read [scripts/README.md](scripts/README.md) when initializing Spack/MPD or system-package environments (`setup-env.sh`), running `verify.sh` or test-only CTest/MPD commands, collecting coverage (`coverage.sh`), or post-processing clang-tidy/CodeQL reports.
- **Build options and dependencies**: read [CMakeLists.txt](CMakeLists.txt) and [CMakePresets.json](CMakePresets.json) when changing compiler flags, dependencies (`cetmodules`, TBB, Boost, Catch2, GSL, Jsonnet), sanitizers (`ENABLE_TSAN`, `ENABLE_ASAN`), profiling (`ENABLE_PERFETTO`, `ENABLE_BUILD_PROFILING`), coverage (`ENABLE_COVERAGE`), or FORM persistence (`PHLEX_USE_FORM`).
- **Clang-tidy**: read [CLANG_TIDY_CONFIGURATION.md](CLANG_TIDY_CONFIGURATION.md) and [.clang-tidy](.clang-tidy) when running `run-clang-tidy`, configuring the `clang-tidy` preset, adjusting check options, or working on the `clang-tidy-check` / `clang-tidy-report` / `clang-tidy-fix` workflows.
- **Coverage and contributions**: read [DEVELOPING.md](DEVELOPING.md) when working on coverage targets, generated-file coverage path normalization, Codecov uploads, or contribution policy.
- **CMake, Jsonnet, YAML, Markdown, and hook configs**: consult [.pre-commit-config.yaml](.pre-commit-config.yaml), [.gersemirc](.gersemirc) (CMake `gersemi`), and [.markdownlint-cli2.yaml](.markdownlint-cli2.yaml) (Markdown lint rules) when editing build, workflow-config, YAML, or documentation files.
- **Devcontainer and Podman**: read [.devcontainer/README.md](.devcontainer/README.md) and [.devcontainer/devcontainer.json](.devcontainer/devcontainer.json) when modifying `phlex-dev` container setup, macOS `linux/arm64` Podman initialization, `PHLEX_DEV_IMAGE`, or nested Podman (`PHLEX_ENABLE_NESTED_PODMAN=1`).
- **Local GitHub Actions (`act`)**: read [.actrc](.actrc) before running `act` locally on the host or in `phlex-dev`.
- **End-user Spack installation**: read [INSTALLATION.md](INSTALLATION.md) when changing user-facing Spack setup or external recipe onboarding.
- **Design and domain language**: when companion repositories are present (under `/workspaces/phlex-design` in the devcontainer or `phlex-design/` in an MPD workspace), read `phlex-design/AGENTS.md` and `phlex-design/GLOSSARY.md` before changing architectural behavior or domain terminology.
- **Jules agent environment**: run [dev/jules/prepare-environment.sh](dev/jules/prepare-environment.sh) first when starting work inside a dedicated Jules agent session.

## Agent skills

### Issue tracker

Use GitHub Issues in `Framework-R-D/phlex` by default; honor the companion-repository obligations below.
See [issue tracker guidance](docs/agents/issue-tracker.md).

### Triage labels

Before querying or applying labels by triage role, read the
[Phlex label mapping](docs/agents/triage-labels.md).

### Domain docs

Phlex uses one shared domain context. Before changing domain terminology or
architectural behavior, read [domain guidance](docs/agents/domain.md).

## Repository Layout and Ecosystem

```text
phlex/         Core C++ libraries (app/, core/, model/, metaprogramming/, utilities/) and plugin headers
form/          Experimental FORM/ROOT/RNTuple persistence (core/, form/, persistence/, root_storage/, storage/, util/)
plugins/       Dynamic plugins: python/ (C API + NumPy), layer_generator
test/          C++ Catch2 tests (*_test.cpp), Python workflows (python/), FORM tests (form/), benchmarks/
scripts/       Environment setup, verification, coverage, header-guard fixer, and script unit tests (scripts/test/)
agents/        Language and interop guides for AI agents (cpp.md, python.md, python-cpp.md)
Modules/       Project CMake helpers (private/)
ci/            CI container Dockerfile and Spack environment (spack.yaml)
```

Companion repositories (co-located at `/workspaces/<repo>` in the `phlex-dev` devcontainer; in MPD workspaces, `phlex` is typically symlinked under `srcs/phlex`, so pass `-L` to `find` when searching `srcs/`):

| Repository | Role and cross-repository obligation |
| :--- | :--- |
| `Framework-R-D/phlex` | Primary framework repository (builds with `FNALssi/cetmodules`; uses `phlex-dev` for devcontainers and `phlex-ci` for CI). Include container/Spack environment updates in the same PR when required. |
| `Framework-R-D/phlex-design` | Shared design docs, glossary, and ADRs. Open an issue here (or in `Framework-R-D/phlex` if unavailable) when changes require design documentation updates. |
| `Framework-R-D/phlex-examples` | Example user workflows. Open an issue here (or in `Framework-R-D/phlex` if unavailable) when changes break or invalidate examples. |
| `Framework-R-D/phlex-spack-recipes` | Spack packaging recipes. Open an issue here (or in `Framework-R-D/phlex` if unavailable) when dependencies or version constraints change. |
| `Framework-R-D/phlex-coding-guidelines` | Contributor coding guidelines. |

## Environment, Build, and Verification

1. **Activate the build environment**:
   - **Inside `phlex-dev` devcontainer**: `/entrypoint.sh` pre-activates the Spack toolchain (`cmake`, `ninja`, `gcc`, `gcovr`, `prek`, `gh`); invoke tools directly without sourcing `setup-env.sh` or `/entrypoint.sh`.
   - **Outside the devcontainer**: source `. scripts/setup-env.sh` (standalone clone) or `. srcs/phlex/scripts/setup-env.sh` (MPD workspace) before running build or test commands.
2. **Configure CMake** (when creating a build tree):
   - [CMakePresets.json](CMakePresets.json) omits `binaryDir`; always pass `-B <dir>` explicitly on the command line:

     ```bash
     cmake --preset default -B build
     cmake --preset coverage-clang -B build-coverage-clang
     cmake --preset coverage-gcc -B build-coverage-gcc
     cmake --preset clang-tidy -B build-clang-tidy
     ```

3. **Build and run tests (`scripts/verify.sh`)**:
   - Use `scripts/verify.sh` as the primary local verification gate.
     It builds first, lists matching CTests (`-N`), and executes that exact selection with `--no-tests=error` and untruncated output, failing closed on build errors, empty selections, or test failures:

     ```bash
     # Standalone repository
     bash scripts/verify.sh --build-dir build
     bash scripts/verify.sh --build-dir build --tests '^identifier$' --verbose

     # MPD workspace (run from workspace root with Spack initialized)
     bash srcs/phlex/scripts/verify.sh --project <project-name>
     bash srcs/phlex/scripts/verify.sh --project <project-name> --tests '^scripts:' --verbose
     ```

   - Reserve direct `ctest` or `spack mpd test` calls for deliberate test-only reruns when the build is already current; list with `-N` first and run the identical selection with `--output-on-failure --no-tests=error --timeout 90` (keep `spack mpd select` and `spack mpd test` in the same shell invocation; see [scripts/README.md](scripts/README.md#build-and-test-verification)).
4. **Run formatting and static hooks**:
   - `prek` (Rust drop-in for `pre-commit`) is installed in `phlex-dev` (absent in `phlex-ci`); host environments may provide `pre-commit`.
     Detect the binary and run hooks on touched files during development and across the repo before opening a PR:

     ```bash
     PREKCOMMAND=$(command -v prek || command -v pre-commit)
     "$PREKCOMMAND" run --files <changed-files>
     "$PREKCOMMAND" run --all-files
     ```

Runtime environment variables:

- `PHLEX_PLUGIN_PATH`: colon-separated plugin search directories.
- `PYTHONPATH`: set only to user Python module directories (such as test sources or generated build outputs); `pymodule.cpp` configures prefix and virtual-environment `site-packages`.
- `SPDLOG_LEVEL`: runtime logging verbosity.

When running GitHub Actions locally with `act`, keep [.actrc](.actrc) intact and exclude generated checkouts (such as `phlex-src/`) from lint inputs. Remove only artifacts you have verified were created by the current run; leave pre-existing paths untouched.

## Cross-Cutting File and Comment Rules

- End every text file with a single `\n` and keep zero trailing whitespace on all lines.
- Write comments that explain *why* (including why an expected guard or lock is absent) and describe current code state only; delete unused code rather than commenting it out.

## Pull Requests, Reviews, and `@phlexbot`

- **Branches and PRs**: use fork-based PRs targeting `Framework-R-D/phlex` `main`; every PR requires review before merge and green CI checks.
  Create branches without upstream tracking (`git switch --no-track -c <branch>`) and set tracking only on initial push to your fork (`git push -u <fork> <branch>`).
- **Addressing PR review comments**:
  1. Fetch inline review threads (`gh api repos/Framework-R-D/phlex/pulls/<N>/comments`), general issue comments (`gh api repos/Framework-R-D/phlex/issues/<N>/comments`), and review states (`gh api repos/Framework-R-D/phlex/pulls/<N>/reviews`), then group findings by file/topic before editing.
  2. After pushing fixes, reply in each comment thread explaining what changed and why (`gh api repos/Framework-R-D/phlex/pulls/<N>/comments --method POST --field body="..." --field in_reply_to=<comment_id>`); leave thread resolution to the reviewer.
  3. When you disagree with a requested change, reply with your reasoning before pushing an alternative implementation.
  4. Prefer `@phlexbot` auto-fixes when authorized to post the command and allow the workflow to update the PR branch. Keep formatting separate from logic changes.

`@phlexbot` PR comment commands require `OWNER`, `COLLABORATOR`, or `MEMBER` association. Fix workflows can push commits to the PR branch and require `WORKFLOW_PAT` on forks. Check workflows do not push commits but can post results to GitHub.

| Comment | Effect |
| :--- | :--- |
| `@phlexbot format` | Run the format fixers in parallel. Each can push its own commit; the workflow combines the results in a PR comment, not the commits. |
| `@phlexbot clang-fix` / `cmake-fix` / `python-fix` / `markdown-fix` / `jsonnet-fix` / `yaml-fix` / `header-guards-fix` | Run the named single-domain formatter and push fixes |
| `@phlexbot tidy-fix [check1,check2,...]` | Apply `clang-tidy` fixes (optionally scoped to specific checks) and push |
| `@phlexbot tidy-check` | Run read-only `clang-tidy` check and post results |
| `@phlexbot build` / `@phlexbot coverage` | Trigger the `cmake-build` or `coverage` workflow |
