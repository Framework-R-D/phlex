# Domain docs

Phlex has one shared domain context in the `phlex-design` repository.
In an MPD workspace, `srcs/phlex` is the framework checkout and
`phlex-design/` is at the workspace root. Use the `srcs/phlex` symlink
path rather than its resolved target.

From the MPD workspace root, use these paths:

- Design guidance and ADR storage rules: `phlex-design/AGENTS.md`.
- Shared domain vocabulary: `phlex-design/GLOSSARY.md`.
- Decisions relevant to the work: `phlex-design/adr/`.

For side-by-side checkouts, the same design files are under
`../phlex-design/` relative to the framework repository root.

Use glossary terms in issues, designs, and tests. Read relevant ADRs
before changing behavior, preserve their status, and flag conflicts
explicitly. Keep the glossary and ADRs in `phlex-design`; do not create
local copies. If the companion checkout is unavailable, note that the
design sources could not be checked.
