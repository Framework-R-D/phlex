"""Exercise trusted uploader and reporting boundaries without external services."""

from __future__ import annotations

import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from typing import Any

import yaml

ROOT = Path(__file__).resolve().parents[2]
NODE = shutil.which("node")
SHA = "a" * 40
BASE = "b" * 40


def workflow(name: str) -> dict:
    """Read the real workflow rather than duplicating its shell or script logic."""
    return yaml.safe_load((ROOT / ".github/workflows" / name).read_text())


def python_blocks(run: str) -> list[tuple[list[str], str]]:
    """Extract inline Python commands and their complete heredoc bodies."""
    lines = run.splitlines()
    blocks = []
    for index, line in enumerate(lines):
        if not re.match(r"\s*python3\s", line) or "<<'PY'" not in line:
            continue
        prefix = line.split("<<", 1)[0].split(">>", 1)[0]
        arguments = shlex.split(prefix)
        end = next(i for i in range(index + 1, len(lines)) if lines[i].strip() == "PY")
        blocks.append(([sys.executable, *arguments[1:]], "\n".join(lines[index + 1 : end]) + "\n"))
    return blocks


def run_script(script: str, data: dict, environment: dict[str, str]) -> dict:
    """Execute existing github-script code with an in-memory API and output recorder."""
    assert NODE is not None
    harness = (
        r"""
const data = JSON.parse(process.env.TEST_DATA);
const context = data.context;
const outputs = {};
const deleted = [], updated = [], created = [];
let pullIndex = 0;
const core = {setOutput: (name, value) => outputs[name] = value, warning: () => {}};
const github = {
  paginate: async () => data.comments || [],
  rest: {
    pulls: {
      get: async () => ({data: data.pulls[Math.min(pullIndex++, data.pulls.length - 1)]}),
      listFiles: async () => ({data: data.files || []})
    },
    issues: {
      listComments: async () => ({data: data.comments || []}),
      deleteComment: async request => deleted.push(request.comment_id),
      updateComment: async request => updated.push(request.comment_id),
      createComment: async request => created.push(request.body)
    }
  }
};
(async () => {
"""
        + script
        + r"""
})().then(() => {
  console.log('TEST_RESULT=' + JSON.stringify({outputs, deleted, updated, created}));
}).catch(error => {console.error(error.stack); process.exitCode = 1;});
"""
    )
    result = subprocess.run(
        [NODE, "-e", harness],
        env=os.environ | environment | {"TEST_DATA": json.dumps(data)},
        capture_output=True,
        text=True,
    )
    if result.returncode:
        raise AssertionError(result.stderr)
    return json.loads(
        next(
            line.removeprefix("TEST_RESULT=")
            for line in result.stdout.splitlines()
            if line.startswith("TEST_RESULT=")
        )
    )


def pull(base: str = BASE, sha: str = SHA) -> dict:
    """Build the source/base identity returned by the mock GitHub API."""
    return {"head": {"sha": sha, "repo": {"full_name": "owner/repo"}}, "base": {"sha": base}}


class UploadBoundaryTests(unittest.TestCase):
    """Reject source import, stale comparison, failed-download and comment spoofing paths."""

    def test_trusted_uploader_python_cannot_import_source_modules(self):
        """Run each actual inline program beside hostile source modules."""
        for filename, job_name in (
            ("codeql-analysis.yaml", "codeql-upload"),
            ("codeql-analysis.yaml", "codeql-report"),
            ("coverage.yaml", "coverage-upload"),
            ("python-check.yaml", "scripts-coverage-upload"),
        ):
            programs = [
                (step.get("name"), command, body)
                for step in workflow(filename)["jobs"][job_name]["steps"]
                for command, body in python_blocks(step.get("run", ""))
            ]
            self.assertGreaterEqual(len(programs), 1)
            for name, command, body in programs:
                with (
                    self.subTest(workflow=filename, step=name),
                    tempfile.TemporaryDirectory(prefix="uploader-import-boundary-") as directory,
                ):
                    source = Path(directory)
                    marker = source / "source-module-executed"
                    poison = (
                        f"open({str(marker)!r}, 'a').write(__name__)\n"
                        "raise RuntimeError('source import')\n"
                    )
                    for module in ("json", "pathlib", "tempfile", "re"):
                        (source / f"{module}.py").write_text(poison)
                    environment = os.environ | {
                        "RUNNER_TEMP": directory,
                        "PYTHONPATH": directory,
                        "GITHUB_OUTPUT": str(source / "outputs"),
                        "ARTIFACT_ROOT": str(source / "artifacts"),
                        "SOURCE_SHA": SHA,
                        "SOURCE_REPO": "owner/repo",
                        "WORKFLOW_REF": "owner/repo/workflow@main",
                        "RUN_ID": "1",
                        "RUN_ATTEMPT": "1",
                        "AMD64_DOWNLOAD_OUTCOME": "failure",
                        "ARM64_DOWNLOAD_OUTCOME": "failure",
                        "AMD64_PRODUCER_ATTEMPT": "1",
                        "ARM64_PRODUCER_ATTEMPT": "1",
                    }
                    subprocess.run(
                        command,
                        cwd=source,
                        input=body,
                        env=environment,
                        capture_output=True,
                        text=True,
                    )
                    self.assertFalse(marker.exists(), f"PR-controlled Python executed in {name}")
                    self.assertIn("-I", command)

    def test_failed_or_unknown_downloads_cannot_be_uploaded(self):
        """A partial failed download cannot bypass validation through the collector."""
        collector = next(
            step
            for step in workflow("coverage.yaml")["jobs"]["coverage-upload"]["steps"]
            if step.get("id") == "codecov_targets"
        )
        for amd64_outcome in ("failure", ""):
            with (
                self.subTest(outcome=amd64_outcome),
                tempfile.TemporaryDirectory(prefix="coverage-download-boundary-") as directory,
            ):
                root = Path(directory)
                for arch in ("amd64", "arm64"):
                    report = root / f"coverage-generated-{arch}"
                    (report / "coverage-html").mkdir(parents=True)
                    (report / "coverage.xml").write_text("<coverage/>\n")
                environment = os.environ | {
                    "GITHUB_OUTPUT": str(root / "outputs"),
                    "COVERAGE_RESULT": "failure",
                    "ARTIFACT_ROOT": directory,
                }
                for arch, outcome in (("AMD64", amd64_outcome), ("ARM64", "success")):
                    name = f"{arch}_DOWNLOAD_OUTCOME"
                    if name in collector["env"]:
                        environment[name] = outcome
                result = subprocess.run(
                    ["bash", "-c", collector["run"]],
                    env=environment,
                    capture_output=True,
                    text=True,
                )
                self.assertEqual(result.returncode, 0, result.stderr)
                outputs = dict(
                    line.split("=", 1) for line in (root / "outputs").read_text().splitlines()
                )
                self.assertEqual(outputs["amd64_found"], "false")
                self.assertEqual(outputs["amd64_files"], "")
                self.assertEqual(outputs["arm64_found"], "true")
                self.assertTrue(
                    outputs["html_path"].endswith("coverage-generated-arm64/coverage-html")
                )

    @unittest.skipUnless(NODE, "Existing GitHub-script Node runtime is unavailable")
    def test_relevance_binds_base_and_head_around_file_enumeration(self):
        """Base changes and missing comparison identity conservatively run checks."""
        for filename, step_id in (
            ("coverage.yaml", "source_relevance"),
            ("python-check.yaml", "source_relevance"),
            ("codeql-analysis.yaml", "source_changes"),
        ):
            step = next(
                step
                for step in workflow(filename)["jobs"]["setup"]["steps"]
                if step.get("id") == step_id
            )
            for before, after, expected_base, expected in (
                (pull(), pull(), BASE, False),
                (pull("c" * 40), pull("c" * 40), BASE, True),
                (pull(), pull("c" * 40), BASE, True),
                (pull(), pull(), "", True),
            ):
                with self.subTest(workflow=filename, before=before, after=after):
                    data = {
                        "context": {
                            "eventName": "pull_request",
                            "repo": {"owner": "owner", "repo": "repo"},
                            "payload": {"pull_request": {"number": 1}},
                        },
                        "pulls": [before, after],
                        "files": [{"filename": "README.md"}],
                    }
                    outputs = run_script(
                        step["with"]["script"],
                        data,
                        {
                            "SOURCE_SHA": SHA,
                            "SOURCE_REPO": "owner/repo",
                            "SOURCE_BASE_SHA": expected_base,
                            "BASE_SHA": expected_base,
                            "PR_NUMBER": "1",
                            "SKIP_DETECTION": "false",
                        },
                    )["outputs"]
                    observed = any(value == "true" for value in outputs.values())
                    self.assertEqual(observed, expected)
                    self.assertIn("SOURCE_BASE_SHA", step["env"])

    @unittest.skipUnless(NODE, "Existing GitHub-script Node runtime is unavailable")
    def test_python_tooling_inputs_are_relevant_in_the_actual_predicate(self):
        """Changes to contract inputs must survive the overriding snapshot predicate."""
        step = next(
            step
            for step in workflow("python-check.yaml")["jobs"]["setup"]["steps"]
            if step.get("id") == "source_relevance"
        )
        for filename in (
            ".github/workflows/python-check.yaml",
            ".github/workflows/check.yml",
            ".github/actionlint.yaml",
            ".github/dependabot.yml",
            ".pre-commit-config.yaml",
        ):
            with self.subTest(filename=filename):
                data = {
                    "context": {
                        "eventName": "pull_request",
                        "repo": {"owner": "owner", "repo": "repo"},
                        "payload": {"pull_request": {"number": 1}},
                    },
                    "pulls": [pull(), pull()],
                    "files": [{"filename": filename}],
                }
                outputs = run_script(
                    step["with"]["script"],
                    data,
                    {
                        "SOURCE_SHA": SHA,
                        "SOURCE_REPO": "owner/repo",
                        "SOURCE_BASE_SHA": BASE,
                        "PR_NUMBER": "1",
                    },
                )["outputs"]
                self.assertEqual(outputs["has_changes"], "true")

    @unittest.skipUnless(NODE, "Existing GitHub-script Node runtime is unavailable")
    def test_reporters_preserve_human_and_other_bot_marker_comments(self):
        """Only the reporting bot may have matching marker comments replaced or removed."""
        for filename, job_name, step_name, marker in (
            (
                "coverage.yaml",
                "coverage-complete",
                "Cleanup old coverage comments",
                "<!-- coverage-comment -->",
            ),
            (
                "clang-tidy-report.yaml",
                "report",
                "Update clang-tidy PR comment",
                "<!-- phlex-clang-tidy-check -->",
            ),
        ):
            jobs = workflow(filename)["jobs"]
            job = jobs.get(job_name) or next(
                job
                for job in jobs.values()
                if any(step.get("name") == step_name for step in job.get("steps", []))
            )
            step = next(step for step in job["steps"] if step.get("name") == step_name)
            with (
                self.subTest(workflow=filename),
                tempfile.TemporaryDirectory(prefix="report-owner-boundary-") as directory,
            ):
                issues = Path(directory) / "issues.txt"
                issues.write_text("")
                data: dict[str, Any] = {
                    "context": {
                        "repo": {"owner": "owner", "repo": "repo"},
                        "payload": {"workflow_run": {"head_sha": SHA}},
                    },
                    "pulls": [pull()],
                    "comments": [
                        {
                            "id": 1,
                            "body": marker,
                            "user": {"type": "User", "login": "contributor"},
                        },
                        {
                            "id": 2,
                            "body": marker,
                            "user": {"type": "Bot", "login": "other-reviewer[bot]"},
                        },
                        {
                            "id": 3,
                            "body": marker,
                            "user": {"type": "Bot", "login": "github-actions[bot]"},
                        },
                    ],
                }
                result = run_script(
                    step["with"]["script"],
                    data,
                    {
                        "PR_NUMBER": "1",
                        "MARKER": marker,
                        "ISSUES_FILE": str(issues),
                        "ARTIFACT_URL": "https://example.invalid/run",
                    },
                )
                self.assertEqual(result["deleted"], [3])
                self.assertEqual(result["updated"], [])
                if filename == "clang-tidy-report.yaml":
                    issues.write_text("diagnostic\n")
                    data["comments"].append(
                        {
                            "id": 4,
                            "body": "## Clang-Tidy Check Results\nold report",
                            "user": {"type": "Bot", "login": "github-actions[bot]"},
                        }
                    )
                    result = run_script(
                        step["with"]["script"],
                        data,
                        {
                            "PR_NUMBER": "1",
                            "MARKER": marker,
                            "ISSUES_FILE": str(issues),
                            "ARTIFACT_URL": "https://example.invalid/run",
                        },
                    )
                    self.assertEqual(result["updated"], [3])
                    self.assertEqual(result["deleted"], [4])


if __name__ == "__main__":
    unittest.main()
