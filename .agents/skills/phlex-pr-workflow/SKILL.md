---
name: phlex-pr-workflow
description: Inspect or respond to Phlex pull-request reviews, use phlexbot commands, or run GitHub Actions locally with act. Use for review threads, check results, and PR automation rather than issue triage or local CTest selection.
---

# Phlex PR Workflow

1. Identify the repository, PR number, and current head. Read [review and automation details](references/review-and-automation.md) for the operation you need.
2. Review inline comments, general discussion, and review states separately. Verify findings at the relevant revision; leave thread resolution to the reviewer.
3. Do not push, reply, or trigger a workflow without authorization. A `@phlexbot` post changes GitHub state, and fix workflows can also push to the PR branch.
