"""Regression tests for PR-aware direct-push alerts without network access."""

from __future__ import annotations

import json
import os
import subprocess
from datetime import datetime
from pathlib import Path

import pytest
import yaml

WORKFLOW_PATH = (
    Path(__file__).resolve().parents[2] / ".github/workflows/guardrail-audit-alert.yaml"
)
REPO = "Framework-R-D/phlex"
SHA = "a" * 40
MERGED_AT = "2026-10-29T16:42:23Z"
PUSH_EPOCH = int(datetime.fromisoformat(MERGED_AT).timestamp())


def _merged_pr(**overrides: object) -> dict[str, object]:
    pr: dict[str, object] = {
        "merged_at": MERGED_AT,
        "merge_commit_sha": SHA,
        "base": {"ref": "main", "repo": {"full_name": REPO}},
    }
    return pr | overrides


def _run_alert(
    tmp_path: Path,
    response: str = "[[]]",
    *,
    gh_exit: int = 0,
    curl_exit: int = 0,
    http_status: int = 200,
    committer: str = "Chris Green",
    actor: str = "greenc-FNAL",
    forced: bool = False,
    pushed_at: str = MERGED_AT,
    run_started_at: str = "",
    message: str = "A commit message",
    slack_url: str = "https://slack.invalid/test-webhook",
) -> tuple[subprocess.CompletedProcess[str], list[str], list[str]]:
    workflow = yaml.safe_load(WORKFLOW_PATH.read_text(encoding="utf-8"))
    script = workflow["jobs"]["slack-alert"]["steps"][0]["run"]
    gh_args = tmp_path / "gh-args"
    curl_args = tmp_path / "curl-args"
    stubs = """
gh() {
  printf '%s\\0' "$@" > "$GH_ARGS_FILE"
  printf '%s\\n' "$GH_RESPONSE"
  return "$GH_EXIT"
}
curl() {
  printf '%s\\0' "$@" > "$CURL_ARGS_FILE"
  printf 'ok\\n%s' "$HTTP_STATUS"
  return "$CURL_EXIT"
}
"""
    result = subprocess.run(
        ["bash", "-c", stubs + script],
        cwd=tmp_path,
        env={
            **os.environ,
            "GH_TOKEN": "test-only",
            "GH_ARGS_FILE": str(gh_args),
            "CURL_ARGS_FILE": str(curl_args),
            "GH_RESPONSE": response,
            "GH_EXIT": str(gh_exit),
            "CURL_EXIT": str(curl_exit),
            "HTTP_STATUS": str(http_status),
            "COMMITTER": committer,
            "ACTOR": actor,
            "FORCED_PUSH": str(forced).lower(),
            "PUSHED_AT": pushed_at,
            "RUN_STARTED_AT": run_started_at,
            "PUSH_SHA": SHA,
            "REPO_NAME": REPO,
            "COMMIT_MSG": message,
            "SLACK_URL": slack_url,
        },
        text=True,
        capture_output=True,
        timeout=10,
    )
    arguments = [
        path.read_text(encoding="utf-8").split("\0")[:-1] if path.exists() else []
        for path in (gh_args, curl_args)
    ]
    return result, arguments[0], arguments[1]


def test_workflow_keeps_opt_in_and_read_only_permissions() -> None:
    """Run only when enabled, without bot exemptions or repository checkout."""
    workflow = yaml.safe_load(WORKFLOW_PATH.read_text(encoding="utf-8"))
    job = workflow["jobs"]["slack-alert"]
    assert job["if"] == "vars.GUARDRAIL_AUDIT_ALERT_ENABLED == 'true'"
    assert job["permissions"] == {"pull-requests": "read"}
    assert all("uses" not in step for step in job["steps"])
    assert job["steps"][0]["env"]["GH_TOKEN"] == "${{ secrets.GITHUB_TOKEN }}"
    assert job["steps"][0]["env"]["PUSHED_AT"] == "${{ github.event.repository.pushed_at }}"
    assert "github.run_started_at" not in WORKFLOW_PATH.read_text(encoding="utf-8")


@pytest.mark.parametrize("committer", ["GitHub", "Chris Green", "github-actions[bot]"])
def test_pr_merge_does_not_alert(tmp_path: Path, committer: str) -> None:
    """Merge, squash, and rebase results are accepted regardless of committer name."""
    result, gh_args, curl_args = _run_alert(
        tmp_path, json.dumps([[_merged_pr()]]), committer=committer
    )
    assert result.returncode == 0, result.stderr
    assert gh_args == ["api", "--paginate", "--slurp", f"repos/{REPO}/commits/{SHA}/pulls"]
    assert curl_args == []


def test_merged_pr_on_later_page_does_not_alert(tmp_path: Path) -> None:
    """Search all API pages rather than only the first association."""
    result, _, curl_args = _run_alert(tmp_path, json.dumps([[], [_merged_pr()]]))
    assert result.returncode == 0, result.stderr
    assert curl_args == []


@pytest.mark.parametrize(
    "prs",
    [
        [],
        [_merged_pr(merged_at=None, state="open")],
        [_merged_pr(merged_at=None, state="closed")],
        [_merged_pr(merge_commit_sha="b" * 40)],
        [_merged_pr(merge_commit_sha=None)],
        [_merged_pr(base={"ref": "release", "repo": {"full_name": REPO}})],
        [_merged_pr(base={"ref": "main", "repo": {"full_name": "someone/phlex"}})],
    ],
    ids=["no-pr", "open-pr", "closed-pr", "different-sha", "missing-sha", "branch", "repo"],
)
def test_unmatched_push_alerts(tmp_path: Path, prs: list[dict[str, object]]) -> None:
    """Only an exact merged PR into this repository's main suppresses an alert."""
    result, _, curl_args = _run_alert(tmp_path, json.dumps([prs]), committer="GitHub")
    assert result.returncode == 0, result.stderr
    assert "--data" in curl_args


def test_direct_dependabot_push_alerts(tmp_path: Path) -> None:
    """Bot identity alone must not exempt a direct push."""
    result, _, curl_args = _run_alert(tmp_path, actor="dependabot[bot]")
    assert result.returncode == 0, result.stderr
    assert "--data" in curl_args


def test_force_push_of_old_merge_alerts(tmp_path: Path) -> None:
    """An old PR association cannot exempt a forced branch update."""
    result, gh_args, curl_args = _run_alert(
        tmp_path, json.dumps([[_merged_pr()]]), forced=True, pushed_at="", gh_exit=1
    )
    assert result.returncode == 0, result.stderr
    assert gh_args == []
    assert "--data" in curl_args


@pytest.mark.parametrize("response,gh_exit", [("[[]]", 1), ("invalid-json", 0)])
def test_lookup_errors_fail_without_false_alert(
    tmp_path: Path, response: str, gh_exit: int
) -> None:
    """Do not interpret API or JSON failures as evidence of a direct push."""
    result, _, curl_args = _run_alert(tmp_path, response, gh_exit=gh_exit)
    assert result.returncode != 0
    assert curl_args == []


def test_payload_is_valid_json_and_does_not_execute_commit_text(tmp_path: Path) -> None:
    """Quotes, newlines, and shell expressions stay literal in the Slack message."""
    message = 'Quoted "text", backslash \\ and newline\n`$(touch injected)`'
    result, _, curl_args = _run_alert(tmp_path, message=message)
    assert result.returncode == 0, result.stderr
    payload = json.loads(curl_args[curl_args.index("--data") + 1])
    assert f"*Repo:* `{REPO}`" in payload["text"]
    assert "*Actor:* `@greenc-FNAL`" in payload["text"]
    assert f"*Commit:* `{message}`" in payload["text"]
    assert not (tmp_path / "injected").exists()


def test_slack_delivery_failure_fails_job(tmp_path: Path) -> None:
    """HTTP failures must not leave a successful notification job."""
    result, _, curl_args = _run_alert(tmp_path, curl_exit=22)
    assert "--fail-with-body" in curl_args
    assert result.returncode == 22


@pytest.mark.parametrize("response", ["[[]]", json.dumps([[_merged_pr()]])])
def test_missing_webhook_fails_before_processing(tmp_path: Path, response: str) -> None:
    """Reject missing configuration even when the push would earn a PR exemption."""
    result, gh_args, curl_args = _run_alert(tmp_path, response, slack_url="")
    assert result.returncode != 0
    assert "SLACK_WEBHOOK_URL is not configured" in result.stderr
    assert gh_args == []
    assert curl_args == []


@pytest.mark.parametrize(
    "delta,alerts",
    [(-61, True), (-60, False), (0, False), (60, False), (61, True), (600, True), (86400, True)],
)
def test_event_time_window(tmp_path: Path, delta: int, alerts: bool) -> None:
    """Accept epoch times and distinguish stale restorations using event time."""
    result, _, curl_args = _run_alert(
        tmp_path, json.dumps([[_merged_pr()]]), pushed_at=str(PUSH_EPOCH + delta)
    )
    assert result.returncode == 0, result.stderr
    assert bool(curl_args) == alerts


@pytest.mark.parametrize("delay", [960, 86400])
def test_runner_delays_and_reruns_do_not_change_classification(tmp_path: Path, delay: int) -> None:
    """A delayed runner or later rerun still uses the original push timestamp."""
    result, _, curl_args = _run_alert(
        tmp_path, json.dumps([[_merged_pr()]]), run_started_at=str(PUSH_EPOCH + delay)
    )
    assert result.returncode == 0, result.stderr
    assert curl_args == []


@pytest.mark.parametrize("pushed_at", ["", "null", "invalid"])
def test_missing_or_invalid_event_time_alerts(tmp_path: Path, pushed_at: str) -> None:
    """Missing correlation evidence must not silently suppress an alert."""
    result, gh_args, curl_args = _run_alert(
        tmp_path, json.dumps([[_merged_pr()]]), pushed_at=pushed_at
    )
    assert result.returncode == 0, result.stderr
    assert "::warning::" in result.stdout
    assert gh_args == []
    assert "--data" in curl_args


@pytest.mark.parametrize("http_status", [204, 301, 302, 307, 308, 400])
def test_slack_rejects_non_200_responses(tmp_path: Path, http_status: int) -> None:
    """Do not treat redirects or unexpected success statuses as delivery."""
    result, _, curl_args = _run_alert(tmp_path, http_status=http_status)
    assert result.returncode != 0
    assert f"Slack webhook returned HTTP {http_status}; expected HTTP 200" in result.stdout
    assert "--write-out" in curl_args
    assert "--location" not in curl_args
