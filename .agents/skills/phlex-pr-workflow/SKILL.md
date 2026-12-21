---
name: phlex-pr-workflow
description: Open or review Phlex pull requests, check issue references, respond to review feedback, use phlexbot commands, or run GitHub Actions locally with act. Use for PR descriptions, review threads, check results, and PR automation rather than issue filing or local CTest selection.
---

# Phlex PR Workflow

- **Open a PR:** use the [issue search and reference preflight](../phlex-issue-triage/references/issue-tracker.md#before-opening-a-pull-request).
- **Check an existing PR:** identify its repository, number, and current head. For status or checks alone, use [`gh pr view` or `gh pr checks`](references/review-and-automation.md#pr-status-and-checks); do not collect comments for that lookup.
- **Review or reply:** use [Review Threads](references/review-and-automation.md#review-threads). Verify findings at the relevant revision and leave thread resolution to the reviewer.
- **Run workflows:** read only [Bot Commands](references/review-and-automation.md#bot-commands) or [Local Actions](references/review-and-automation.md#local-actions) as needed.

Do not push, post, or dispatch without authorization.
Bot fix commands publish patch artifacts instead of pushing to the PR branch.
