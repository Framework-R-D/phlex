# Issue tracker: GitHub

Use `Framework-R-D/phlex` as the default tracker. Follow the companion-repository obligations in [AGENTS.md](../../../../AGENTS.md#repository-layout-and-ecosystem) for design, examples, and packaging work. Always pass the actual `--repo OWNER/REPO` to `gh issue` and use explicit `repos/OWNER/REPO/...` endpoints with `gh api`; do not infer the tracker from `origin`. Get authorization before creating, commenting on, labeling, or closing an issue.

## Operations

- Read a ticket and its discussion: `gh issue view <number> --repo Framework-R-D/phlex --json number,title,body,state,labels,comments`.
- Find tickets: `gh issue list --repo Framework-R-D/phlex` with the relevant
  state and label filters.
- Publish an authorized spec or ticket: `gh issue create --repo OWNER/REPO` with its title and body. Use the [triage label mapping](triage-labels.md) for Phlex workflow labels; check the companion repository's own labels for work filed there.
- Link child tickets and blockers using GitHub sub-issues and native issue dependencies. If unavailable, write `Part of` and `Blocked by` with issue references in the child body. Use `OWNER/REPO#NUMBER` or a full issue URL for cross-repository links. Check the disposition of each blocker before declaring the issue unblocked.
- Comment, label, or close tickets using `gh issue comment`,
  `gh issue edit`, or `gh issue close` with the explicit repo flag.
  Explain the disposition when closing a ticket.

## Before filing an issue

Search both open and closed issues in the repository that owns the affected behavior before creating a new issue. For example, use `gh issue list --repo OWNER/REPO --state all --search "distinctive error or feature terms"` and inspect plausible matches with `gh issue view`. Search companion repositories too when the report concerns their owned code or documentation. Do not create a duplicate merely because a matching issue is closed or its title uses different terminology.

For a version-specific report, identify the affected version and verify the behavior in that version's release, relevant subsequent patch and release lines, and `main`. Inspect the fix and release evidence rather than assuming a commit on `main` or a closed issue means the fix shipped in every affected line. Record the versions or commits checked and distinguish confirmed fix versions from unverified ones.

If an existing issue tracks the problem, add materially new evidence there instead of opening a duplicate. When the problem is fixed in a later release but persists on a supported line, use the existing issue to request or track a backport and identify the affected line. If the fix is already available in a release appropriate for the task, report the evidence and adjust the environment, dependency, or workflow to use that version when authorized; do not file an issue solely to repeat the fix request. Create a new issue only when the search and version check show that no existing issue or already-available fix appropriately covers the problem.

## Before opening a pull request

Search open and closed issues in the affected repositories and compare each plausible issue with the actual changes. Reference every issue the PR materially addresses, using repository-qualified references for companion-repository issues. Use a closing keyword such as `Fixes #123` only when merging the PR fully resolves that issue. For partial progress, use a non-closing reference such as `Refs #123` and state what remains; do not imply full resolution. If work is a backport, identify the original fix and the target release line explicitly.

## Pull requests as a triage surface

**PRs as a request surface: no.**
