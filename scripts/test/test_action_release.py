"""Exercise release-chain helpers offline, including publication safety and recovery."""

from __future__ import annotations

import argparse
import contextlib
import io
import json
import re
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from release import action_release as release


class ActionReleaseTest(unittest.TestCase):
    """Use isolated Git fixtures and mocked GitHub responses, never live releases."""

    def setUp(self) -> None:
        """Create an invocation-unique fixture workspace."""
        self.temp = tempfile.TemporaryDirectory(prefix="phlex-action-release-")
        self.root = Path(self.temp.name)

    def tearDown(self) -> None:
        """Remove the isolated fixtures."""
        self.temp.cleanup()

    def git(self, repo: Path, *args: str) -> str:
        """Run fixture Git with an explicit nonpersonal identity."""
        return subprocess.check_output(
            [
                "git",
                "-c",
                "user.name=Release Test",
                "-c",
                "user.email=release@example.invalid",
                "-c",
                "commit.gpgsign=false",
                "-c",
                "tag.gpgsign=false",
                "-C",
                str(repo),
                *args,
            ],
            text=True,
            stderr=subprocess.PIPE,
        ).strip()

    def make_repo(self, name: str, deps: tuple[str, ...] = ()) -> Path:
        """Create a minimal action repository with one initial commit."""
        repo = self.root / "actions" / name
        repo.mkdir(parents=True)
        self.git(repo, "init", "-b", "main")
        self.git(
            repo,
            "remote",
            "add",
            "upstream",
            f"https://github.com/Framework-R-D/action-{name}.git",
        )
        (repo / "action.yaml").write_text(
            "runs:\n  using: composite\n  steps:\n"
            + "".join(f"    - uses: Framework-R-D/action-{dep}@{'a' * 40} # v1\n" for dep in deps),
            encoding="utf-8",
        )
        (repo / "CHANGELOG.md").write_text(
            "# Changelog\n\n## v1 --- 2026-06-09\n\n### What's Changed\n\n- Initial release.\n",
            encoding="utf-8",
        )
        self.commit(repo)
        return repo

    def commit(self, repo: Path) -> None:
        """Commit fixture changes without touching any real checkout."""
        self.git(repo, "add", ".")
        self.git(repo, "commit", "-m", "fixture")

    def output(self, handler, args: argparse.Namespace) -> str:
        """Capture a helper's human-readable output."""
        stream = io.StringIO()
        with contextlib.redirect_stdout(stream):
            handler(args)
        return stream.getvalue()

    def test_graph_dependency_first_and_nested_manifests(self) -> None:
        """Derive tiers independently of directory order and include nested actions."""
        self.make_repo("leaf")
        middle = self.make_repo("middle", ("leaf",))
        root = self.make_repo("root", ("middle",))
        nested = root / "nested"
        nested.mkdir()
        (nested / "action.yml").write_text(
            f"runs:\n  steps:\n    - uses: Framework-R-D/action-leaf@{'a' * 40} # v1\n",
            encoding="utf-8",
        )
        self.commit(root)
        _, deps, tiers = release.graph(middle.parent)
        self.assertEqual(tiers, {"leaf": 1, "middle": 2, "root": 3})
        self.assertEqual(deps["root"], {"middle", "leaf"})

    def test_graph_rejects_missing_dependency_and_cycle(self) -> None:
        """Do not silently omit unresolved edges."""
        repo = self.make_repo("first", ("second",))
        with self.assertRaisesRegex(RuntimeError, "Missing dependency"):
            release.graph(repo.parent)
        self.make_repo("second", ("first",))
        with self.assertRaisesRegex(RuntimeError, "cycle"):
            release.graph(repo.parent)

    def test_inspect_tracks_python_changes_and_transitive_dependents(self) -> None:
        """Detect runtime script changes that the previous action.yaml-only scan missed."""
        repo = self.make_repo("leaf")
        self.git(repo, "tag", "v1")
        self.make_repo("middle", ("leaf",))
        self.make_repo("top", ("middle",))
        self.make_repo("unrelated")
        (repo / "generate_matrix.py").write_text("print('changed')\n", encoding="utf-8")
        self.commit(repo)
        args = argparse.Namespace(
            actions_dir=repo.parent, phlex_dir=None, changed=["leaf"], json=True
        )
        records = json.loads(self.output(release.inspect, args))
        self.assertEqual([record["action"] for record in records], ["leaf", "middle", "top"])
        self.assertEqual(records[0]["changed_files"], ["generate_matrix.py"])
        self.assertEqual(records[1]["warnings"], ["leaf: pin differs from v1 commit"])

    def test_numeric_tags_and_annotated_commit_resolution(self) -> None:
        """Use integer ordering rather than git describe or annotated-object SHAs."""
        repo = self.make_repo("leaf")
        for tag in ("v2", "v10", "other", "v2.1"):
            self.git(repo, "tag", "-a", tag, "-m", tag)
        self.assertEqual(release.versions(repo), ["v2", "v10"])
        self.assertEqual(release.tag_commit(repo, "v10"), self.git(repo, "rev-parse", "HEAD"))
        self.assertNotEqual(release.tag_commit(repo, "v10"), self.git(repo, "rev-parse", "v10"))
        with self.assertRaisesRegex(RuntimeError, "integer release tag"):
            release.tag_commit(repo, "HEAD")

    def test_notes_unsorted_headings_and_validation(self) -> None:
        """Select an exact version even when an older section precedes it."""
        text = (
            "# Changelog\n\n## v1 --- 2026-06-09\n\n- First.\n\n"
            "## v2 --- 2026-06-17\n\n- Second.\n"
        )
        self.assertEqual(release.changelog_section(text, "v2"), "- Second.\n")
        for bad in (
            text + text,
            text.replace("- Second.", "- <change>"),
            text.replace("- Second.", ""),
            text.replace("v2 ---", "v2 -"),
        ):
            with self.subTest(bad=bad), self.assertRaises(RuntimeError):
                release.changelog_section(bad, "v2")

    def test_pins_preview_write_check_and_idempotence(self) -> None:
        """Update every occurrence and preserve quoting, paths, and trailing annotations."""
        source = self.make_repo("leaf")
        self.git(source, "tag", "-a", "v1", "-m", "v1")
        target = self.make_repo("consumer", ("leaf",))
        readme = target / "README.md"
        readme.write_text(
            "# Usage\n\n```yaml\n"
            f"- uses: 'Framework-R-D/action-leaf/sub@{'b' * 40}' # v1 explanation\n```\n",
            encoding="utf-8",
        )
        self.commit(target)
        args = argparse.Namespace(
            action_repo=source,
            target_repo=target,
            version="v1",
            remote="upstream",
            write=False,
            check=False,
        )
        before = readme.read_text(encoding="utf-8")
        self.assertIn("2 file(s) would change", self.output(release.pins, args))
        self.assertEqual(readme.read_text(encoding="utf-8"), before)
        args.check = True
        with self.assertRaisesRegex(RuntimeError, "not yet synchronized"):
            self.output(release.pins, args)
        args.check, args.write = False, True
        self.output(release.pins, args)
        commit = release.tag_commit(source, "v1")
        self.assertIn(f"/sub@{commit}' # v1 explanation", readme.read_text(encoding="utf-8"))
        self.assertIn("0 file(s) updated", self.output(release.pins, args))

    def test_pins_prevalidate_before_writing_and_ignore_symlinks(self) -> None:
        """Refuse ambiguous comments before changing any file and skip escaping symlinks."""
        source = self.make_repo("leaf")
        self.git(source, "tag", "v1")
        target = self.make_repo("consumer", ("leaf",))
        path = target / "z.md"
        path.write_text(
            f"- uses: Framework-R-D/action-leaf@{'a' * 40} # mystery\n", encoding="utf-8"
        )
        external = self.root / "external.md"
        external.write_text("external\n", encoding="utf-8")
        (target / "escape.md").symlink_to(external)
        self.commit(target)
        before = (target / "action.yaml").read_text(encoding="utf-8")
        args = argparse.Namespace(
            action_repo=source,
            target_repo=target,
            version="v1",
            remote="upstream",
            write=True,
            check=False,
        )
        with self.assertRaisesRegex(RuntimeError, "Unrecognized version comment"):
            release.pins(args)
        self.assertEqual((target / "action.yaml").read_text(encoding="utf-8"), before)
        self.assertEqual(external.read_text(encoding="utf-8"), "external\n")

    def test_remote_identity_rejects_fork_and_mismatched_push_url(self) -> None:
        """Never select a GitHub publication destination from an implicit gh default."""
        repo = self.make_repo("leaf")
        self.assertEqual(release.remote_name(repo, "upstream"), "Framework-R-D/action-leaf")
        self.git(
            repo,
            "remote",
            "set-url",
            "--push",
            "upstream",
            "https://github.com/fork/action-leaf.git",
        )
        with self.assertRaisesRegex(RuntimeError, "upstream action"):
            release.remote_name(repo, "upstream")

    def test_ci_blocks_absent_pending_failed_or_failed_statuses(self) -> None:
        """Require successful CI on the exact tagged commit."""
        for checks, statuses in (
            ([], {"total_count": 0}),
            ([{"status": "in_progress", "conclusion": None}], {"total_count": 0}),
            ([{"status": "completed", "conclusion": "failure"}], {"total_count": 0}),
            (
                [{"status": "completed", "conclusion": "success"}],
                {"total_count": 1, "state": "failure"},
            ),
        ):
            with (
                self.subTest(checks=checks),
                patch.object(
                    release,
                    "run",
                    side_effect=[json.dumps([{"check_runs": checks}]), json.dumps(statuses)],
                ),
                self.assertRaises(RuntimeError),
            ):
                release.check_ci("Framework-R-D/action-leaf", "a" * 40)

    def test_dependencies_dereference_tag_and_reject_mismatched_pin(self) -> None:
        """A version label alone is not evidence that an internal SHA is released."""
        repo = self.make_repo("consumer", ("leaf",))
        responses = [
            json.dumps({"draft": False, "prerelease": False}),
            json.dumps({"object": {"type": "tag", "sha": "b" * 40}}),
            json.dumps({"object": {"type": "commit", "sha": "a" * 40}}),
        ]
        original = release.run
        responses_iter = iter(responses)

        def fake(*command: str) -> str:
            return next(responses_iter) if command[0] == "gh" else original(*command)

        with patch.object(release, "run", side_effect=fake):
            release.check_dependencies(repo)
        responses[-1] = json.dumps({"object": {"type": "commit", "sha": "c" * 40}})
        responses_iter = iter(responses)
        with (
            patch.object(release, "run", side_effect=fake),
            self.assertRaisesRegex(RuntimeError, "SHA/version mismatch"),
        ):
            release.check_dependencies(repo)

    def publication(
        self,
        repo: Path,
        *,
        existing: bool = False,
        pushed: bool = False,
        release_exists: bool = False,
    ):
        """Mock remote metadata while allowing local read-only Git commands."""
        notes = release.changelog_section(
            (repo / "CHANGELOG.md").read_text(encoding="utf-8"), "v1"
        )
        notes_path = self.root / "notes.md"
        notes_path.write_text(notes, encoding="utf-8")
        args = argparse.Namespace(
            repo=repo,
            version="v1",
            remote="upstream",
            notes_file=notes_path,
            summary="Initial release",
            publish=False,
        )
        head = self.git(repo, "rev-parse", "HEAD")
        if existing:
            self.git(repo, "tag", "-a", "v1", "-m", "v1")
        refs = {"refs/heads/main": head}
        if pushed:
            refs["refs/tags/v1"] = self.git(repo, "rev-parse", "refs/tags/v1")
        calls = []
        original = release.run
        released = release_exists

        def fake(*command: str, **kwargs) -> str:
            nonlocal released
            calls.append(command)
            if command[0] == "git":
                if "ls-remote" in command:
                    return "\n".join(f"{sha}\t{ref}" for ref, sha in refs.items())
                if "push" in command or "tag" in command and "-a" in command:
                    return ""
                return original(*command, **kwargs)
            if command[1:3] == ("release", "create"):
                released = True
                return ""
            if command[1:3] == ("release", "view") and released:
                return json.dumps(
                    {
                        "tagName": "v1",
                        "isDraft": False,
                        "isPrerelease": False,
                        "body": notes,
                        "url": "https://github.com/Framework-R-D/action-leaf/releases/tag/v1",
                    }
                )
            if command[-1].endswith("/check-runs"):
                return json.dumps(
                    [{"check_runs": [{"status": "completed", "conclusion": "success"}]}]
                )
            if command[-1].endswith("/status"):
                return json.dumps({"total_count": 0})
            if command[-1].endswith("/releases"):
                return json.dumps(
                    [
                        [
                            {
                                "tag_name": "v1",
                                "draft": False,
                                "prerelease": False,
                                "body": notes,
                            }
                        ]
                    ]
                    if release_exists
                    else [[]]
                )
            raise AssertionError(f"Unexpected mocked command: {command}")

        return args, fake, calls, refs

    def test_publication_preflight_has_no_mutations(self) -> None:
        """The default command only checks local/remote metadata."""
        repo = self.make_repo("leaf")
        args, fake, calls, _ = self.publication(repo)
        with patch.object(release, "run", side_effect=fake):
            self.assertIn("PREFLIGHT", self.output(release.publish, args))
        self.assertFalse(
            any("push" in command or "create" in command or "-a" in command for command in calls)
        )

    def test_publication_explicit_publish_and_partial_tag_recovery(self) -> None:
        """Create only missing objects when resuming local-tag or pushed-tag stages."""
        for existing, pushed in ((False, False), (True, False), (True, True)):
            with self.subTest(existing=existing, pushed=pushed):
                repo = self.make_repo(f"leaf-{existing}-{pushed}")
                args, fake, calls, _ = self.publication(repo, existing=existing, pushed=pushed)
                args.publish = True
                with patch.object(release, "run", side_effect=fake):
                    self.assertIn("Publication verified", self.output(release.publish, args))
                self.assertEqual(any("-a" in command for command in calls), not existing)
                self.assertEqual(any("push" in command for command in calls), not pushed)
                for command in calls:
                    if "push" in command:
                        self.assertIn("--no-follow-tags", command)
                self.assertFalse(
                    any("commit" in command or "checkout" in command for command in calls)
                )

    def test_publication_existing_release_is_idempotent(self) -> None:
        """Verify an identical completed publication without creating anything again."""
        repo = self.make_repo("leaf")
        args, fake, calls, _ = self.publication(
            repo,
            existing=True,
            pushed=True,
            release_exists=True,
        )
        args.publish = True
        with patch.object(release, "run", side_effect=fake):
            self.assertIn("Publication verified", self.output(release.publish, args))
        self.assertFalse(
            any("push" in command or "create" in command or "-a" in command for command in calls)
        )

    def test_publication_mismatched_tag_and_release_are_not_overwritten(self) -> None:
        """Stop before mutation when previously published metadata differs."""
        repo = self.make_repo("leaf")
        args, fake, calls, refs = self.publication(repo, existing=True, pushed=True)
        refs["refs/tags/v1"] = "f" * 40
        with (
            patch.object(release, "run", side_effect=fake),
            self.assertRaisesRegex(RuntimeError, "tag objects disagree"),
        ):
            release.publish(args)
        refs["refs/tags/v1"] = self.git(repo, "rev-parse", "refs/tags/v1")

        def different_release(*command: str) -> str:
            if command[-1].endswith("/releases"):
                return json.dumps(
                    [
                        [
                            {
                                "tag_name": "v1",
                                "draft": False,
                                "prerelease": False,
                                "body": None,
                            }
                        ]
                    ]
                )
            return fake(*command)

        with (
            patch.object(release, "run", side_effect=different_release),
            self.assertRaisesRegex(RuntimeError, "reconcile manually"),
        ):
            release.publish(args)
        self.assertFalse(any("push" in command or "create" in command for command in calls))

    def test_consumer_workflow_verification_deduplicates_matching_pins(self) -> None:
        """Verify workflow invocations even when the root action has no internal edges."""
        repo = self.make_repo("consumer")
        workflow = repo / ".github" / "workflows" / "check.yaml"
        workflow.parent.mkdir(parents=True)
        workflow.write_text(
            "jobs:\n  steps:\n" + 2 * f"    - uses: Framework-R-D/action-leaf@{'a' * 40} # v1\n",
            encoding="utf-8",
        )
        self.commit(repo)
        original = release.run
        responses = iter(
            [
                json.dumps({"draft": False, "prerelease": False}),
                json.dumps({"object": {"type": "commit", "sha": "a" * 40}}),
            ]
        )

        def fake(*command: str) -> str:
            return next(responses) if command[0] == "gh" else original(*command)

        with patch.object(release, "run", side_effect=fake):
            self.assertIn(
                "Verified 1 distinct",
                self.output(
                    release.verify_pins,
                    argparse.Namespace(repo=repo),
                ),
            )

    def test_publication_retry_validates_the_tagged_dependency_not_head(self) -> None:
        """A dependency correction on main cannot make an invalid older tag releasable."""
        repo = self.make_repo("consumer", ("leaf",))
        args, base_fake, calls, refs = self.publication(repo, existing=True, pushed=True)
        tagged_commit = self.git(repo, "rev-parse", "v1^{commit}")
        manifest = repo / "action.yaml"
        manifest.write_text(
            manifest.read_text(encoding="utf-8").replace("a" * 40, "c" * 40),
            encoding="utf-8",
        )
        self.commit(repo)
        refs["refs/heads/main"] = self.git(repo, "rev-parse", "HEAD")

        def fake(*command: str) -> str:
            if command[0] == "gh" and "/action-leaf/" in command[-1]:
                if "/releases/tags/" in command[-1]:
                    return json.dumps({"draft": False, "prerelease": False})
                return json.dumps({"object": {"type": "commit", "sha": "c" * 40}})
            return base_fake(*command)

        with patch.object(release, "run", side_effect=fake):
            self.assertEqual(release.check_dependencies(repo), 1)
            with self.assertRaisesRegex(RuntimeError, "SHA/version mismatch"):
                release.publish(args)
        self.assertTrue(any(f"/{tagged_commit}/check-runs" in command[-1] for command in calls))
        self.assertFalse(any("push" in command or "create" in command for command in calls))

    def test_pins_reject_symlinked_parent_escape_before_writing(self) -> None:
        """Do not write a tracked workflow through a directory symlink outside the checkout."""
        source = self.make_repo("leaf")
        self.git(source, "tag", "v1")
        target = self.make_repo("consumer", ("leaf",))
        directory = target / "workflows"
        directory.mkdir()
        path = directory / "check.yaml"
        content = f"- uses: Framework-R-D/action-leaf@{'a' * 40} # v1\n"
        path.write_text(content, encoding="utf-8")
        self.commit(target)
        path.unlink()
        directory.rmdir()
        external = self.root / "outside"
        external.mkdir()
        (external / "check.yaml").write_text(content, encoding="utf-8")
        directory.symlink_to(external, target_is_directory=True)
        args = argparse.Namespace(
            action_repo=source,
            target_repo=target,
            version="v1",
            remote="upstream",
            write=True,
            check=False,
        )
        with self.assertRaisesRegex(RuntimeError, "escapes the repository"):
            release.pins(args)
        self.assertEqual((external / "check.yaml").read_text(encoding="utf-8"), content)

    def test_github_commands_ignore_ambient_host(self) -> None:
        """Bind metadata, publication, and verification to github.com explicitly."""
        repo = self.make_repo("leaf")
        args, fake, calls, _ = self.publication(repo)
        args.publish = True
        with (
            patch.dict("os.environ", {"GH_HOST": "wrong.example.invalid"}),
            patch.object(
                release,
                "run",
                side_effect=fake,
            ),
        ):
            self.output(release.publish, args)
        for command in calls:
            if command[:2] == ("gh", "api"):
                self.assertEqual(command[command.index("--hostname") + 1], "github.com")
            elif command[:2] == ("gh", "release"):
                self.assertTrue(command[command.index("--repo") + 1].startswith("github.com/"))

    def test_staged_new_workflow_is_included_in_final_verification(self) -> None:
        """Stage a new migration workflow before verifying its internal uses pins."""
        repo = self.make_repo("consumer")
        path = repo / "new-workflow.yaml"
        path.write_text("- uses: Framework-R-D/action-leaf@v1 # v1\n", encoding="utf-8")
        self.assertEqual(release.check_dependencies(repo, workflows=True), 0)
        self.git(repo, "add", str(path))
        with self.assertRaisesRegex(RuntimeError, "full SHA and version"):
            release.check_dependencies(repo, workflows=True)

    def test_runbook_bash_blocks_have_valid_syntax(self) -> None:
        """Parse documented commands without executing any of their side effects."""
        text = Path(release.__file__).with_name("README.md").read_text(encoding="utf-8")
        blocks = re.findall(r"```bash\n(.*?)\n```", text, re.DOTALL)
        self.assertGreater(len(blocks), 10)
        for index, block in enumerate(blocks):
            with self.subTest(block=index):
                result = subprocess.run(
                    ["bash", "-n"],
                    input=block,
                    text=True,
                    capture_output=True,
                    check=False,
                )
                self.assertEqual(result.returncode, 0, result.stderr)
        commit_block = next(block for block in blocks if 'git commit -m "ci:' in block)
        self.assertLess(commit_block.index("git add"), commit_block.index("--check"))
        self.assertLess(commit_block.index("--check"), commit_block.index("verify-pins"))
        self.assertLess(commit_block.index("verify-pins"), commit_block.index("git commit"))

    def test_publication_rejects_dirty_stale_head_and_unreviewed_notes(self) -> None:
        """Fail before tag creation if any release preparation gate is invalid."""
        repo = self.make_repo("leaf")
        args, fake, calls, refs = self.publication(repo)
        (repo / "untracked").write_text("dirty\n", encoding="utf-8")
        with self.assertRaisesRegex(RuntimeError, "completely clean"):
            release.publish(args)
        (repo / "untracked").unlink()
        refs["refs/heads/main"] = "f" * 40
        with (
            patch.object(release, "run", side_effect=fake),
            self.assertRaisesRegex(RuntimeError, "upstream main"),
        ):
            release.publish(args)
        refs["refs/heads/main"] = self.git(repo, "rev-parse", "HEAD")
        args.notes_file.write_text("Unrelated notes\n", encoding="utf-8")
        with (
            patch.object(release, "run", side_effect=fake),
            self.assertRaisesRegex(RuntimeError, "complete changelog"),
        ):
            release.publish(args)
        self.assertFalse(any("push" in command or "create" in command for command in calls))


if __name__ == "__main__":
    unittest.main()
