#!/usr/bin/env python3.12
"""Inspect reusable action release chains and perform explicitly requested updates."""

from __future__ import annotations

import argparse
import difflib
import json
import re
import subprocess
import sys
from pathlib import Path
from typing import Any

OWNER = "Framework-R-D"
VERSION = re.compile(r"v[1-9][0-9]*\Z")
USES = re.compile(
    r"^(?P<prefix>[ \t]*(?:-[ \t]*)?uses:[ \t]*['\"]?)"
    r"(?P<repo>Framework-R-D/action-[\w-]+)(?P<path>/[^@\s'\"]+)?"
    r"@(?P<ref>[^\s'\"]+)(?P<quote>['\"]?)"
    r"(?P<comment>[^\r\n]*)$",
    re.MULTILINE,
)
COMMENT_VERSION = re.compile(r"^\s*#\s*(v[1-9][0-9]*)(?:\s|$)")
SHA = re.compile(r"[0-9a-f]{40}\Z")


def run(*args: str, cwd: Path | None = None) -> str:
    """Run a checked command without interpreting its output as shell code.

    Returns:
        str: Standard output from the successful command.
    """
    result = subprocess.run(args, cwd=cwd, text=True, capture_output=True, check=False)
    if result.returncode:
        raise RuntimeError(f"{' '.join(args)} failed: {result.stderr.strip()}")
    return result.stdout.strip()


def git(repo: Path, *args: str) -> str:
    """Run Git in an explicitly selected repository.

    Returns:
        str: Standard output from the Git command.
    """
    return run("git", "-C", str(repo), *args)


def github_api(endpoint: str, *, paginate: bool = False) -> Any:
    """Read metadata from the validated GitHub host, independent of GH_HOST.

    Returns:
        Any: The decoded GitHub API response.
    """
    options = ("--paginate", "--slurp") if paginate else ()
    return json.loads(run("gh", "api", "--hostname", "github.com", *options, endpoint))


def repository(path: Path) -> Path:
    """Require the selected path to be the root of its own working tree.

    Returns:
        Path: The resolved repository root.
    """
    path = path.resolve(strict=True)
    if Path(git(path, "rev-parse", "--show-toplevel")).resolve() != path:
        raise RuntimeError(f"Not a repository root: {path}")
    return path


def tracked(repo: Path) -> list[Path]:
    """List tracked regular files, refusing symlinks that could escape a repository.

    Returns:
        list[Path]: Tracked regular files contained by the repository.
    """
    repo = repo.resolve()
    output = run("git", "-C", str(repo), "ls-files", "-z")
    paths = [repo / name for name in output.split("\0") if name]
    files = []
    for path in paths:
        if not path.is_file() or path.is_symlink():
            continue
        if not path.resolve().is_relative_to(repo):
            raise RuntimeError(f"Tracked path escapes the repository through a symlink: {path}")
        files.append(path)
    return files


def manifests(repo: Path) -> list[Path]:
    """Find root and nested composite action manifests, not CI workflow dependencies.

    Returns:
        list[Path]: Tracked composite action manifest paths.
    """
    return [path for path in tracked(repo) if path.name in {"action.yaml", "action.yml"}]


def references(path: Path) -> list[re.Match[str]]:
    """Read single-line internal uses references and reject unsupported spellings.

    Returns:
        list[re.Match[str]]: Parsed internal action references.
    """
    return reference_matches(path.read_text(encoding="utf-8"), path)


def reference_matches(text: str, path: Path) -> list[re.Match[str]]:
    """Parse references in working-tree or immutable Git-blob content.

    Returns:
        list[re.Match[str]]: Parsed internal action references.
    """
    matches = list(USES.finditer(text))
    expected = sum(
        bool(re.match(r"\s*(?:-\s*)?uses:\s*['\"]?Framework-R-D/action-", line))
        for line in text.splitlines()
    )
    if expected != len(matches):
        raise RuntimeError(f"Unsupported internal uses reference in {path}")
    return matches


def versions(repo: Path) -> list[str]:
    """Sort integer release tags numerically, excluding unrelated tags.

    Returns:
        list[str]: Valid release tags in ascending numeric order.
    """
    return sorted(
        (tag for tag in git(repo, "tag", "--list").splitlines() if VERSION.fullmatch(tag)),
        key=lambda tag: int(tag[1:]),
    )


def tag_commit(repo: Path, version: str) -> str:
    """Resolve an exact tag to its commit, never to an annotated tag object.

    Returns:
        str: The full commit SHA referenced by the tag.
    """
    if not VERSION.fullmatch(version):
        raise RuntimeError(f"Expected an integer release tag such as v3, not {version!r}")
    commit = git(repo, "rev-parse", "--verify", f"refs/tags/{version}^{{commit}}")
    if not SHA.fullmatch(commit):
        raise RuntimeError(f"Expected a full commit SHA for {version}")
    return commit


def changelog_section(text: str, version: str) -> str:
    """Extract a unique dated version section regardless of section ordering.

    Returns:
        str: The version's changelog body, terminated by a newline.
    """
    if not VERSION.fullmatch(version):
        raise RuntimeError(f"Invalid release version: {version}")
    headings = list(re.finditer(r"^##\s+([^\n]+)$", text, re.MULTILINE))
    found = [index for index, heading in enumerate(headings) if heading[1].split()[0] == version]
    if len(found) != 1:
        raise RuntimeError(f"CHANGELOG.md must contain exactly one {version} section")
    index = found[0]
    heading = headings[index]
    if not re.fullmatch(rf"{version} --- \d{{4}}-\d{{2}}-\d{{2}}", heading[1]):
        raise RuntimeError(f"Expected changelog heading: ## {version} --- YYYY-MM-DD")
    end = headings[index + 1].start() if index + 1 < len(headings) else len(text)
    section = text[heading.end() : end].strip()
    if not section or re.search(r"<[^>]+>|\b(?:TODO|TBD)\b", section):
        raise RuntimeError(f"Empty or placeholder changelog section for {version}")
    return section + "\n"


def graph(actions_dir: Path) -> tuple[dict[str, Path], dict[str, set[str]], dict[str, int]]:
    """Derive dependency-first tiers and fail on missing checkouts or cycles.

    Returns:
        tuple: Action repositories, their dependencies, and their release tiers.
    """
    if not actions_dir.is_dir():
        raise RuntimeError(f"Missing actions directory: {actions_dir}")
    repos = {
        path.name: repository(path)
        for path in sorted(actions_dir.iterdir())
        if path.is_dir() and any((path / name).is_file() for name in ("action.yaml", "action.yml"))
    }
    if not repos:
        raise RuntimeError(f"No action repositories found in {actions_dir}")
    deps = {
        name: {
            match["repo"].removeprefix(f"{OWNER}/action-")
            for path in manifests(repo)
            for match in references(path)
        }
        for name, repo in repos.items()
    }
    missing = set().union(*deps.values()) - repos.keys()
    if missing:
        raise RuntimeError(f"Missing dependency checkouts: {', '.join(sorted(missing))}")
    tiers: dict[str, int] = {}
    while len(tiers) < len(repos):
        ready = [name for name in repos if name not in tiers and deps[name] <= tiers.keys()]
        if not ready:
            raise RuntimeError(
                f"Dependency cycle among: {', '.join(sorted(repos.keys() - tiers.keys()))}"
            )
        for name in ready:
            tiers[name] = 1 + max((tiers[dep] for dep in deps[name]), default=0)
    return repos, deps, tiers


def inspect(args: argparse.Namespace) -> None:
    """Print local release status, dependency pins, and direct consumer locations."""
    repos, deps, tiers = graph(args.actions_dir.resolve())
    selected = set(args.changed)
    unknown = selected - repos.keys()
    if unknown:
        raise RuntimeError(f"Unknown actions: {', '.join(sorted(unknown))}")
    if selected:
        while True:
            expanded = selected | {name for name in repos if deps[name] & selected}
            if expanded == selected:
                break
            selected = expanded
    else:
        selected = set(repos)
    tags = {name: versions(repo) for name, repo in repos.items()}
    latest = {name: tags[name][-1] if tags[name] else None for name in repos}
    consumers: dict[str, list[str]] = {name: [] for name in repos}
    if args.phlex_dir:
        phlex = repository(args.phlex_dir)
        for path in tracked(phlex):
            if path.suffix not in {".yaml", ".yml"}:
                continue
            for match in references(path):
                name = match["repo"].removeprefix(f"{OWNER}/action-")
                if name in consumers:
                    line = path.read_text(encoding="utf-8")[: match.start()].count("\n") + 1
                    consumers[name].append(f"{path.relative_to(phlex)}:{line}")
    records: list[dict[str, Any]] = []
    for name in sorted(selected, key=lambda name: (tiers[name], name)):
        repo = repos[name]
        tag = latest[name]
        changed = (
            git(repo, "diff", "--name-only", f"refs/tags/{tag}", "HEAD").splitlines()
            if tag
            else []
        )
        warnings = []
        if tag:
            git(repo, "merge-base", "--is-ancestor", tag_commit(repo, tag), "HEAD")
        for path in manifests(repo):
            for match in references(path):
                dep = match["repo"].removeprefix(f"{OWNER}/action-")
                version = latest[dep]
                comment = COMMENT_VERSION.match(match["comment"])
                if not SHA.fullmatch(match["ref"]):
                    warnings.append(f"{dep}: not SHA-pinned")
                elif not comment:
                    warnings.append(f"{dep}: missing integer version comment")
                elif version and (
                    comment[1] != version or match["ref"] != tag_commit(repos[dep], version)
                ):
                    warnings.append(f"{dep}: pin differs from {version} commit")
        records.append(
            {
                "action": name,
                "tier": tiers[name],
                "latest": tag,
                "next": f"v{int(tag[1:]) + 1}" if tag else "v1",
                "changed_files": changed,
                "dirty": bool(git(repo, "status", "--porcelain")),
                "dependencies": sorted(deps[name]),
                "dependents": sorted(other for other in repos if name in deps[other]),
                "phlex_consumers": consumers[name],
                "warnings": warnings,
            }
        )
    if args.json:
        print(json.dumps(records, indent=2))
        return
    print("Local snapshot only: synchronize main and tags before making release decisions.")
    for record in records:
        print(
            f"\nTier {record['tier']}: {record['action']} "
            f"({record['latest'] or 'no tags'}; next {record['next']})"
        )
        changed_files = ", ".join(record["changed_files"]) or "none"
        print(f"  Changed files: {changed_files if record['latest'] else 'initial release'}")
        print(
            f"  Dirty: {record['dirty']}; dependents: {', '.join(record['dependents']) or 'none'}"
        )
        for warning in record["warnings"]:
            print(f"  WARNING: {warning}")
        for consumer in record["phlex_consumers"]:
            print(f"  Phlex: {consumer}")


def remote_name(repo: Path, remote: str) -> str:
    """Validate an explicit publication remote, including its push destination.

    Returns:
        str: The repository's validated GitHub owner/name.
    """
    urls = [
        *git(repo, "remote", "get-url", "--all", remote).splitlines(),
        *git(repo, "remote", "get-url", "--push", "--all", remote).splitlines(),
    ]
    names = []
    for url in urls:
        match = re.fullmatch(
            r"(?:https://github\.com/|git@github\.com:|ssh://git@github\.com/)"
            r"(Framework-R-D/action-[\w-]+?)(?:\.git)?/?",
            url,
        )
        if not match:
            raise RuntimeError(f"Not an upstream action GitHub remote: {url}")
        names.append(match[1])
    if len(set(names)) != 1:
        raise RuntimeError("Fetch and push remotes identify different repositories")
    return names[0]


def pins(args: argparse.Namespace) -> None:
    """Preview or update all tracked YAML and Markdown uses pins for one release."""
    source = repository(args.action_repo)
    target = repository(args.target_repo)
    full_name = remote_name(source, args.remote)
    commit = tag_commit(source, args.version)
    changes = []
    for path in tracked(target):
        if path.suffix not in {".yaml", ".yml", ".md"}:
            continue
        original = path.read_text(encoding="utf-8")
        references(path)

        def replace(match: re.Match[str], path: Path = path) -> str:
            if match["repo"] != full_name:
                return match[0]
            comment = match["comment"]
            version_comment = COMMENT_VERSION.match(comment)
            suffix = comment[version_comment.end(1) :] if version_comment else ""
            if comment.strip() and not version_comment:
                raise RuntimeError(f"Unrecognized version comment in {path}: {comment}")
            return (
                f"{match['prefix']}{full_name}{match['path'] or ''}@{commit}"
                f"{match['quote']} # {args.version}{suffix}"
            )

        updated = USES.sub(replace, original)
        if updated != original:
            updated = "\n".join(line.rstrip() for line in updated.splitlines()).rstrip() + "\n"
            changes.append((path, original, updated))
    for path, original, updated in changes:
        print(
            "".join(
                difflib.unified_diff(
                    original.splitlines(keepends=True),
                    updated.splitlines(keepends=True),
                    fromfile=str(path.relative_to(target)),
                    tofile=str(path.relative_to(target)),
                )
            ),
            end="",
        )
    if args.write:
        for path, _, updated in changes:
            path.write_text(updated, encoding="utf-8")
    print(
        f"{len(changes)} file(s) {'updated' if args.write else 'would change'}: "
        f"{full_name}@{commit} # {args.version}"
    )
    if args.check and changes:
        raise RuntimeError("Pins are not yet synchronized")


def check_ci(full_name: str, commit: str) -> None:
    """Require nonempty successful check-run evidence and no failed commit statuses."""
    pages = github_api(f"repos/{full_name}/commits/{commit}/check-runs", paginate=True)
    checks = [check for page in pages for check in page["check_runs"]]
    if not checks or not any(check["conclusion"] == "success" for check in checks):
        raise RuntimeError("No successful CI check runs found for the release commit")
    if any(
        check["status"] != "completed"
        or check["conclusion"] not in {"success", "neutral", "skipped"}
        for check in checks
    ):
        raise RuntimeError("CI check runs are pending or unsuccessful")
    statuses = github_api(f"repos/{full_name}/commits/{commit}/status")
    if statuses["total_count"] and statuses["state"] != "success":
        raise RuntimeError("Commit statuses are pending or unsuccessful")


def check_dependencies(
    repo: Path,
    *,
    workflows: bool = False,
    commit: str | None = None,
) -> int:
    """Verify stable release commits for runtime pins or all tracked YAML references.

    Returns:
        int: The number of distinct verified dependency pins.
    """
    seen = set()
    if commit:
        paths = []
        for entry in git(repo, "ls-tree", "-r", "-z", commit).split("\0"):
            if not entry:
                continue
            metadata, name = entry.split("\t", 1)
            if metadata.split()[0] in {"100644", "100755"}:
                path = repo / name
                if path.name in {"action.yaml", "action.yml"}:
                    paths.append(path)
    else:
        paths = (
            [path for path in tracked(repo) if path.suffix in {".yaml", ".yml"}]
            if workflows
            else manifests(repo)
        )
    for path in paths:
        matches = (
            reference_matches(git(repo, "show", f"{commit}:{path.relative_to(repo)}"), path)
            if commit
            else references(path)
        )
        for match in matches:
            comment = COMMENT_VERSION.match(match["comment"])
            if not SHA.fullmatch(match["ref"]) or not comment:
                raise RuntimeError(f"Internal dependency must have a full SHA and version: {path}")
            key = (match["repo"], comment[1], match["ref"])
            if key in seen:
                continue
            seen.add(key)
            full_name, version, dependency_commit = key
            info = github_api(f"repos/{full_name}/releases/tags/{version}")
            if info["draft"] or info["prerelease"]:
                raise RuntimeError(
                    f"Dependency release is not published and stable: {full_name} {version}"
                )
            obj = github_api(f"repos/{full_name}/git/ref/tags/{version}")["object"]
            for _ in range(10):
                if obj["type"] != "tag":
                    break
                obj = github_api(f"repos/{full_name}/git/tags/{obj['sha']}")["object"]
            if obj["type"] != "commit" or obj["sha"] != dependency_commit:
                raise RuntimeError(f"Dependency SHA/version mismatch: {full_name} {version}")
    return len(seen)


def verify_pins(args: argparse.Namespace) -> None:
    """Verify all internal YAML pins in a consumer against live published releases."""
    count = check_dependencies(repository(args.repo), workflows=True)
    print(f"Verified {count} distinct internal release pin(s) against GitHub.")


def publish(args: argparse.Namespace) -> None:
    """Preflight a release; publish only with an explicit flag and reviewed notes."""
    repo = repository(args.repo)
    if git(repo, "status", "--porcelain"):
        raise RuntimeError("Release checkout must be completely clean")
    full_name = remote_name(repo, args.remote)
    head = git(repo, "rev-parse", "HEAD")
    refs = {
        ref: sha
        for sha, ref in (
            line.split()
            for line in git(
                repo, "ls-remote", args.remote, "refs/heads/main", "refs/tags/v*"
            ).splitlines()
        )
    }
    if refs.get("refs/heads/main") != head:
        raise RuntimeError(
            "HEAD must equal the current upstream main commit; synchronize explicitly"
        )
    tags = versions(repo)
    remote_tags = {
        ref.removeprefix("refs/tags/")
        for ref in refs
        if ref.startswith("refs/tags/") and VERSION.fullmatch(ref.removeprefix("refs/tags/"))
    }
    if remote_tags - set(tags) or set(tags) - remote_tags - {args.version}:
        raise RuntimeError(
            "Local and remote release tags differ; fetch upstream tags before retrying"
        )
    section = changelog_section((repo / "CHANGELOG.md").read_text(encoding="utf-8"), args.version)
    existing = args.version in tags
    pushed = args.version in remote_tags
    latest = max(remote_tags, key=lambda tag: int(tag[1:])) if remote_tags else None
    expected = latest if pushed else f"v{int(latest[1:]) + 1}" if latest else "v1"
    if args.version != expected:
        raise RuntimeError(f"Expected version {expected}, not {args.version}")
    commit = tag_commit(repo, args.version) if existing else head
    if existing:
        tag_ref = f"refs/tags/{args.version}"
        if git(repo, "cat-file", "-t", tag_ref) != "tag":
            raise RuntimeError("Existing release tag is not annotated")
        if pushed and git(repo, "rev-parse", tag_ref) != refs.get(tag_ref):
            raise RuntimeError("Local and remote tag objects disagree; never move a published tag")
        if not pushed and commit != head:
            raise RuntimeError(
                "Unpushed target tag must point to the current upstream main commit"
            )
        git(repo, "merge-base", "--is-ancestor", commit, head)
        if (
            changelog_section(git(repo, "show", f"{tag_ref}:CHANGELOG.md"), args.version)
            != section
        ):
            raise RuntimeError("Changelog section differs from the immutable tagged version")
    notes = args.notes_file.read_text(encoding="utf-8").strip()
    if not notes or section.strip() not in notes or re.search(r"<[^>]+>|\b(?:TODO|TBD)\b", notes):
        raise RuntimeError(
            "Reviewed notes must include the complete changelog section and no placeholders"
        )
    if not args.summary.strip():
        raise RuntimeError("A nonempty release summary is required")
    check_ci(full_name, commit)
    check_dependencies(repo, commit=commit)
    releases = github_api(f"repos/{full_name}/releases", paginate=True)
    matches = [
        release for page in releases for release in page if release["tag_name"] == args.version
    ]
    if len(matches) > 1:
        raise RuntimeError("Multiple releases found for the target tag")
    if matches:
        release = matches[0]
        if (
            not pushed
            or release["draft"]
            or release["prerelease"]
            or (release["body"] or "").strip() != notes
        ):
            raise RuntimeError(
                "Existing release does not match the reviewed publication; reconcile manually"
            )
    print(f"{'PUBLISH' if args.publish else 'PREFLIGHT'}: {full_name} {args.version} {commit}")
    if not args.publish:
        print("No changes made. Re-run with --publish after reviewing the gates in README.md.")
        return
    if not existing:
        run(
            "git",
            "-C",
            str(repo),
            "tag",
            "-a",
            args.version,
            commit,
            "-m",
            f"{args.version} - {args.summary}",
        )
    if not pushed:
        run(
            "git",
            "-C",
            str(repo),
            "push",
            "--no-follow-tags",
            args.remote,
            f"refs/tags/{args.version}",
        )
    if not matches:
        run(
            "gh",
            "release",
            "create",
            args.version,
            "--repo",
            f"github.com/{full_name}",
            "--verify-tag",
            "--title",
            f"{args.version} - {args.summary}",
            "--notes-file",
            str(args.notes_file.resolve()),
        )
    release = json.loads(
        run(
            "gh",
            "release",
            "view",
            args.version,
            "--repo",
            f"github.com/{full_name}",
            "--json",
            "tagName,isDraft,isPrerelease,body,url",
        )
    )
    if (
        release["tagName"] != args.version
        or release["isDraft"]
        or release["isPrerelease"]
        or (release["body"] or "").strip() != notes
    ):
        raise RuntimeError("Published release verification failed; do not propagate pins")
    print(f"{full_name}\t{args.version}\t{commit}\t{release['url']}")
    print(
        "Publication verified. README and dependent pins still require separate reviewed updates."
    )


def parser() -> argparse.ArgumentParser:
    """Define explicit, dry-run-first command interfaces.

    Returns:
        argparse.ArgumentParser: The configured command-line parser.
    """
    root = argparse.ArgumentParser(description=__doc__)
    commands = root.add_subparsers(dest="command", required=True)
    status = commands.add_parser("inspect", help="derive tiers and report local changes/pins")
    status.add_argument("--actions-dir", type=Path, default=Path("actions"))
    status.add_argument("--phlex-dir", type=Path)
    status.add_argument("--changed", action="append", default=[], metavar="ACTION")
    status.add_argument("--json", action="store_true")
    status.set_defaults(handler=inspect)
    notes = commands.add_parser("notes", help="extract one version's changelog body to stdout")
    notes.add_argument("repo", type=Path)
    notes.add_argument("version")
    notes.set_defaults(
        handler=lambda args: print(
            changelog_section(
                (repository(args.repo) / "CHANGELOG.md").read_text(encoding="utf-8"),
                args.version,
            ),
            end="",
        )
    )
    update = commands.add_parser("pins", help="preview pin propagation; --write edits files only")
    update.add_argument("--action-repo", type=Path, required=True)
    update.add_argument("--target-repo", type=Path, required=True)
    update.add_argument("--version", required=True)
    update.add_argument("--remote", default="upstream")
    mode = update.add_mutually_exclusive_group()
    mode.add_argument("--write", action="store_true")
    mode.add_argument("--check", action="store_true")
    update.set_defaults(handler=pins)
    verify = commands.add_parser("verify-pins", help="verify consumer YAML pins against GitHub")
    verify.add_argument("repo", type=Path)
    verify.set_defaults(handler=verify_pins)
    release = commands.add_parser(
        "publish", help="preflight or explicitly publish one action release"
    )
    release.add_argument("repo", type=Path)
    release.add_argument("version")
    release.add_argument("--remote", default="upstream")
    release.add_argument("--notes-file", type=Path, required=True)
    release.add_argument("--summary", required=True)
    release.add_argument("--publish", action="store_true")
    release.set_defaults(handler=publish)
    return root


def main() -> int:
    """Dispatch a release helper and report a bounded failure without a traceback.

    Returns:
        int: Zero on success, or one when the selected operation fails.
    """
    args = parser().parse_args()
    try:
        args.handler(args)
    except (OSError, RuntimeError, ValueError, KeyError) as error:
        print(f"ERROR: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
