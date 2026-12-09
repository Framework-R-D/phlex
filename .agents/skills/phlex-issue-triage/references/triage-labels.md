# Phlex Triage Labels

| Skill role | GitHub label | Meaning |
| --- | --- | --- |
| `needs-triage` | Unavailable | A maintainer needs to evaluate the issue. |
| `needs-info` | `question` | More information is needed from the reporter. |
| `ready-for-agent` | Unavailable | The issue is specified and ready for an agent. |
| `ready-for-human` | Unavailable | The issue needs human implementation. |
| `wontfix` | `wontfix` | The issue will not be worked on. |

Use the GitHub label column for queries and authorized label changes. The category labels `bug` and `enhancement` keep their existing names.

Label-based queues for `needs-triage`, `ready-for-agent`, and `ready-for-human` require a maintainer to provision labels or approve mappings to existing labels with equivalent meanings. Until then, report these roles as unavailable and triage issues without relying on those labels.

If a mapped label is missing, report that the role cannot be queried or applied. Do not treat it as an empty queue, invent a substitute, or create a label without approval.
