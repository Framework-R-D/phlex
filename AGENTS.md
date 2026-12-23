# Phlex

Phlex is a C++23 and Python data-processing framework for high-energy physics. The primary repository is [Framework-R-D/phlex](https://github.com/Framework-R-D/phlex).

## Repository Rules

- Use [scripts/verify.sh](scripts/README.md#build-and-test-verification) as the normal local build-and-test gate. Use test-only CTest or MPD runs only with a current build; an empty test selection is a failure. Run the repository's configured checks before opening a PR.
- Use fork-based PRs targeting `Framework-R-D/phlex` `main`, except for backports to a maintainer-approved release branch. A PR needs review and all CI checks to pass before merge. Create new branches without tracking until the initial push to your fork. Leave review-thread resolution to the reviewer.
- Get authorization before changing remote state: pushing, posting comments, changing issues or labels, or dispatching workflows.
  Posting `@phlexbot` commands can run workflows and publish patch artifacts; fix commands do not push to the PR branch.
- End text files with a single newline and no trailing whitespace. Write comments that explain why, and delete unused code instead of commenting it out.
- Write new or revised Markdown prose with one sentence per source line, preserving Markdown structure and leaving untouched prose as-is.
- For any language or file type, keep formatting-only changes relative to the PR's target branch separate from content changes whenever possible, preferably in a separate PR or a dedicated commit.
  This includes cleanup prompted by changed style rules or by earlier commits that bypassed checks.
- Before changing domain behavior, architecture, or shared terminology, read the [domain guidance](docs/agents/domain.md) and consult the relevant companion design sources. Report when those sources are unavailable.

## Repository Layout and Ecosystem

The framework lives in `phlex/`, plugins in `plugins/`, optional persistence in `form/`, and tests in `test/`. Companion repositories are under `/workspaces/` in `phlex-dev`. In MPD, work through the `srcs/phlex` symlink and use `find -L` when searching `srcs/`.

| Repository | Ownership and follow-up |
| --- | --- |
| `Framework-R-D/phlex` | Default issue tracker. Include required `phlex-dev`, `phlex-ci`, or Spack environment updates in the same PR. |
| `Framework-R-D/phlex-design` | Design, glossary, and design decisions. File required design-doc follow-up here. |
| `Framework-R-D/phlex-examples` | User workflows. File follow-up here if a change breaks or invalidates an example. |
| `Framework-R-D/phlex-spack-recipes` | Packaging. File follow-up here for any change that affects the recipes, including package variants, dependencies, or version constraints. |
| `Framework-R-D/phlex-coding-guidelines` | Canonical contributor coding guidance. |

If an issue cannot be filed in the relevant companion repository, use the primary Phlex tracker instead. If no authorized filing route is available, report the obligation without making the change.

## Task Skills

For each subtask, use the applicable Phlex skill as the default procedure unless the developer selects another procedure in the request or their active instructions. If using the Phlex procedure and the client cannot discover the skill, read its linked `SKILL.md` where permitted. Read only the guidance needed for the subtask and reread it on resume if it is no longer in context.

An alternative procedure does not waive repository requirements, project conventions, or authorization boundaries. Use the relevant Phlex references below for local rules and facts even when you do not load the Phlex skill. The checked-in code and configuration define current behavior.

| Task | Default skill or Markdown fallback | Phlex reference |
| --- | --- | --- |
| C++ sources, headers, Catch2, or clang-tidy | [phlex-cpp](.agents/skills/phlex-cpp/SKILL.md) | [C++ conventions and configuration](.agents/skills/phlex-cpp/references/conventions.md) |
| Python scripts, pytest, Ruff, or typing | [phlex-python](.agents/skills/phlex-python/SKILL.md) | [Python tooling and test registration](.agents/skills/phlex-python/references/tooling.md) |
| Embedded Python, typed products, NumPy, or hybrid workflows | [phlex-python-interop](.agents/skills/phlex-python-interop/SKILL.md) | [Plugin contracts](.agents/skills/phlex-python-interop/references/plugin-contracts.md) |
| Build, local verification, coverage, or environment setup | [phlex-verification](.agents/skills/phlex-verification/SKILL.md) | [Local verification requirements](.agents/skills/phlex-verification/references/local-checks.md) |
| Filing an issue, issue/spec triage, labels, or GitHub issue dependencies | [phlex-issue-triage](.agents/skills/phlex-issue-triage/SKILL.md) | [Tracker](.agents/skills/phlex-issue-triage/references/issue-tracker.md) and [labels](.agents/skills/phlex-issue-triage/references/triage-labels.md) |
| Opening a PR, PR checks/status, PR review threads, `@phlexbot`, or local Actions with `act` | [phlex-pr-workflow](.agents/skills/phlex-pr-workflow/SKILL.md) | [PR-opening preflight and issue references](.agents/skills/phlex-issue-triage/references/issue-tracker.md#before-opening-a-pull-request), [status and checks](.agents/skills/phlex-pr-workflow/references/review-and-automation.md#pr-status-and-checks), [review threads](.agents/skills/phlex-pr-workflow/references/review-and-automation.md#review-threads), and [bot commands and local Actions](.agents/skills/phlex-pr-workflow/references/review-and-automation.md#phlex-automation) |

When editing build, workflow, YAML, Jsonnet, or documentation files, use the applicable checks in [.pre-commit-config.yaml](.pre-commit-config.yaml), [.gersemirc](.gersemirc), and [.markdownlint-cli2.yaml](.markdownlint-cli2.yaml). Do not assume the [Jules bootstrap](dev/jules/README.md#standard-procedure-for-jules) provides a working build environment.
