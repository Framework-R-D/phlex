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

## Pull requests as a triage surface

**PRs as a request surface: no.**
