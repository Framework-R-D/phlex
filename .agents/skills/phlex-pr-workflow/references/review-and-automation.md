# Phlex Review and Automation

## Review Threads

1. Use `gh api --paginate` with the PR's `pulls/NUMBER/comments` (inline comments), `issues/NUMBER/comments` (discussion), and `pulls/NUMBER/reviews` (review states) under `repos/Framework-R-D/phlex/`. Check review and comment revisions. Group findings by file or topic before editing.
2. After an authorized push, reply in each addressed thread only if authorized to post. Explain the change and why it addresses the finding; leave resolution to the reviewer. If proposing an alternative to a requested change, explain the reasoning before pushing it.

## Bot Commands

Current command definitions are in [the GitHub workflows](../../../../.github/workflows). Posting a command requires `OWNER`, `COLLABORATOR`, or `MEMBER` association and authorization for the resulting actions. Fix workflows can push to the PR branch and require `WORKFLOW_PAT` on forks. Check workflows do not push fixes but can post results to GitHub.

| Comment | Effect |
| --- | --- |
| `@phlexbot format` | Runs formatters in parallel; each can push a commit. The workflow combines results, not commits. |
| `@phlexbot clang-fix`, `cmake-fix`, `python-fix`, `markdown-fix`, `jsonnet-fix`, `yaml-fix`, `header-guards-fix` | Runs the named single-domain formatter, which can push fixes. |
| `@phlexbot tidy-fix [check1,check2,...]` | Applies clang-tidy fixes, optionally scoped to named checks, and can push. |
| `@phlexbot tidy-check` | Runs clang-tidy and can post results without pushing fixes. |
| `@phlexbot build`, `@phlexbot coverage` | Triggers the named workflow. |

When authorized to let a formatter update the branch, keep its changes separate from logic changes. Do not use a bot to bypass authorization or required checks.

## Local Actions

Read [.actrc](../../../../.actrc) for host and devcontainer requirements; leave it intact. Exclude generated checkouts such as `phlex-src/` from lint inputs. Remove only verified artifacts of the current run, not pre-existing checkouts or paths.
