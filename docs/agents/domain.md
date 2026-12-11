# Domain docs

Phlex shares its domain context with [phlex-design](https://github.com/Framework-R-D/phlex-design). In MPD, work through the `srcs/phlex` symlink. Locate the design checkout separately: check `/workspaces/phlex-design` in `phlex-dev`, the MPD root if the companion was placed there, or alongside the framework checkout for a side-by-side layout.

Follow the design repository's root `AGENTS.md`, or use the [upstream design index](https://github.com/Framework-R-D/phlex-design/blob/main/AGENTS.md) if no checkout is available. Do not assume the client loaded a sibling repository's instructions. Use the index to find the glossary for terminology, the agreed design documentation, and relevant ADRs. Use the dated design agreements ledger to locate primary sources, not as a substitute for them.

Before relying on a local checkout as current guidance, check its revision against upstream `main`. If they differ, check the relevant files at upstream `main` and distinguish topic-branch material from agreed design. Record the revision you consulted when citing design evidence.

Use glossary terms in issues, designs, and tests. Before changing domain behavior, architecture, or shared terminology, check the relevant design decisions. Preserve their status and flag conflicts explicitly. If the sources cannot be accessed, report that limitation; if they are accessible but contain no relevant decision, report that separately. Do not create local copies.
