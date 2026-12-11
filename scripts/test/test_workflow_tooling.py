"""Check the shared workflow tooling contract without installing target dependencies."""

from __future__ import annotations

import ast
import json
import os
import re
import subprocess
import tempfile
import tomllib
import unittest
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[2]
TOOLS = ROOT / ".github/format-tools"


def evaluate_job_gate(expression: str, setup: str, event: str, changes: str) -> bool:
    """Evaluate the bounded boolean syntax used by the snapshot job gate."""
    for name, replacement in {
        "always()": "True",
        "needs.setup.result": repr(setup),
        "github.event_name": repr(event),
        "needs.setup.outputs.has_changes": repr(changes),
    }.items():
        expression = expression.replace(name, replacement)
    expression = " ".join(expression.replace("&&", " and ").replace("||", " or ").split())

    def value(node):
        if isinstance(node, ast.Constant):
            return node.value
        if isinstance(node, ast.BoolOp):
            values = [value(part) for part in node.values]
            if isinstance(node.op, ast.And):
                return all(values)
            if isinstance(node.op, ast.Or):
                return any(values)
        if isinstance(node, ast.Compare) and len(node.ops) == 1:
            if isinstance(node.ops[0], ast.Eq):
                return value(node.left) == value(node.comparators[0])
        raise AssertionError(f"Unsupported job gate syntax: {ast.dump(node)}")

    return bool(value(ast.parse(expression, mode="eval").body))


class WorkflowToolingTest(unittest.TestCase):
    """Keep workflow tool manifests and local hook inputs predictable."""

    def test_ci_tool_versions_are_pinned_in_manifests(self):
        """Require exact pins for tools installed directly by CI."""
        project = tomllib.loads((TOOLS / "pyproject.toml").read_text())
        npm = json.loads((TOOLS / "package.json").read_text())["devDependencies"]

        python_dependencies = [
            *project["project"]["dependencies"],
            *project["dependency-groups"]["lint"],
            *project["dependency-groups"]["format"],
        ]
        for name in ("uv", "PyYAML", "yamllint", "mypy", "ruff", "gersemi"):
            with self.subTest(name=name):
                self.assertTrue(
                    any(dependency.startswith(f"{name}==") for dependency in python_dependencies)
                )
        for name in ("prettier", "markdownlint-cli2"):
            with self.subTest(name=name):
                self.assertRegex(npm[name], r"^\d+\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?$")

    def test_codeql_actions_share_one_immutable_release(self):
        """Keep analysis and privileged SARIF publication on the same pinned release."""
        references = set()
        actions = set()
        for path in (ROOT / ".github/workflows").iterdir():
            if path.suffix not in {".yaml", ".yml"}:
                continue
            workflow = yaml.safe_load(path.read_text())
            for job in workflow["jobs"].values():
                for step in job.get("steps", []):
                    uses = step.get("uses", "")
                    if not uses.casefold().startswith("github/codeql-action/"):
                        continue
                    with self.subTest(workflow=path.name, uses=uses):
                        match = re.fullmatch(
                            r"(?i:github/codeql-action)/([^@\s]+)@([0-9a-f]{40})", uses
                        )
                        self.assertIsNotNone(match)
                        if match:
                            actions.add(match[1])
                            references.add(match[2])
        self.assertTrue({"init", "analyze", "upload-sarif"}.issubset(actions))
        self.assertEqual(len(references), 1)

    def test_codeql_report_uses_only_validated_producer_attempts(self):
        """Prevent rerun artifacts from bypassing the uploader's selected provenance."""
        workflow = yaml.safe_load((ROOT / ".github/workflows/codeql-analysis.yaml").read_text())
        upload = workflow["jobs"]["codeql-upload"]
        report = workflow["jobs"]["codeql-report"]
        downloads = [
            step
            for step in report["steps"]
            if step.get("uses", "").startswith("actions/download-artifact@")
        ]
        self.assertEqual(len(downloads), 3)
        for language, step in zip(("cpp", "python", "actions"), downloads, strict=True):
            with self.subTest(language=language):
                attempt = f"${{{{ needs.codeql-upload.outputs.{language}_attempt }}}}"
                self.assertEqual(
                    upload["outputs"][f"{language}_attempt"],
                    f"${{{{ steps.artifact_attempts.outputs.{language}_attempt }}}}",
                )
                self.assertEqual(
                    step["with"]["name"],
                    f"codeql-sarif-{language}-{attempt}",
                )
                self.assertNotIn("pattern", step["with"])

    def test_tidy_dispatch_help_describes_patch_delivery(self):
        """Do not promise privileged branch pushes from the patch-only workflow."""
        workflow = yaml.safe_load((ROOT / ".github/workflows/clang-tidy-fix.yaml").read_text())
        description = workflow["on"]["workflow_dispatch"]["inputs"]["ref"]["description"]
        self.assertIn("default branch", description)
        self.assertIn("patch", description)
        self.assertIn("download", description)
        self.assertNotIn("push fixes", description)

    def test_precommit_hooks_have_explicit_revisions(self):
        """Allow local hooks to update independently from the CI tool manifests."""
        hooks = yaml.safe_load((ROOT / ".pre-commit-config.yaml").read_text())["repos"]
        for entry in hooks:
            if entry["repo"] == "local":
                continue
            with self.subTest(repo=entry["repo"]):
                self.assertTrue(entry.get("rev"))
                self.assertNotIn(entry["rev"].lower(), {"main", "master", "head"})

    def test_all_trusted_checkouts_use_defining_workflow_identity(self):
        """Keep resolver, formatter and reporter implementations independent of callers."""
        checked = set()
        for path in (ROOT / ".github/workflows").glob("*.yaml"):
            workflow = yaml.safe_load(path.read_text())
            for job_name, job in workflow["jobs"].items():
                for step in job.get("steps", []):
                    checkout = step.get("with", {})
                    if checkout.get("path") != "workflow-tools":
                        continue
                    checked.add((path.stem, job_name))
                    with self.subTest(workflow=path.name, job=job_name):
                        self.assertEqual(checkout["repository"], "${{ job.workflow_repository }}")
                        self.assertEqual(checkout["ref"], "${{ job.workflow_sha }}")
                        self.assertIs(checkout["persist-credentials"], False)
        for name in ("python-fix", "markdown-fix", "cmake-format-fix", "yaml-fix"):
            self.assertIn((name, "setup"), checked)
            self.assertIn((name, "report"), checked)

    def test_clang_tidy_check_requires_successful_snapshot_setup(self):
        """Reject failed setup even when PR runs bypass the relevance filter."""
        workflow = yaml.safe_load((ROOT / ".github/workflows/clang-tidy-check.yaml").read_text())
        gate = workflow["jobs"]["clang-tidy-check"]["if"]
        for setup in ("success", "failure", "cancelled", "skipped"):
            for event in ("pull_request", "workflow_dispatch", "push", "issue_comment"):
                for changes in ("true", "false"):
                    with self.subTest(setup=setup, event=event, changes=changes):
                        expected = setup == "success" and (
                            event in {"pull_request", "workflow_dispatch"} or changes == "true"
                        )
                        self.assertEqual(evaluate_job_gate(gate, setup, event, changes), expected)

    def test_python_fix_preserves_ruff_operational_failures(self):
        """Allow unfixable diagnostics but never report an operational failure as success."""
        workflow = yaml.safe_load((ROOT / ".github/workflows/python-fix.yaml").read_text())
        step = next(
            step
            for step in workflow["jobs"]["apply_fixes"]["steps"]
            if step.get("name") == "Run ruff format and fix"
        )
        with tempfile.TemporaryDirectory(prefix="ruff-fix-status-test-") as tmp:
            executable = Path(tmp) / "ruff"
            executable.write_text(
                '#!/bin/sh\ncase "$1" in\n'
                'format) exit "$FORMAT_EXIT";;\ncheck) exit "$CHECK_EXIT";;\nesac\n'
            )
            executable.chmod(0o755)
            for format_exit, check_exit, expected in ((0, 0, 0), (0, 1, 0), (2, 0, 2), (0, 2, 2)):
                with self.subTest(format_exit=format_exit, check_exit=check_exit):
                    environment = os.environ | {
                        "PATH": f"{tmp}:{os.environ['PATH']}",
                        "RUNNER_TEMP": tmp,
                        "FORMAT_EXIT": str(format_exit),
                        "CHECK_EXIT": str(check_exit),
                    }
                    result = subprocess.run(
                        ["bash", "-e", "-o", "pipefail", "-c", step["run"]],
                        cwd=tmp,
                        env=environment,
                        capture_output=True,
                        text=True,
                    )
                    self.assertEqual(result.returncode, expected)

    def test_bootstrap_and_runtime_use_same_manifest(self):
        """Reject detached bootstrap pins and installs from target manifests."""
        for name in ("python-check", "python-fix", "cmake-format-check", "cmake-format-fix"):
            workflow = yaml.safe_load((ROOT / f".github/workflows/{name}.yaml").read_text())
            for job in workflow["jobs"].values():
                steps = job.get("steps", [])
                installs = [
                    step
                    for step in steps
                    if step.get("uses", "").startswith("astral-sh/setup-uv@")
                ]
                if not installs:
                    continue
                with self.subTest(workflow=name, job=job.get("name")):
                    self.assertEqual(
                        installs[0]["with"]["version-file"],
                        "workflow-tools/.github/format-tools/pyproject.toml",
                    )
                    self.assertEqual(
                        installs[0]["with"]["working-directory"], "${{ runner.temp }}"
                    )
                    self.assertNotIn("version", installs[0]["with"])
                    commands = "\n".join(step.get("run", "") for step in steps)
                    self.assertIn("--locked", commands)
                    self.assertIn("--no-build", commands)
                    self.assertIn("$RUNNER_TEMP/workflow-tools/.github/format-tools", commands)
                    self.assertNotIn("requirements-lint.txt", commands)
                    self.assertNotIn("uv tool install", commands)
                    checkout = next(
                        step
                        for step in steps
                        if step.get("with", {}).get("path") == "workflow-tools"
                    )
                    self.assertEqual(checkout["with"]["ref"], "${{ job.workflow_sha }}")
                    self.assertEqual(
                        checkout["with"]["repository"], "${{ job.workflow_repository }}"
                    )
                    self.assertIs(checkout["with"]["persist-credentials"], False)

    def test_tooling_checkout_is_relocated_before_target_checkout(self):
        """Keep trusted tooling outside the caller-controlled workspace."""
        workflows = (
            "python-check",
            "python-fix",
            "cmake-format-check",
            "cmake-format-fix",
            "markdown-fix",
            "yaml-fix",
        )
        for name in workflows:
            workflow = yaml.safe_load((ROOT / f".github/workflows/{name}.yaml").read_text())
            for job in workflow["jobs"].values():
                steps = job.get("steps", [])
                tooling = next(
                    (
                        index
                        for index, step in enumerate(steps)
                        if step.get("with", {}).get("path") == "workflow-tools"
                    ),
                    None,
                )
                if tooling is None:
                    continue
                target = next(
                    (
                        index
                        for index, step in enumerate(steps)
                        if step.get("with", {}).get("path")
                        == "${{ needs.setup.outputs.checkout_path }}"
                    ),
                    None,
                )
                if target is None:
                    continue
                relocated = next(
                    (
                        index
                        for index, step in enumerate(steps)
                        if step.get("name") == "Move trusted workflow tools outside the workspace"
                    ),
                    None,
                )
                self.assertIsNotNone(relocated, msg=name)
                if relocated is None:
                    continue
                self.assertLess(tooling, relocated, msg=name)
                self.assertLess(relocated, target, msg=name)
                checkout = steps[tooling]["with"]
                self.assertEqual(checkout["path"], "workflow-tools")
                self.assertEqual(checkout["repository"], "${{ job.workflow_repository }}")
                self.assertEqual(checkout["ref"], "${{ job.workflow_sha }}")
                self.assertEqual(
                    steps[relocated]["run"],
                    'mv "$GITHUB_WORKSPACE/workflow-tools" "$RUNNER_TEMP/workflow-tools"',
                )
                self.assertFalse(
                    any(step.get("name", "").startswith("Exclude ") for step in steps)
                )

    def test_node_installs_use_the_tool_checkout(self):
        """Keep npm ci anchored to the locked workflow-tool package."""
        for name in ("markdown-fix", "yaml-fix"):
            workflow = yaml.safe_load((ROOT / f".github/workflows/{name}.yaml").read_text())
            job = "apply_fixes" if name == "markdown-fix" else "apply_yaml_fixes"
            steps = workflow["jobs"][job]["steps"]
            install = next(step for step in steps if "npm ci" in step.get("run", ""))
            self.assertEqual(
                install["working-directory"],
                "${{ runner.temp }}/workflow-tools/.github/format-tools",
            )

    def test_clang_tidy_validator_is_outside_source_checkout(self):
        """Keep the trusted validator separate from the selected source tree."""
        workflow = yaml.safe_load((ROOT / ".github/workflows/clang-tidy-fix.yaml").read_text())
        steps = workflow["jobs"]["apply_tidy_fixes"]["steps"]
        tooling = next(
            index
            for index, step in enumerate(steps)
            if step.get("with", {}).get("path") == "workflow-tools"
        )
        relocated = next(
            index
            for index, step in enumerate(steps)
            if step.get("name") == "Move trusted workflow tools outside the workspace"
        )
        source = next(
            index
            for index, step in enumerate(steps)
            if step.get("name") == "Checkout reviewed source snapshot"
        )
        validation = next(
            step for step in steps if step.get("name") == "Validate and apply replacements"
        )
        self.assertLess(tooling, relocated)
        self.assertLess(relocated, source)
        self.assertIn(
            "$RUNNER_TEMP/workflow-tools/scripts/validate_clang_tidy_fixes.py", validation["run"]
        )

    def test_clang_tidy_tool_relocation_executes_before_source_checkout(self):
        """Exercise relocation without running the validator or selected source."""
        workflow = yaml.safe_load((ROOT / ".github/workflows/clang-tidy-fix.yaml").read_text())
        steps = workflow["jobs"]["apply_tidy_fixes"]["steps"]
        tooling = next(
            index
            for index, step in enumerate(steps)
            if step.get("with", {}).get("path") == "workflow-tools"
        )
        source = next(
            index
            for index, step in enumerate(steps)
            if step.get("name") == "Checkout reviewed source snapshot"
        )
        with tempfile.TemporaryDirectory(prefix="clang-tidy-relocation-test-") as tmp:
            root = Path(tmp)
            workspace = root / "workspace"
            runner_temp = root / "runner-temp"
            validator = workspace / "workflow-tools/scripts/validate_clang_tidy_fixes.py"
            validator.parent.mkdir(parents=True)
            validator.write_text("sentinel only\n")
            runner_temp.mkdir()
            environment = {
                "PATH": os.environ["PATH"],
                "HOME": tmp,
                "GITHUB_WORKSPACE": str(workspace),
                "RUNNER_TEMP": str(runner_temp),
            }
            for step in steps[tooling + 1 : source]:
                if "run" in step:
                    subprocess.run(
                        ["bash", "-e", "-c", step["run"]],
                        cwd=workspace,
                        env=environment,
                        check=True,
                        capture_output=True,
                        text=True,
                    )
            self.assertFalse((workspace / "workflow-tools").exists())
            self.assertEqual(
                (runner_temp / "workflow-tools/scripts/validate_clang_tidy_fixes.py").read_text(),
                "sentinel only\n",
            )

    def test_python_fix_checks_out_the_resolved_source_with_read_token(self):
        """Bind fix checkout identity to the validated immutable snapshot."""
        workflow = yaml.safe_load((ROOT / ".github/workflows/python-fix.yaml").read_text())
        steps = workflow["jobs"]["apply_fixes"]["steps"]
        checkout = next(
            step
            for step in steps
            if step.get("with", {}).get("path") == "${{ needs.setup.outputs.checkout_path }}"
        )
        self.assertEqual(checkout["with"]["ref"], "${{ needs.setup.outputs.source_sha }}")
        self.assertEqual(checkout["with"]["repository"], "${{ needs.setup.outputs.source_repo }}")
        self.assertEqual(checkout["with"]["token"], "${{ github.token }}")
        self.assertIs(checkout["with"]["persist-credentials"], False)

    def test_clang_tidy_fix_disables_persistent_caches(self):
        """Prevent workflow_dispatch CMake execution from writing reusable caches."""
        workflow = yaml.safe_load((ROOT / ".github/workflows/clang-tidy-fix.yaml").read_text())
        self.assertEqual(workflow["cache-mode"], "none")

    def test_relevance_filter_covers_tooling_contract_inputs(self):
        """Run tooling checks when their workflow and version inputs change."""
        workflow = yaml.safe_load((ROOT / ".github/workflows/python-check.yaml").read_text())
        setup = next(
            step
            for step in workflow["jobs"]["setup"]["steps"]
            if step.get("uses", "").startswith("Framework-R-D/action-workflow-setup@")
        )
        globs = set(setup["with"]["include-globs"].splitlines())
        self.assertTrue(
            {
                ".github/workflows/**",
                ".github/actionlint.yaml",
                ".github/dependabot.yml",
                ".pre-commit-config.yaml",
            }.issubset(globs)
        )

    def test_actionlint_ignores_only_unsupported_workflow_identity_fields(self):
        """Keep actionlint's stale context schema exception narrowly scoped."""
        config = yaml.safe_load((ROOT / ".github/actionlint.yaml").read_text())
        ignores = config["paths"][".github/{workflows,actions}/**/*.y{a,}ml"]["ignore"]
        self.assertEqual(
            ignores,
            [
                'property "workflow_repository" is not defined in object type',
                'property "workflow_sha" is not defined in object type',
            ],
        )

    def test_ci_manifest_updates_are_grouped_and_hooks_update_weekly(self):
        """Group npm/uv manifests but keep pre-commit revisions independent."""
        config = yaml.safe_load((ROOT / ".github/dependabot.yml").read_text())
        self.assertEqual(
            config["multi-ecosystem-groups"]["format-tools"]["schedule"]["interval"],
            "weekly",
        )
        updates = {
            update["package-ecosystem"]: update
            for update in config["updates"]
            if update["package-ecosystem"] in {"npm", "uv", "pre-commit"}
        }
        self.assertEqual(set(updates), {"npm", "uv", "pre-commit"})
        for ecosystem in ("npm", "uv"):
            update = updates[ecosystem]
            self.assertEqual(update["multi-ecosystem-group"], "format-tools")
            self.assertEqual(update["patterns"], ["*"])
            self.assertNotIn("schedule", update)
        self.assertEqual(updates["pre-commit"]["schedule"]["interval"], "weekly")
        self.assertNotIn("multi-ecosystem-group", updates["pre-commit"])

    def test_lint_configuration_is_from_workflow_snapshot(self):
        """Do not load target-controlled plugins or lint configuration."""
        for name in ("python-check", "python-fix"):
            content = (ROOT / f".github/workflows/{name}.yaml").read_text()
            self.assertIn("$RUNNER_TEMP/workflow-tools/pyproject.toml", content)
            self.assertNotIn("$GITHUB_WORKSPACE/workflow-tools/pyproject.toml", content)

    def test_untrusted_formatter_workflows_disable_uv_cache(self):
        """Prevent source-processing jobs from writing reusable uv caches."""
        for name in ("python-fix", "cmake-format-fix"):
            workflow = yaml.safe_load((ROOT / f".github/workflows/{name}.yaml").read_text())
            uv_steps = [
                step
                for job in workflow["jobs"].values()
                for step in job.get("steps", [])
                if step.get("uses", "").startswith("astral-sh/setup-uv@")
            ]
            with self.subTest(workflow=name):
                self.assertEqual(len(uv_steps), 1)
                self.assertIs(uv_steps[0].get("with", {}).get("enable-cache"), False)

    def test_updater_owns_consumed_lock(self):
        """Verify that exact direct dependencies agree with the maintained lock."""
        updates = yaml.safe_load((ROOT / ".github/dependabot.yml").read_text())["updates"]
        self.assertTrue(
            any(
                update["package-ecosystem"] == "uv"
                and update["directory"] == "/.github/format-tools"
                for update in updates
            )
        )
        lock = tomllib.loads((TOOLS / "uv.lock").read_text())
        versions = {package["name"]: package["version"] for package in lock["package"]}
        project = tomllib.loads((TOOLS / "pyproject.toml").read_text())
        dependencies = project["project"]["dependencies"] + [
            dependency for group in project["dependency-groups"].values() for dependency in group
        ]
        for dependency in dependencies:
            if "==" in dependency:
                name, version = dependency.split("==")
                self.assertEqual(versions[name.lower().replace("_", "-")], version)
