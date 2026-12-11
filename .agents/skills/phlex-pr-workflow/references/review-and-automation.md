# Phlex Review and Automation

## PR Status and Checks

Use `gh pr view NUMBER --repo OWNER/REPO` for PR status and `gh pr checks NUMBER --repo OWNER/REPO` for check results. Use the repository hosting the PR, not the contributor's fork. Do not fetch review comments for a status-only check.

## Review Threads

Supply the actual `OWNER/REPO` and PR `NUMBER`. Use the same repository and PR number for every source.

1. For routine triage, fetch a small page from the relevant endpoints, using `?per_page=5&page=1` without `--paginate`: `repos/OWNER/REPO/pulls/NUMBER/comments` (inline comments), `repos/OWNER/REPO/issues/NUMBER/comments` (discussion), or `repos/OWNER/REPO/pulls/NUMBER/reviews` (review states and overviews). For example, append `--jq '.[] | {id, html_url, excerpt: ((.body // "")[:400])}'` to preview bodies without diff hunks. This is a sample, not a complete or necessarily latest view. Fetch the full item and relevant replies before acting on an excerpt. For a complete review, paginate each source separately with `gh api --paginate`; identify any source you could not collect rather than reporting no findings from it.
2. Use the [paginated thread query](#paginated-thread-query) for `isResolved`, `isOutdated`, and each thread's first comment ID. Match `firstCommentId` (`fullDatabaseId` in GraphQL) to the REST comment `id` as strings; use `in_reply_to_id` to associate replies. A thread missing from a sample may be on another page. In a complete collection, report unmatched threads instead of treating them as resolved or absent. Outdated does not mean resolved: check revisions and look for the same issue in moved or rewritten content. Group findings by file or topic before editing.
3. After an authorized push, reply in each addressed thread only if authorized to post. Explain the change and why it addresses the finding; leave resolution to the reviewer. If proposing an alternative to a requested change, explain the reasoning before pushing it. This procedure covers part of [the shared review-workflow follow-up](https://github.com/Framework-R-D/phlex-design/issues/90).

### Paginated thread query

Replace `OWNER`, `REPO`, and `NUMBER` with the PR's actual owner, repository, and number, not the contributor's fork. Run this read-only example in Bash with `gh` authenticated and `jq` installed. Keep `$endCursor` and `pageInfo` in the query: the [GitHub CLI](https://cli.github.com/manual/gh_api) uses them to fetch the remaining pages.

```bash
(
  set -o pipefail
  owner=OWNER
  repo=REPO
  pr=NUMBER
  gh api graphql --paginate --slurp \
    -f owner="$owner" -f repo="$repo" -F number="$pr" -f query='
      query($owner: String!, $repo: String!, $number: Int!, $endCursor: String) {
        repository(owner: $owner, name: $repo) {
          pullRequest(number: $number) {
            headRefOid
            reviewThreads(first: 50, after: $endCursor) {
              totalCount
              pageInfo { hasNextPage endCursor }
              nodes {
                isResolved
                isOutdated
                comments(first: 1) { nodes { fullDatabaseId } }
              }
            }
          }
        }
      }' |
    jq -e '
      if length == 0 or any(.[]; ((.errors // []) | length) > 0
        or .data.repository.pullRequest.reviewThreads == null)
      then error("Could not read PR review threads") else . end
      | map(.data.repository.pullRequest) as $prs
      | ($prs | map(.reviewThreads)) as $pages
      | [$pages[].nodes[] | {isResolved, isOutdated,
          firstCommentId: .comments.nodes[0].fullDatabaseId}] as $threads
      | ($threads | length) as $count
      | if $pages[-1].pageInfo.hasNextPage != false
          or any($pages[]; .totalCount != $count)
          or any($threads[]; .firstCommentId == null)
          or ($threads | map(.firstCommentId) | unique | length) != $count
          or ($prs | map(.headRefOid) | unique | length) != 1
        then error("Incomplete or changing PR review data")
        else {headRefOid: $prs[0].headRefOid, totalCount: $count, threads: $threads}
        end'
)
```

Use the result only if the command succeeds and the reported head matches the revision you intend to review. On failure, report incomplete data rather than saying there are no threads. A successful zero-thread result still requires checking discussion and review overviews separately.

### Authorized inline reply

Use the first inline comment's REST ID from the verified thread, not a review overview ID or a reply ID. Replace all placeholders, including the reply text, then run only with authorization to post to that thread:

```bash
gh api --method POST 'repos/OWNER/REPO/pulls/NUMBER/comments/COMMENT_ID/replies' \
  -f body='Describe the change, commit, and verification.' --jq '.html_url'
```

This posts a reply without resolving the thread. For a review overview or PR conversation comment, link to it from a PR conversation reply instead; neither is an inline thread.

## Phlex Automation

### Bot Commands

Current command definitions are in [the GitHub workflows](../../../../.github/workflows). The workflows act only on commands from users with `OWNER`, `COLLABORATOR`, or `MEMBER` association. Get authorization before posting. Fix workflows use `WORKFLOW_PAT` for both same-repo and fork runs. Check workflows do not push fixes but can post results to GitHub.

When a formatter produces changes, its fix action uploads a patch instead of pushing if the fork does not allow maintainer edits. Eligible pushes use bounded retries with rebase; a conflict or failed push can still prevent the fix from reaching the PR branch. Check the run result rather than assuming the comment produced a commit. The workflows dispatch deterministic jobs; the skill guides the caller, not the workflow.

| Comment | Effect |
| --- | --- |
| `@phlexbot format` | Runs formatters in parallel; each can push a commit. The workflow combines results, not commits. |
| `@phlexbot clang-fix`, `@phlexbot cmake-fix`, `@phlexbot python-fix`, `@phlexbot markdown-fix`, `@phlexbot jsonnet-fix`, `@phlexbot yaml-fix`, `@phlexbot header-guards-fix` | Runs the named single-domain formatter, which can push fixes. |
| `@phlexbot tidy-fix` or `@phlexbot tidy-fix modernize-use-nullptr,readability-identifier-naming` | Applies clang-tidy fixes and can push. The comma-separated list of checks is optional; do not enclose it in brackets. |
| `@phlexbot tidy-check` | Runs clang-tidy and can post results without pushing fixes. |
| `@phlexbot build`, `@phlexbot coverage` | Triggers the named workflow. |

When authorized to let a formatter update the branch, keep its changes separate from logic changes. Do not use a bot to bypass authorization or required checks.

### Local Actions

Keep the runner configuration in [.actrc](../../../../.actrc) intact. Check container-engine availability first. On macOS, the [devcontainer socket opt-in](../../../../.devcontainer/README.md#optional-nested-podman) requires a rebuild and reduces isolation; do not enable it or supply write credentials as a routine fallback. Report an unavailable engine and verify that the intended job ran: an event-gated skip is not a pass.

Exclude generated checkouts such as `phlex-src/` from lint inputs. Remove only verified artifacts of the current run, not pre-existing checkouts or paths.
