# Releasing the reusable action chain into Phlex

This is a human-run release workflow, not an unattended release driver. Its endpoint is a reviewed-ready PR against `Framework-R-D/phlex` containing the released action pins and any required changes to their usage. Publishing an action is not the same as finishing the chain: its dependent actions must incorporate the release, publish their own versions, and reach Phlex in dependency order.

## Safety rules and completion criteria

- Release only reviewed, merged commits with successful CI. Each action has its own `RELEASES.md`; follow its interface and validation requirements as well as this cross-repository workflow.
- Use full **commit** SHAs with matching `# vN` comments. An annotated tag object's SHA is not an action pin. Tags are integer versions (`v1`, `v2`, …), not moving major aliases: every published update gets the next integer.
- Never move, delete, or force-push a published tag to repair a release. Correct it in a new version and propagate that version instead.
- Use PRs for changelogs, action dependency updates, README updates, and Phlex workflows. The publication helper pushes only a tag; it does not switch branches, pull, commit files, push `main`, create PRs, approve, or merge anything.
- Do not batch-approve Dependabot PRs as a substitute for reviewing release notes, changed code, interfaces, permissions, or CI. Reuse a suitable Dependabot PR when practical, but check its actual commit pins and usage.
- Stop at any failing command or gate. Do not release a dependent until all of its selected dependency releases are verified. Actions within one tier can be prepared independently; do not skip the merge/CI gate between tiers.

The chain is complete when every selected action has a documented, verified release, every selected downstream action is released with the intended dependency pins and compatible usage, and the Phlex PR contains the final direct pins, usage migration details, release links, and validation evidence. Merging that final PR is a separate human decision.

## Tools and local layout

Use Bash, Python **3.12**, Git, authenticated `gh`, and each repository's lint/test tools. The release helpers themselves use the Python standard library only. `gh` must support `api --slurp` and release JSON output. Authenticate for the upstream repositories; tag pushes and release creation require write access. Unexpected authentication or signing-token prompts are failures to investigate, not prompts to bypass.

The usual checkout layout is:

```text
workspace/
  actions/
    get-pr-info/                 # Framework-R-D/action-get-pr-info
    prepare-check-outputs/
    ...
  phlex/                        # Framework-R-D/phlex
    scripts/release/
```

Commands below share these variables. Run them in a dedicated Bash session; `set -euo pipefail` makes a failed command stop that session rather than continue a partial release. Reestablish the variables when resuming. Replace the workspace path and select the correct push remote for each repository after inspecting `git remote -v`.

```bash
bash
set -euo pipefail
WORKSPACE=/absolute/path/to/workspace
PHLEX="$WORKSPACE/phlex"
ACTIONS="$WORKSPACE/actions"
TOOLS="$PHLEX/scripts/release"
REMOTE=upstream
RUN_DIR=$(mktemp -d "${TMPDIR:-/var/tmp}/phlex-action-releases.XXXXXXXX")
printf 'Keep the release record at: %s\n' "$RUN_DIR"
python3.12 --version
gh auth status --hostname github.com
git -C "$PHLEX" remote -v
```

Keep `$RUN_DIR` until the final PR is complete; copy its release ledger and migration/validation notes into the PR or another durable record before temporary-directory cleanup. Record its absolute path, workspace, chosen roots, and remotes in your working notes. The helpers do not maintain hidden orchestration state.

### Helper interfaces

| Command | Purpose | Side effects |
| --- | --- | --- |
| `bash "$TOOLS/detect-action-tiers.sh" --actions-dir "$ACTIONS" --phlex-dir "$PHLEX"` | Derive tiers, report all changed files since numeric tags, stale dependency pins, dirty trees, and direct Phlex consumers | Local reads only; no fetch |
| Add `--changed get-pr-info` (repeatable) | Restrict the report to named roots and their transitive dependents | Roots are human-selected, not automatic release decisions |
| Add `--json` | Emit the same inventory as structured data | No colors or table parsing needed |
| `python3.12 "$TOOLS/action_release.py" notes REPO vN` | Extract exactly one dated changelog section, even if sections are unsorted | Writes only to stdout |
| `python3.12 "$TOOLS/action_release.py" pins --action-repo SOURCE --target-repo TARGET --version vN --remote "$REMOTE"` | Preview every matching tracked YAML/Markdown `uses:` pin | No writes by default; `--write` edits files, `--check` fails if edits remain |
| `python3.12 "$TOOLS/action_release.py" verify-pins REPO` | Check all internal tracked YAML pins against stable releases and dereferenced tag commits | Read-only GitHub verification; fails on unreleased or mislabeled pins |
| `bash "$TOOLS/execute-action-release.sh" REPO vN --remote "$REMOTE" --notes-file NOTES --summary SUMMARY` | Preflight one explicit release version | Reads local Git and live upstream GitHub metadata |
| Add `--publish` | Publish the reviewed version and verify it | Creates/pushes an annotated tag if missing, creates a GitHub Release if missing |

Pin updates preserve quoted references, action subpaths, and explanatory text after `# vN`. They do not guess how to migrate inputs, outputs, scripts, permissions, secrets, or behavior. They scan tracked `.yaml`, `.yml`, and `.md` files, skip symlinks, and recognize single-line `uses: Framework-R-D/action-NAME@REF` references; manually inspect dynamic references, embedded shell strings, other file types, or YAML constructs outside that form. Publication validates internal runtime references in tracked root and nested action manifests against live stable GitHub Releases and dereferenced tag commits. CI-workflow dependencies are not runtime edges in the action graph.

## 1. Synchronize and inventory

First inspect dirty trees, open PRs, and remotes. Do not discard or stash someone else's changes. Fetch from the canonical upstream remote, not an implicitly selected fork. This example assumes every action has an `upstream` remote and local `main`; adapt deliberately if a checkout differs.

```bash
for repo in "$ACTIONS"/*; do
  [ -f "$repo/action.yaml" ] || [ -f "$repo/action.yml" ] || continue
  git -C "$repo" status --short
  git -C "$repo" remote -v
  test -z "$(git -C "$repo" status --porcelain)"
  git -C "$repo" fetch "$REMOTE" main --tags
  git -C "$repo" switch main
  git -C "$repo" merge --ff-only "$REMOTE/main"
done
bash "$TOOLS/detect-action-tiers.sh" \
  --actions-dir "$ACTIONS" --phlex-dir "$PHLEX" | tee "$RUN_DIR/inventory.txt"
```

The detector fails on missing internal dependency checkouts and cycles rather than silently assigning an incomplete order. Its tags and diffs are a local snapshot: fetch before relying on them. It considers all tracked changes, not just `action.yaml`, so Python/shell implementation changes are not missed. Review the diff rather than treating any commit after a tag as requiring a release: the post-release README pin commit and documentation-only or CI-only changes do not automatically require another action version.

Choose roots for actual runtime/interface changes, initial releases, or intentionally stale pins. Save a scoped report if desired:

```bash
bash "$TOOLS/detect-action-tiers.sh" --actions-dir "$ACTIONS" --phlex-dir "$PHLEX" \
  --changed get-pr-info --changed generate-build-matrix \
  --json > "$RUN_DIR/selected.json"
```

The graph currently has these tiers; the generated report, not this illustration or an old `AGENTS.md` list, decides the order when dependencies change:

| Tier | Actions |
| --- | --- |
| 1 (no internal runtime dependencies) | `build-cmake`, `collect-format-results`, `complete-pr-comment`, `configure-cmake`, `detect-act-env`, `detect-relevant-changes`, `generate-build-matrix`, `get-pr-info`, `handle-fix-commit`, `post-clang-tidy-results`, `setup-build-env` |
| 2 | `prepare-check-outputs`, `prepare-fix-outputs`, `run-change-detection` |
| 3 | `workflow-setup` |

For example, changing `get-pr-info` reaches both `prepare-*-outputs` actions and then `workflow-setup`. Changing `generate-build-matrix` currently reaches Phlex directly, without requiring any tier-2 release. `run-change-detection` is both a dependency of `workflow-setup` and a direct Phlex consumer pin: both routes need attention.

## 2. Make the release and migration ledger

Keep one row per selected action in a working Markdown table, recording the decision to release or skip and why. Only add a row to `$RUN_DIR/releases.tsv` after publication is verified. Its four tab-separated fields are local action directory name, version, dereferenced commit SHA, and release URL; no header is used because step 6 reads it directly.

| Action / tier | Previous → intended version | Reason / PR | Dependency pins | Interface migration / consumers | Release SHA / URL | README PR | Status |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `get-pr-info` / 1 | actual versions | user-visible changes | none | inputs/outputs/permissions review | after publication | after publication | prepare / merged / published / propagated |

For each action, read the code diff and previous release notes, not merely commit titles. Record added/removed/renamed inputs and outputs, default changes, shell/Python assumptions, permissions, token/secret requirements, event payload assumptions, and output consumers (`steps.ID.outputs.*` or job outputs). Decide explicitly whether each change requires consumer edits. Integer version increments do **not** by themselves mean there is an interface break.

Collect each dependent's pending changes and all selected lower-tier pin updates into **one** intended release where possible. Avoid publishing a dependent once per dependency: finish its lower-tier inputs before assigning and documenting its final version.

## 3. Prepare and merge one action's release content

Repeat sections 3–5 in dependency-first order. Work on just one action's selected version at a time, with all of that action's selected prerequisites already published. Start a PR branch from upstream `main`, or reuse an existing reviewed branch/Dependabot PR; do not create a competing update PR blindly.

```bash
NAME=prepare-check-outputs             # replace for this action
ACTION_REPO="$ACTIONS/$NAME"
FULL_NAME="Framework-R-D/action-$NAME"
VERSION=v2                             # replace using the numeric tag inventory
PUSH_REMOTE=greenc-FNAL                 # replace using this checkout's remotes
git -C "$ACTION_REPO" fetch "$REMOTE" main --tags
git -C "$ACTION_REPO" status --short
test -z "$(git -C "$ACTION_REPO" status --porcelain)"
gh pr list --repo "github.com/$FULL_NAME" --state open --json number,title,headRefName,url
git -C "$ACTION_REPO" switch --no-track -c "release/$NAME-$VERSION" "$REMOTE/main"
```

For a dependent action, apply each selected prerequisite release first. Specify its actual published version; the example below is illustrative. Preview, inspect, then write:

```bash
python3.12 "$TOOLS/action_release.py" pins \
  --action-repo "$ACTIONS/get-pr-info" --target-repo "$ACTION_REPO" \
  --version v3 --remote "$REMOTE"
python3.12 "$TOOLS/action_release.py" pins \
  --action-repo "$ACTIONS/get-pr-info" --target-repo "$ACTION_REPO" \
  --version v3 --remote "$REMOTE" --write
```

Review **all** invocations of each changed dependency, including nested composite actions. Apply the recorded usage migrations, adjust the dependent action's own public interface/docs if needed, and test the affected paths. A pin updater can update a reference but cannot establish behavioral compatibility.

Add a real dated section to `CHANGELOG.md` before tagging. Use the action's existing convention and link the relevant PRs; include dependency version changes and any migration instructions or explicit absence of breaking changes. The helper requires a unique exact version section, a dated heading, a nonempty body, and no unfilled placeholders.

```markdown
## v2 --- 2026-10-28

### What's Changed

- Describe the actual change and link its reviewed PR.
- Identify dependency releases incorporated by this action.

### Breaking Changes

- Document required consumer changes, or omit this subsection when there are none.
```

Review `git status`, `git diff`, and `git log --oneline -10` before committing. Run the repository's configured hooks and focused tests; Python actions need their Python checks as well as action/YAML checks. `actionlint` checks workflow files, **not** composite `action.yaml`; do not describe it as full composite-action validation. Review the CodeQL `actions` checks and composite behavior separately.

```bash
(
  cd "$ACTION_REPO"
  git status --short
  git diff
  git log --oneline -10
  PREKCOMMAND=$(command -v prek || command -v pre-commit || echo "")
  test -n "$PREKCOMMAND"
  "$PREKCOMMAND" run --all-files
  # Stage only intended files, including any implementation/usage changes.
  git add CHANGELOG.md README.md action.yaml
  git commit -m "chore: prepare $VERSION release"
  git push --set-upstream "$PUSH_REMOTE" HEAD
  gh pr create --repo "github.com/$FULL_NAME" --base main \
    --title "Prepare $VERSION release" --body-file "$RUN_DIR/$NAME-pr.md"
)
```

Write `$RUN_DIR/$NAME-pr.md` first with the change summary, dependency versions, migrations, and validation evidence. Adapt staged paths for `action.yml` or implementation/test edits. Human gate: review and merge that PR only after required CI and interface review succeed. Record its URL and merged commit; do not publish the unmerged branch.

## 4. Review release notes, preflight, and publish

After the preparation PR merges, synchronize the clean release checkout explicitly. Derive notes from the committed changelog, then add a meaningful summary and accurate comparison/PR links. The release body must retain the complete changelog section so release notes and Dependabot's changelog agree.

```bash
git -C "$ACTION_REPO" fetch "$REMOTE" main --tags
git -C "$ACTION_REPO" switch main
git -C "$ACTION_REPO" merge --ff-only "$REMOTE/main"
NOTES="$RUN_DIR/$NAME-$VERSION-notes.md"
python3.12 "$TOOLS/action_release.py" notes "$ACTION_REPO" "$VERSION" > "$NOTES"
```

Optionally obtain GitHub-generated notes as additional source material via `gh api --hostname github.com --method POST "repos/$FULL_NAME/releases/generate-notes" -f tag_name="$VERSION" -f target_commitish="$(git -C "$ACTION_REPO" rev-parse HEAD)"` (specify `previous_tag_name` when appropriate). This generates text without creating a release. Review its categories against `.github/release.yaml`; do not blindly overwrite the curated changelog body. Use a unique notes path for each version, not a shared `/tmp/release-notes.md`.

Set the summary and run the preflight first. This command is read-only but checks live upstream metadata:

```bash
SUMMARY='Describe why this release exists'       # replace with a meaningful summary
bash "$TOOLS/execute-action-release.sh" "$ACTION_REPO" "$VERSION" \
  --remote "$REMOTE" --notes-file "$NOTES" --summary "$SUMMARY"
```

It requires a completely clean checkout at the current upstream `main` SHA, consistent local/remote integer tags, the next version (or the latest version for safe resumption), reviewed notes containing the committed changelog section, successful nonempty CI check runs with no pending/failing checks or statuses, and internal runtime SHA/version pairs identifying stable published dependency releases. The target GitHub repository comes from the explicitly validated upstream fetch **and push** URLs. It does not infer a version from README pin state or select a repository through `gh`'s fork defaults.

Human gate: inspect the exact commit, action interface, lower-tier release records, release notes, and actual required CI coverage. Successful check-run evidence is not proof that every needed behavioral test exists; the helper allows neutral/skipped conclusions only alongside at least one successful run. A required job skipped unintentionally remains a reason to stop. On approval, run the explicit publication command:

```bash
bash "$TOOLS/execute-action-release.sh" "$ACTION_REPO" "$VERSION" \
  --remote "$REMOTE" --notes-file "$NOTES" --summary "$SUMMARY" --publish \
  | tee "$RUN_DIR/$NAME-$VERSION-publication.txt"
gh release view "$VERSION" --repo "github.com/$FULL_NAME"
SHA=$(git -C "$ACTION_REPO" rev-parse "refs/tags/$VERSION^{commit}")
URL=$(gh release view "$VERSION" --repo "github.com/$FULL_NAME" --json url --jq .url)
printf '%s\t%s\t%s\t%s\n' "$NAME" "$VERSION" "$SHA" "$URL" >> "$RUN_DIR/releases.tsv"
```

The helper verifies tag name, published/non-prerelease state, and release body after creation and prints the commit SHA/release URL. Add exactly one ledger row per action/version. Do not propagate pins if publication verification failed.

Publication and verification commands explicitly target `github.com`, even if `GH_HOST` names a different host. The tag push disables `push.followTags` so it cannot implicitly publish additional reachable tags. During a retry, dependency validation reads the selected tag commit's immutable manifests, not a newer working-tree version that might have corrected an invalid old pin.

## 5. Finish action documentation and move to dependents

Once the immutable tag exists, update its own README usage examples to the tag's dereferenced commit SHA. This **post-tag documentation PR** is separate because its new commit cannot be the SHA of the already-published tag.

```bash
git -C "$ACTION_REPO" switch --no-track -c "docs/$NAME-$VERSION-pin" "$REMOTE/main"
python3.12 "$TOOLS/action_release.py" pins \
  --action-repo "$ACTION_REPO" --target-repo "$ACTION_REPO" \
  --version "$VERSION" --remote "$REMOTE"
python3.12 "$TOOLS/action_release.py" pins \
  --action-repo "$ACTION_REPO" --target-repo "$ACTION_REPO" \
  --version "$VERSION" --remote "$REMOTE" --write
```

Review the generated diff, run Markdown/YAML hooks, stage only intended docs changes, commit, push to the chosen fork remote, and open a docs PR using the review/push procedure from section 3. If the preview reports zero files, inspect the README manually: an absent or unsupported example is not proof that documentation is current. Record the docs PR and its merge. This doc-only commit must not trigger another release cycle.

For every direct dependent listed by the detector, use the published SHA/version pair from the ledger in section 3. Include its usage migration and changelog update in the dependent's preparation PR. Finish **all** selected lower-tier releases before publishing the dependent. Re-run the detector after dependent merges/releases to catch stale pins and changed edges. Repeat until the scoped closure has no selected action awaiting release or propagation. Record explicit skips rather than leaving ambiguous missing ledger entries.

Action repositories also consume `workflow-setup` and `run-change-detection` in their own CI workflows. These are control-plane dependencies, not runtime graph edges; mixing them into the release DAG would introduce apparent cycles. Keep existing verified CI-helper releases while building the runtime chain. Once the new top-level helpers are published, use the same ledger/pin updater and usage-review procedure to prepare CI-only update PRs in those repositories, then validate their workflows. Record completed or deliberately deferred CI updates in the ledger; CI-only pin updates do not by themselves require another action release.

## 6. Prepare the Phlex workflow-update PR

Only after the selected action chain is verified, start a clean Phlex branch from canonical `main`. The worktree running this runbook may already have unrelated development in progress; use a separate checkout/worktree or stop and resolve that condition rather than discarding work.

```bash
test -z "$(git -C "$PHLEX" status --porcelain)"
git -C "$PHLEX" fetch "$REMOTE" main
git -C "$PHLEX" switch --no-track -c "ci/update-released-actions" "$REMOTE/main"
test -s "$RUN_DIR/releases.tsv"
while IFS=$'\t' read -r name version sha url; do
  test "$(git -C "$ACTIONS/$name" rev-parse "refs/tags/$version^{commit}")" = "$sha"
  python3.12 "$TOOLS/action_release.py" pins \
    --action-repo "$ACTIONS/$name" --target-repo "$PHLEX" \
    --version "$version" --remote "$REMOTE"
done < "$RUN_DIR/releases.tsv"
```

Review the previews, then repeat the loop with `--write` added to the pin command. Updating Phlex includes every direct call to a released action, not just the top-level `workflow-setup` pin. In particular, check build/coverage/tidy workflows, CodeQL's direct `run-change-detection` calls, and fix/comment workflows. Pins for actions used only transitively will correctly produce zero direct Phlex edits; record that their released parent incorporates them.

Apply the ledger's usage migrations to **every** affected invocation and output consumer. Review `with:`, `env:`, step IDs, job outputs, expression types/defaults, event guards, `permissions:`, passed tokens/secrets, checkout assumptions, and failure/reporting behavior. Keep unrelated third-party updates out of this PR. If a migration requires coordinated changes across several actions, verify that the released parent exposes the intended interface before changing Phlex.

Stage every intended new or modified workflow and any other migration files before the final pin gates: the helpers inspect tracked files, so an unstaged new workflow would otherwise be omitted. Run the ledger loop once more with `--check` (not `--write`) to require that no recorded release pin changes remain. Review the full diff from upstream `main`, including usage-only changes the pin updater cannot validate. Run local hooks and focused workflow/action tests appropriate to the changes:

```bash
(
  cd "$PHLEX"
  git status --short
  git add .github/workflows
  git diff "$REMOTE/main" -- .github
  git diff --cached
  git log --oneline -10
  PREKCOMMAND=$(command -v prek || command -v pre-commit || echo "")
  test -n "$PREKCOMMAND"
  "$PREKCOMMAND" run --all-files
  actionlint
  python3.12 "$TOOLS/action_release.py" verify-pins "$PHLEX"
)
```

Use the repository's configured `act` environment for relevant dry-run/smoke checks when supported, without overwriting `.actrc`. Syntax lint does not establish composite compatibility, token availability, or event-specific runtime behavior. Plan live CI coverage for the PR without triggering privileged fix/comment workflows unintentionally; do not weaken permissions or branch protection just to obtain a green run.

Create `$RUN_DIR/phlex-pr.md` with:

- The reason for the chain, release/preparation/docs PR links, and a table of old/new versions plus full commit SHAs.
- Which actions are direct workflow dependencies and which are carried transitively by released parents.
- Required usage migrations, explicitly stating when none are needed and why.
- Local validation results and the affected workflows/event paths to be exercised in CI.
- Known limitations, follow-up work, and any intentionally deferred or superseded Dependabot PRs.

Inspect remotes, branch tracking, status, staged diff, and all branch commits before pushing. Stage only the intended workflow and usage changes; adjust paths if migrations also touch scripts/docs. Run hooks again immediately before the push if edits were made after validation.

```bash
(
  cd "$PHLEX"
  git remote -v
  git status --short
  git diff "$REMOTE/main"
  git add .github/workflows
  while IFS=$'\t' read -r name version sha url; do
    test "$(git -C "$ACTIONS/$name" rev-parse "refs/tags/$version^{commit}")" = "$sha"
    python3.12 "$TOOLS/action_release.py" pins \
      --action-repo "$ACTIONS/$name" --target-repo "$PHLEX" \
      --version "$version" --remote "$REMOTE" --check
  done < "$RUN_DIR/releases.tsv"
  python3.12 "$TOOLS/action_release.py" verify-pins "$PHLEX"
  git diff --cached
  git commit -m "ci: update released reusable actions"
  PREKCOMMAND=$(command -v prek || command -v pre-commit || echo "")
  test -n "$PREKCOMMAND"
  "$PREKCOMMAND" run --all-files
  git push --set-upstream "$PUSH_REMOTE" HEAD
  gh pr create --repo github.com/Framework-R-D/phlex --base main \
    --title "Update released reusable actions" --body-file "$RUN_DIR/phlex-pr.md"
)
```

Use Phlex's own `$PUSH_REMOTE`, not a stale choice from an action checkout. Record the final PR URL, watch its checks, and resolve any failed compatibility path before requesting merge. Mark the ledger complete only when the prepared PR accurately carries the selected chain and its validation evidence. Close or supersede duplicate dependency PRs only after verifying their updates are included.

## Recovery and resumption

| Stopping point | Safe next action |
| --- | --- |
| Preparation PR not merged or CI pending | Resume review/CI; do not tag or proceed to a dependent |
| Local annotated tag created but push failed | Re-run the same preflight/version/notes; it accepts only that local target tag at upstream `main`, then `--publish` pushes the missing tag |
| Tag pushed but release creation failed | Fetch tags, re-run the same preflight/version/notes, then `--publish`; it creates only the missing release |
| Existing tag differs from the remote or notes differ from the tagged changelog | Stop and investigate; do not force or retag |
| Existing release body/state differs from the reviewed notes | Reconcile deliberately with a reviewed release-note edit if documentation alone is wrong; otherwise publish a new action version. The helper never silently overwrites a release |
| Release verified, README PR pending | Finish that docs PR; do not allocate a new version just to pin the README |
| Dependent PR pending | Resume at that dependent; reuse recorded lower-tier releases rather than republishing them |
| Upstream main advanced during a pause | Fetch and review the new commits. Re-run preflight on the intended version; do not publish an unreviewed new tip |
| Permission denial or signing-token failure | Stop, record the failed command/target, and resolve the authorization/configuration issue through the normal human process |

Resumption is based on the explicit ledger, upstream tags/releases, merged PRs, and their commit SHAs—not “README looks current” or the last line of a shell log. Keep the curated notes unchanged during retry. The helpers have no automatic sleep/retry/merge loop and never route around authentication failures.

## Maintaining these helpers

The two existing shell entry points are thin Python 3.12 launchers. The detector no longer needs Bash associative arrays (so the wrapper works with macOS's system Bash), version-sort utilities, sourced status files, or shared temporary filenames. The publisher no longer uses GNU-specific `sed -i`, an implicit GitHub repository, or direct README commits to `main`. Its explicit version and `--publish` gate intentionally replace the old “directory only means publish” behavior. Workspace-level older copies such as `01-detect-tier1.sh` and `02-execute-release.sh` are not part of this maintained workflow; do not use them to execute this chain.

Run the offline regression tests and shell checks without GitHub credentials:

```bash
cd "$PHLEX"
PYTHONPATH=scripts python3.12 -B -m unittest discover \
  -s scripts/test -p test_action_release.py -v
shellcheck scripts/release/detect-action-tiers.sh scripts/release/execute-action-release.sh
markdownlint-cli2 scripts/release/README.md
```

The tests use invocation-unique local Git fixtures and mocked GitHub/tag-push responses. They do not publish real tags/releases or update real consumers. The project scripts test hook also discovers these tests under pytest.
