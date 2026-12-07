# Issue tracker: GitHub

Issues and specs live in `Framework-R-D/phlex`. Pass
`--repo Framework-R-D/phlex` to `gh issue` commands and use explicit
`repos/Framework-R-D/phlex/...` endpoints with `gh api`. Do not infer the
tracker from `origin`.

## Operations

- Read a ticket and its discussion: `gh issue view <number> --repo Framework-R-D/phlex --json number,title,body,state,labels,comments`.
- Find tickets: `gh issue list --repo Framework-R-D/phlex` with the relevant
  state and label filters.
- Publish a spec or ticket: `gh issue create --repo Framework-R-D/phlex`
  with its title and body. Use the [triage label mapping](triage-labels.md)
  when a skill calls for a workflow label.
- Link child tickets and blockers using GitHub sub-issues and native issue
  dependencies. If those features are unavailable, use `Part of #<parent>`
  and `Blocked by: #<number>` in the child body. A ticket is unblocked
  when all blockers are closed.
- Comment, label, or close tickets using `gh issue comment`,
  `gh issue edit`, or `gh issue close` with the explicit repo flag.
  Explain the disposition when closing a ticket.

## Pull requests as a triage surface

**PRs as a request surface: no.**
