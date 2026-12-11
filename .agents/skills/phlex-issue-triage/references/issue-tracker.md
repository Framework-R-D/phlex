# Issue tracker: GitHub

## Phlex tracker and labels

Use `Framework-R-D/phlex` as the default tracker. Follow the companion-repository obligations in [AGENTS.md](../../../../AGENTS.md#repository-layout-and-ecosystem) for design, examples, and packaging work. Use the [Phlex triage label mapping](triage-labels.md) for this tracker; use the target repository's labels for companion work.

## GitHub operations

Supply the actual `OWNER/REPO` and issue number. Pass the repo explicitly to `gh issue` and use explicit `repos/OWNER/REPO/...` endpoints with `gh api`; do not infer the tracker from `origin`. Get authorization before creating, commenting on, labeling, or closing an issue.

- Read a ticket and its discussion: `gh issue view NUMBER --repo OWNER/REPO --json number,title,body,state,labels,comments`.
- Find tickets: `gh issue list --repo OWNER/REPO` with the relevant
  state and label filters.
- Publish an authorized spec or ticket: complete the [filing preflight](#before-filing-an-issue), then use `gh issue create --repo OWNER/REPO` with its title and body.
- Link child tickets and blockers using GitHub sub-issues and native issue dependencies. If unavailable, write `Part of` and `Blocked by` with issue references in the child body. Use `OWNER/REPO#NUMBER` or a full issue URL for cross-repository links. Check the disposition of each blocker before declaring the issue unblocked.
- Comment, label, or close tickets using `gh issue comment`,
  `gh issue edit`, or `gh issue close` with the explicit repo flag.
  Explain the disposition when closing a ticket.

## Before filing an issue

Search open and closed issues in both the owning repository and the intended filing tracker if they differ, including when falling back to Phlex. For example, use `gh issue list --repo OWNER/REPO --state all --limit 100 --search "distinctive error or feature terms"` and inspect plausible matches with `gh issue view`. Do not create a duplicate merely because an issue is closed or uses different terminology.

A result that reaches `--limit` (30 by default) can omit matches even in a single state. Increase the limit or refine the search; if a combined search is capped or one state is underrepresented, search `--state open` and `--state closed` separately. Do not treat a failed or still-truncated search as evidence that no issue matches.

For a behavior report, identify the affected release or commit even if the reporter did not name it. Check the affected revision, relevant subsequent patches and release lines, and the owning repository's development branch (`main` for Phlex). Inspect the fix and release evidence rather than assuming a merged commit or closed issue means the fix shipped in every affected line. Record the versions or commits checked and distinguish confirmed fixes from unverified ones.

Choose a disposition based on the evidence:

- If an existing issue tracks the problem, add materially new evidence there when authorized instead of opening a duplicate.
- If an available release fixes the problem and is suitable for the task, report the fix and use that release when authorized. For example, if the problem affects `12.2` and a usable `12.2.1` contains the fix, do not refile it.
- If a supported line still needs the fix, propose a backport and link the original fix. For example, if the fix is only on `main` and the problem persists on the supported `12.2` line, say the fix has not shipped there. Use an existing issue if it can track the backport; otherwise propose a separate backport request, not a duplicate bug report.
- Create a new issue only when the completed checks show that no existing issue or usable fix covers the report. If a check is inconclusive, report what you could not verify instead of filing on that basis.

## Before opening a pull request

Search open and closed issues in the affected repositories, using the [search-limit guidance above](#before-filing-an-issue), and compare each plausible issue with the actual changes. Report failed or incomplete searches rather than claiming there are no related issues. Reference every issue the PR materially addresses, using repository-qualified references for companion-repository issues.

Use a closing keyword such as `Fixes #123` only when the PR targets the repository's default branch and merging it fully resolves that issue. Use a non-closing reference such as `Refs #123` for partial progress and state what remains. GitHub [ignores closing keywords on PRs targeting other branches](https://docs.github.com/en/issues/tracking-your-work-with-issues/using-issues/linking-a-pull-request-to-an-issue), so use non-closing references there too. For a release-branch backport, name the original fix and target line, for example: `Refs #123. Backports #456 to the 12.2 release line.`

## Pull requests as a triage surface

**PRs as a request surface: no.**
