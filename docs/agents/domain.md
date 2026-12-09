# Domain docs

Phlex shares its domain context with [phlex-design](https://github.com/Framework-R-D/phlex-design). In MPD, work through the `srcs/phlex` symlink. Locate the design checkout separately: check `/workspaces/phlex-design` in `phlex-dev`, the MPD root if the companion was placed there, or alongside the framework checkout for a side-by-side layout.

Read the sections relevant to the change from the design checkout or the corresponding upstream files:

- Shared vocabulary: [`doc/appendices/glossary.rst`](https://github.com/Framework-R-D/phlex-design/blob/main/doc/appendices/glossary.rst) and the [core data model in `AGENTS.md`](https://github.com/Framework-R-D/phlex-design/blob/main/AGENTS.md#core-data-model-vocabulary--used-everywhere).
- Design decisions: start with [`design_agreements.md`](https://github.com/Framework-R-D/phlex-design/blob/main/design_agreements.md) and follow relevant topic documents it identifies. Do not assume a separate ADR directory exists.

Use glossary terms in issues, designs, and tests. Before changing domain behavior, architecture, or shared terminology, check the relevant design decisions. Preserve their status and flag conflicts explicitly. If the sources cannot be accessed, report that limitation; if they are accessible but contain no relevant decision, report that separately. Do not create local copies.
