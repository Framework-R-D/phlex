# Phlex Triage Labels

| Skill role | GitHub label | Meaning |
| --- | --- | --- |
| `needs-triage` | `needs-triage` | A maintainer needs to evaluate and triage the issue. |
| `needs-info` | `question` | More information is needed from the reporter. |
| `ready-for-agent` | `ready-for-agent` | The issue is sufficiently specified and ready for an automated agent to implement. |
| `ready-for-human` | `ready-for-human` | The issue is ready for implementation and requires a human contributor. |
| `wontfix` | `wontfix` | The issue will not be worked on. |

Use the GitHub label column for issue queries and authorized label changes in `Framework-R-D/phlex`. The category labels `bug` and `enhancement` describe the kind of issue, independently of its triage state. Dependabot's `dependencies` and `github_actions` labels categorize pull requests and do not indicate issue readiness.

`needs-triage` is a label signal, not a complete intake queue. The Phlex intake workflow adds new issues to the project without applying the label. Check project intake or recent open issues as well when looking for untriaged work.

Check the target repository's labels before querying or applying a role there. Report any mismatch rather than substituting a label or presenting an invalid query as an empty queue.
