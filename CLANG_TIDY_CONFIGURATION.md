# Clang-Tidy Configuration for Phlex

## Overview

This document describes the clang-tidy configuration and workflows for enforcing C++ Core Guidelines in the Phlex project.

## Configuration File: `.clang-tidy`

The project uses clang-tidy to enforce modern C++23 best practices and C++ Core Guidelines compliance.

### Enabled Check Categories

**Core Guidelines (`cppcoreguidelines-*`):**

- Enforces C++ Core Guidelines recommendations
- Ensures proper resource management (RAII)
- Validates special member functions (rule of five)
- Checks for proper use of const and constexpr
- **Disabled checks:**
  - `avoid-magic-numbers` - Too restrictive for scientific code
  - `avoid-c-arrays` - C arrays sometimes needed for interop
  - `pro-bounds-*` - Allow pointer arithmetic where necessary
  - `macro-usage` - Macros sometimes necessary
  - `non-private-member-variables-in-classes` - Allow public data members in simple structs

**Bug Prevention (`bugprone-*`):**

- Detects common programming errors
- Identifies suspicious constructs
- Catches potential undefined behavior
- **Disabled checks:**
  - `easily-swappable-parameters` - Too many false positives
  - `exception-escape` - Exception handling sometimes intentional

**Security (`cert-*`):**

- CERT C++ Secure Coding Standard compliance
- Security-focused checks for vulnerabilities

**Concurrency (`concurrency-*`):**

- Thread safety checks
- Race condition detection
- Mutex usage validation

**Modernization (`modernize-*`):**

- Suggests modern C++ features (auto, range-for, nullptr, etc.)
- Recommends C++23 idioms
- **Disabled checks:**
  - `use-trailing-return-type` - Not required for all functions

**Performance (`performance-*`):**

- Identifies inefficient code patterns
- Suggests const-ref parameters
- Detects unnecessary copies

**Portability (`portability-*`):**

- Cross-platform compatibility checks
- Ensures standard-conforming code

**Readability (`readability-*`):**

- Enforces consistent naming conventions
- Checks function complexity
- Validates identifier clarity
- **Disabled checks:**
  - `function-cognitive-complexity` - Too restrictive
  - `identifier-length` - Short names acceptable in context
  - `magic-numbers` - Duplicate of cppcoreguidelines check

**Static Analysis (`clang-analyzer-*`):**

- Deep static analysis of code
- Control flow analysis
- Null pointer dereference detection

### Naming Conventions

The configuration enforces consistent naming:

- **Namespaces:** `lower_case`
- **Classes/Structs/Enums:** `lower_case`
- **Functions:** `lower_case`
- **Variables/Parameters:** `lower_case`
- **Private/Protected/Constant Members:** `lower_case` with `_` suffix
- **Macros:** `UPPER_CASE`
- **Constants/Enum Values:** `lower_case`
- **Type Aliases/Typedefs:** `lower_case`
- **Template Parameters:** `CamelCase`

### Function Complexity Limits

- **Line Threshold:** 100 lines per function
- **Statement Threshold:** 50 statements per function
- **Branch Threshold:** 10 branches per function

## GitHub Actions Workflows

### Clang-Tidy Check (`clang-tidy-check.yaml`)

**Purpose:** Automatically check C++ code for Core Guidelines compliance on pull requests

**Triggers:** `pull_request`, `push` to `release/*` branches, `issue_comment` (`@phlexbot tidy-check`), `workflow_dispatch`

**Features:**

- Runs on every PR and release-branch push, on manual trigger, and on `@phlexbot tidy-check` comment
- Configures project with the `clang-tidy` CMake preset (enables compile commands export and disables C++ module scanning)
- Runs `run-clang-tidy` over selected source trees (`phlex`, `form`, `plugins`, `test`)
- Reports warnings and errors with detailed output
- Uploads clang-tidy fixes YAML, log, and PR number as artifacts (retention: 7 days)
- For `issue_comment` and `workflow_dispatch` events, posts inline PR comments directly
- For `pull_request` events, defers comment posting to `clang-tidy-report.yaml` (see below)

**How it works:**

1. Configure the project with the `clang-tidy` CMake preset (implies `CMAKE_EXPORT_COMPILE_COMMANDS=YES` and `CMAKE_CXX_SCAN_FOR_MODULES=OFF`)
2. Run `run-clang-tidy -p <build-dir> -export-fixes <build-dir>/clang-tidy-fixes.yaml -j <N>` from the source root
3. Restrict path arguments to source directories so generated build files are excluded
4. On `pull_request` events, save `pr_number.txt` alongside the fix artifacts
5. Upload artifacts; `clang-tidy-report.yaml` picks them up for fork-safe PR commenting

**How to use:**

- Automatically runs on every pull request
- Review inline PR comments for details (posted by `clang-tidy-report.yaml` for PR events)
- Comment `@phlexbot tidy-fix` to attempt automatic fixes

### Clang-Tidy Report (`clang-tidy-report.yaml`)

**Purpose:** Post clang-tidy results as PR comments for pull requests, including those from fork repositories

**Trigger:** `workflow_run` on completion of the "Clang-Tidy Check" workflow

**Why a separate workflow?**

For pull requests from forked repositories, GitHub caps the `GITHUB_TOKEN` at read-only
access during `pull_request` events, regardless of the `permissions:` block in the YAML.
Posting PR comments (a write operation) therefore cannot be done inside `clang-tidy-check.yaml`
for fork PRs. The `workflow_run` event always runs in the base repository's context and can
be granted write access, so `clang-tidy-report.yaml` handles all PR comment posting for
`pull_request`-triggered runs.

**How it works:**

1. Triggered after every "Clang-Tidy Check" run that was itself triggered by a `pull_request` event
2. Downloads the `clang-tidy-check` artifact bundle (which includes `pr_number.txt`, `clang-tidy-fixes.yaml`, and `clang-tidy-new-issues.txt`) using the originating `run-id` for cross-run artifact access
3. Extracts the PR number from `pr_number.txt`
4. Calls the `post-clang-tidy-results` action to post inline comments and a summary

### Clang-Tidy Fix (`clang-tidy-fix.yaml`)

**Purpose:** Automatically apply clang-tidy fixes when triggered by comment

**Features:**

- Triggered by a `@phlexbot tidy-fix` comment on a PR
- Optionally append comma-separated checks without brackets, as in `@phlexbot tidy-fix modernize-use-nullptr,readability-identifier-naming`
- Attempts to reuse existing fixes from check workflow artifacts only when no checks are specified
- Runs `run-clang-tidy` for a scoped request or if no prior fixes artifact is available
- Applies fixes using `clang-apply-replacements`
- If fixes are produced, attempts to commit and push them when eligible; for forks that disallow maintainer edits, uploads a patch instead. An eligible push can still fail. See the [Phlexbot fix contract](.agents/skills/phlex-pr-workflow/references/review-and-automation.md#bot-commands).
- Posts inline PR comments with remaining issues

**How it works:**

1. For an unscoped request, try to download existing `clang-tidy-fixes.yaml` from prior check/fix workflow runs
2. For a scoped request or when no artifact is available, configure with the `clang-tidy` CMake preset
3. Run `run-clang-tidy` (optionally with `-checks=-*,<requested-checks>`) to generate fixes
4. Apply fixes using `clang-apply-replacements`, then hand any changes to the shared fix action for a push attempt or patch upload as described above

**Important notes:**

- Not all issues can be auto-fixed (some require manual intervention)
- If no files change, there is nothing to push or upload
- Review auto-generated changes before merging
- Complex refactorings may need manual implementation

**How to use:**

1. Review clang-tidy check results
2. With authorization, comment `@phlexbot tidy-fix` on the PR
3. Check the workflow result for a successful push, a patch artifact, or a failure. Before reporting no changes, inspect the `run-clang-tidy` and `clang-apply-replacements` logs for the steps that ran, including artifact application if applicable. The workflow can report success even when one of these tools failed because their exit statuses are ignored.
4. Review the pushed changes or the patch, if any, and address any remaining issues manually

## CMake Integration

### Build-Time Integration

Enable clang-tidy during compilation using `CMAKE_CXX_CLANG_TIDY`:

```bash
cmake -DCMAKE_CXX_CLANG_TIDY='clang-tidy' -B build -S .
cmake --build build
```

When enabled, clang-tidy runs automatically on every C++ file during compilation, providing immediate feedback.

For broad, parallel project scans that export fixes, prefer `run-clang-tidy` over `CMAKE_CXX_CLANG_TIDY='...;--export-fixes=...'`.
When `--export-fixes` is attached to `CMAKE_CXX_CLANG_TIDY` in parallel builds, multiple compiler invocations can race to overwrite the same fixes file.

To export fixes for later application via build-time clang-tidy (suitable for small or serial builds):

```bash
cmake -DCMAKE_CXX_CLANG_TIDY='clang-tidy;--export-fixes=clang-tidy-fixes.yaml' -B build -S .
cmake --build build
clang-apply-replacements build
```

Note: The project sets `CMAKE_EXPORT_COMPILE_COMMANDS=ON` by default, which generates `compile_commands.json` for clang-tidy to use.

## Integration with Existing Workflows

The clang-tidy workflows complement the existing formatting workflows:

- **Check:** `@phlexbot tidy-check` runs clang-tidy and reports findings without pushing fixes.
- **Fix:** `@phlexbot tidy-fix` applies available clang-tidy fixes; `@phlexbot format` runs the formatter fix workflows, not clang-tidy.

See the [Phlexbot command table](.agents/skills/phlex-pr-workflow/references/review-and-automation.md#bot-commands) for authorization and push-or-patch behavior.

## Local Usage

### Build-Time Checks

Enable clang-tidy to run on every file during compilation:

```bash
cmake -DCMAKE_CXX_CLANG_TIDY='clang-tidy' -B build -S .
cmake --build build -j $(nproc)
```

This provides immediate feedback as you build, catching issues early.

### Targeted Checks with `run-clang-tidy` (Recommended for branch workflows)

Use this path for a specific check across all project source files while matching CI/workflow behavior:

```bash
cmake -S /workspaces/phlex --preset clang-tidy -GNinja \
      -B /workspaces/phlex/build-clang-tidy

run-clang-tidy -p /workspaces/phlex/build-clang-tidy \
               -export-fixes=/workspaces/phlex/build/clang-tidy-fixes.yaml \
               -source-filter='/workspaces/phlex/(phlex|form|plugins|test)/.*' \
               -j "$(nproc)" \
               -fix -format \
               -checks='-*,bugprone-throwing-static-initialization'
```

Notes:

- The `run-clang-tidy` script in this environment uses single-dash long options (for example `-checks`, `-fix`, `-format`, `-export-fixes`).
- The `clang-tidy` preset (specifically `-DCMAKE_CXX_SCAN_FOR_MODULES=OFF`) prevents compile command entries from depending on generated module map response files that may be absent during standalone clang-tidy runs. This is why we configure into `build-clang-tidy/` instead of the perhaps more usual `build/`.
- Replace path prefixes as appropriate for non-devcontainer and/or out-of-source builds.
- The output `clang-tidy-fixes.yaml` file is directed to `build/` for compatibility with the VSCode devcontainer tasks to convert into into a problems log file and load it into the `PROBLEMS` tab.
- If you only want diagnostics first, remove `-fix -format`.

### Generate and Apply Fixes

To generate fixes and apply them:

```bash
# Configure with fix export
cmake -DCMAKE_CXX_CLANG_TIDY='clang-tidy;--export-fixes=clang-tidy-fixes.yaml' -B build -S .

# Build (generates fixes)
cmake --build build -j $(nproc)

# Apply fixes
clang-apply-replacements build
```

### Manual Invocation

For manual control, you can run clang-tidy directly:

```bash
# Check a specific file
clang-tidy -p build phlex/core/framework_graph.cpp

# Apply fixes to a specific file
clang-tidy -p build --fix phlex/core/framework_graph.cpp

# Check all project files
find phlex -name "*.cpp" | xargs clang-tidy -p build
```

## VS Code Integration

The project's `.clang-tidy` configuration is automatically used by:

- **clangd** (if configured as C++ language server)
- **C/C++ extension** with clang-tidy integration enabled

To enable real-time clang-tidy feedback in VS Code, add to `.vscode/settings.json`:

```json
"C_Cpp.codeAnalysis.clangTidy.enabled": true,
"C_Cpp.codeAnalysis.clangTidy.useBuildPath": true
```

## Customization

To adjust checks or settings, edit `.clang-tidy`:

1. Add/remove check categories in the `Checks:` section
2. Modify naming conventions in `CheckOptions`
3. Adjust complexity thresholds
4. Enable/disable specific rules

After changes, test locally before committing to ensure the configuration works as expected.

## References

- [C++ Core Guidelines](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines)
- [Clang-Tidy Documentation](https://clang.llvm.org/extra/clang-tidy/)
- [Clang-Tidy Checks List](https://clang.llvm.org/extra/clang-tidy/checks/list.html)
