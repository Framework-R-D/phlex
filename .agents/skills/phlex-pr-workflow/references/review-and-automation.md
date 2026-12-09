# Phlex Review and Automation

## Review Threads

1. Use `gh api --paginate` with the PR's `pulls/NUMBER/comments` (inline comments), `issues/NUMBER/comments` (discussion), and `pulls/NUMBER/reviews` (review states and overview comments) under `repos/Framework-R-D/phlex/`.
2. Query `pullRequest.reviewThreads` with `gh api graphql` for `isResolved`, `isOutdated`, and each thread's first comment `databaseId`. Paginate all threads and match the first comment ID to the REST comment `id`; use `in_reply_to_id` to associate replies. Outdated does not mean resolved: check revisions and look for the same issue in moved or rewritten content. Group findings by file or topic before editing.
3. After an authorized push, reply in each addressed thread only if authorized to post. Explain the change and why it addresses the finding; leave resolution to the reviewer. If proposing an alternative to a requested change, explain the reasoning before pushing it.

## Bot Commands

Current command definitions are in [the GitHub workflows](../../../../.github/workflows). Posting a command requires `OWNER`, `COLLABORATOR`, or `MEMBER` association and authorization for the resulting actions. Fix workflows can push to the PR branch and require `WORKFLOW_PAT` on forks. Check workflows do not push fixes but can post results to GitHub.

| Comment | Effect |
| --- | --- |
| `@phlexbot format` | Runs formatters in parallel; each can push a commit. The workflow combines results, not commits. |
| `@phlexbot clang-fix`, `cmake-fix`, `python-fix`, `markdown-fix`, `jsonnet-fix`, `yaml-fix`, `header-guards-fix` | Runs the named single-domain formatter, which can push fixes. |
| `@phlexbot tidy-fix` or `@phlexbot tidy-fix modernize-use-nullptr,readability-identifier-naming` | Applies clang-tidy fixes and can push. The comma-separated list of checks is optional; do not enclose it in brackets. |
| `@phlexbot tidy-check` | Runs clang-tidy and can post results without pushing fixes. |
| `@phlexbot build`, `@phlexbot coverage` | Triggers the named workflow. |

When authorized to let a formatter update the branch, keep its changes separate from logic changes. Do not use a bot to bypass authorization or required checks.

## Local Actions

Read [.actrc](../../../../.actrc) for host and devcontainer requirements; leave it intact. Exclude generated checkouts such as `phlex-src/` from lint inputs. Remove only verified artifacts of the current run, not pre-existing checkouts or paths.
