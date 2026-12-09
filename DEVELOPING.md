# Phlex developer notes

## Contributions

> [!NOTE]
> The contribution policy is currently under development.

Except in rare circumstances, changes to the `phlex` repository are proposed and considered through GitHub pull requests (PRs).

> [!NOTE]
>
> - Both external contributors and framework developers are expected to abide by this contribution policy.
> - Even if you are a contributor with merge privileges, your PR should be reviewed by someone else before being merged into the `main` branch.

## Build and Test Verification

[`scripts/verify.sh`](scripts/README.md#build-and-test-verification) can be used to build
the project and then run all tests or only those matching a supplied test-name
pattern. Tests run only after a successful build. The command returns a nonzero
exit status if the build fails, no tests match the pattern, or any test fails.
For an MPD project, it discovers the build directory automatically; for a
standalone build, supply the build directory explicitly. Test-only runs do not
establish build freshness; use them only when the build is already current.

## Building with Coverage

Phlex supports comprehensive code coverage measurement using CMake's built-in coverage support:

```bash
# From the Phlex source root, configure with GCC coverage flags
cmake --preset coverage-gcc -B build-coverage-gcc

# Build and run tests
./scripts/verify.sh --build-dir build-coverage-gcc

# Generate coverage reports
cmake --build build-coverage-gcc --target coverage-xml
cmake --build build-coverage-gcc --target coverage-html
cmake --build build-coverage-gcc --target coverage
```

Optional cleanup, after saving any reports you want to keep: `coverage-clean` removes coverage reports and data, including GCC's `.gcda` and `.gcno` files. Use a fresh coverage build before collecting again.

```bash
cmake --build build-coverage-gcc --target coverage-clean
```

The coverage system:

- Uses GCC's built-in `gcov` for instrumentation
- Generates reports with `gcovr` (XML) and `lcov` (HTML)
- Automatically filters to project sources only
- Handles known GCC coverage bugs gracefully
- Integrates with VS Code coverage extensions

### Using the Coverage Script

For convenience, the `scripts/coverage.sh` script automates the entire coverage workflow:

```bash
# Complete workflow (recommended)
./scripts/coverage.sh all

# Individual commands
./scripts/coverage.sh setup       # Configure and build with coverage
./scripts/coverage.sh test        # Run tests with coverage
./scripts/coverage.sh xml         # Generate XML report
./scripts/coverage.sh html        # Generate HTML report
./scripts/coverage.sh view        # Open HTML report in browser
./scripts/coverage.sh summary     # Show coverage summary
./scripts/coverage.sh upload      # Upload to Codecov

# Chain multiple commands
./scripts/coverage.sh setup test html view
```

**Important**: Coverage data becomes stale when source files change. Always rebuild before generating reports:

```bash
./scripts/coverage.sh setup test html  # Rebuild → test → generate HTML
```

The script automatically:

- Detects standalone vs. multi-project build configurations
- Sources environment setup scripts (`setup-env.sh`)
- Detects stale instrumentation and rebuilds when needed
- Handles generated source files via temporary symlink trees
- Normalizes coverage paths for Codecov compatibility

### Coverage and Generated Files

The coverage system handles generated C/C++ files (e.g., from code generators) by:

1. Creating a temporary symlink tree at `.coverage-generated/` in the repository root
2. Mapping build-directory paths to repository-relative paths using `--path-map`
3. Normalizing XML paths with `normalize_coverage_xml.py` before upload

This ensures Codecov can match coverage data to the correct files in your repository.

### VS Code Integration

After generating HTML coverage, the script copies `lcov.info` to the workspace root for VS Code extensions like Coverage Gutters. Install the extension and open any source file to see coverage indicators in the gutter.

### Uploading to Codecov

To upload coverage manually:

```bash
# Set your token (choose one method)
export CODECOV_TOKEN='your-token'
echo 'your-token' > ~/.codecov_token && chmod 600 ~/.codecov_token

# Upload
./scripts/coverage.sh xml upload
```

The upload command uses the Codecov CLI and automatically normalizes paths for repository compatibility.

## Coverage in CI

The project automatically runs coverage analysis on every PR and push to the `main` and `release/*` branches. The workflow:

1. Builds with `-DCMAKE_BUILD_TYPE=Coverage -DENABLE_COVERAGE=ON`
2. Runs all tests via `ctest`
3. Generates XML coverage report using `cmake --build . --target coverage-xml`
4. Normalizes paths for generated files using `normalize_coverage_xml.py`
5. Uploads to [Codecov](https://codecov.io/gh/Framework-R-D/phlex) via `codecov/codecov-action@v4`

Coverage reports are uploaded to Codecov for tracking and PR integration, with automatic comments on PRs showing coverage changes.

## Running clang-tidy

For clang-tidy workflow behavior, local command examples, and configuration details, see [CLANG_TIDY_CONFIGURATION.md](CLANG_TIDY_CONFIGURATION.md).

## Catch2 Assertions in Framework Tests

Test code that can execute on a framework worker thread must use non-fatal `CHECK`-family assertions.
Do not use `FAIL`, `SKIP`, `REQUIRE`, or any `REQUIRE_*` macros from worker threads; fatal assertions
and `SKIP` throw exceptions that can escape Catch2's test-case boundary. Do not use `SECTION`,
test-case, generator, or benchmark macros from worker threads either.

## On GitHub Copilot

The `.github/copilot-instructions.md` contains various "ground rules" to be observed by GitHub Copilot for every session. They are intended to be useful for everyone, but you can override or augment them yourself by creating a `<workspace>/.github/copilot-instructions.md` file. If this file exists, its contents will be merged with—but take precedence over—the repository level instructions.

The instructions in this file were created not by hand, but by asking Copilot to produce instructions for itself to achieve a goal, such as, "Please update the instructions file to ensure adherence to `markdown-lint` rules when generating Markdown files." This way (hopefully), the instructions are more likely to have the intended effect on the AI since they were generated by the AI itself.

If you wish to add your own personalized instructions, or adjust/augment the repository-level instructions via PR, best results will be achieved by following this method rather than writing them yourself except in the most trivial of cases.

## Pre-commit

The tool pre-commit offers a framework for setting up hooks that are run on staged files before committing, ensuring correct formatting and catching some errors before they end up in a commit.

In the devcontainer, `prek` (a faster Rust re-implementation of `pre-commit`) is already installed and the hooks are configured automatically. No manual setup is needed in that environment.

Outside the devcontainer, install `pre-commit` or `prek` using your system package manager or `uv`/`pip(x)`, e.g. `uv tool install pre-commit`.

To set up the hooks in the Phlex repository, run the `pre-commit install` command once in the repository. The hooks now should run automatically prior to each commit.

To skip a check temporarily, run `SKIP=ruff-format git commit -m "..."`. To skip all hooks, you can use the `--no-verify` flag to `git commit`.

To manually run hooks over all files, run `pre-commit run --all-files`.

The pre-commit hooks are configured in `.pre-commit-config.yaml`.

For further reference, see the extensive [pre-commit documentation](https://pre-commit.com/).
