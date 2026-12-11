#!/usr/bin/env python3
"""Check and fix missing header guards and enforce their naming convention."""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

# ROOT selection inputs contain tool directives, not ordinary header declarations.
LINKDEF_SUFFIXES = ("LinkDef.h", "Linkdef.h", "linkdef.h")

PRAGMA_ONCE = re.compile(
    r"^[ \t]*#[ \t]*pragma[ \t]+once[ \t]*(?://[^\n]*|/\*[^\n]*\*/[ \t]*)?(?:\n|$)",
    re.MULTILINE,
)


def normalize_guard_component(component: str) -> str:
    """Convert a path component to a non-reserved macro identifier token.

    Returns:
        The normalized preprocessor identifier component.
    """
    normalized = re.sub(r"[^A-Z0-9_]", "_", component.upper())
    normalized = re.sub(r"_+", "_", normalized)
    if not normalized or not normalized[0].isalpha():
        return f"FILE_{normalized}" if normalized else "FILE"
    return normalized


def compute_expected_guard(file_path: Path, root: Path) -> str:
    """Compute expected guard macro: X_Y_HEADER_EXT.

    Returns:
        The expected header guard macro name.
    """
    rel = file_path.relative_to(root)
    # Include directory components only; a top-level header has none.
    parts = [normalize_guard_component(part) for part in rel.parts[:-1]]
    parts.extend([normalize_guard_component(rel.stem), normalize_guard_component(rel.suffix[1:])])
    return "_".join(parts)


def leading_comment_lines(content: str) -> int:
    """Count lines before the first token, ignoring whitespace and leading comments.

    Returns:
        The number of lines before the first non-comment token.
    """
    prefix = re.match(r"(?:\s+|//[^\n]*(?:\n|$)|/\*.*?\*/)*", content, re.DOTALL)
    assert prefix is not None
    return prefix.group().count("\n")


def check_header_guard(file_path: Path, root: Path) -> tuple[bool, str | None]:
    """Check if header guard is correct.

    Returns:
        A pair containing validity and the expected guard when invalid.
    """
    if file_path.name.endswith(LINKDEF_SUFFIXES):
        return True, None

    content = file_path.read_text(encoding="utf-8")
    lines = content.splitlines(keepends=True)

    expected = compute_expected_guard(file_path, root)

    if PRAGMA_ONCE.search(content):
        return False, expected

    ifndef_idx = define_idx = None
    ifndef_macro = define_macro = endif_macro = None

    for i in range(leading_comment_lines(content), len(lines)):
        if m := re.match(r"#ifndef\s+(\S+)\s*$", lines[i]):
            ifndef_idx, ifndef_macro = i, m.group(1)
        elif m := re.match(r"#define\s+(.+?)\s*$", lines[i]):
            define_idx, define_macro = i, m.group(1)
            break

    for i in range(len(lines) - 1, -1, -1):
        line = lines[i].strip()
        if line.startswith("#endif"):
            if m := re.match(r"#endif\s*//\s*(\S+)\s*$", lines[i]):
                endif_macro = m.group(1)
            break

    if ifndef_idx is None or define_idx is None:
        return False, expected

    if ifndef_macro == define_macro == endif_macro == expected:
        return True, None

    return False, expected


def fix_header_guard(file_path: Path, root: Path) -> bool:
    """Fix header guard.

    Returns:
        Whether the file was modified.
    """
    if file_path.name.endswith(LINKDEF_SUFFIXES):
        return False

    content = file_path.read_text(encoding="utf-8")
    content, pragma_count = PRAGMA_ONCE.subn("", content)
    lines = content.splitlines(keepends=True)

    expected = compute_expected_guard(file_path, root)

    ifndef_idx = define_idx = endif_idx = None

    for i in range(leading_comment_lines(content), len(lines)):
        if re.match(r"#ifndef\s+\S+\s*$", lines[i]):
            ifndef_idx = i
        elif re.match(r"#define\s+.+\s*$", lines[i]):
            define_idx = i
            break

    for i in range(len(lines) - 1, -1, -1):
        line = lines[i].strip()
        if line.startswith("#endif"):
            endif_idx = i
            break

    if ifndef_idx is None or define_idx is None:
        if content and not content.endswith("\n"):
            content += "\n"
        file_path.write_text(
            f"#ifndef {expected}\n#define {expected}\n\n{content}\n#endif // {expected}\n",
            encoding="utf-8",
        )
        return True

    modified = pragma_count > 0
    if lines[ifndef_idx] != f"#ifndef {expected}\n":
        lines[ifndef_idx] = f"#ifndef {expected}\n"
        modified = True
    if lines[define_idx] != f"#define {expected}\n":
        lines[define_idx] = f"#define {expected}\n"
        modified = True
    if endif_idx is not None and lines[endif_idx] != f"#endif // {expected}\n":
        lines[endif_idx] = f"#endif // {expected}\n"
        modified = True

    if modified:
        file_path.write_text("".join(lines), encoding="utf-8")
    return modified


def _is_safe_header_path(file_path: Path, root: Path) -> bool:
    """Require every path component to remain a regular path under the source root.

    Returns:
        Whether the path identifies a file under the root without symlink components.
    """
    try:
        relative_path = file_path.relative_to(root)
    except ValueError:
        return False
    current = root
    for part in relative_path.parts:
        current /= part
        if current.is_symlink():
            return False
    return current.is_file()


def main() -> None:
    """Check or fix header guards in C++ header files."""
    parser = argparse.ArgumentParser(description="Check/fix header guards")
    parser.add_argument("paths", nargs="+", help="Files or directories")
    parser.add_argument("--check", action="store_true", help="Check only")
    parser.add_argument("--root", type=Path, default=Path.cwd(), help="Root path")
    args = parser.parse_args()

    root = args.root.resolve()
    bad_files = []

    for arg in args.paths:
        path = Path(arg)
        if path.is_symlink():
            continue
        path = path.resolve()
        if not path.is_relative_to(root):
            continue
        files = [path] if path.is_file() else [*path.rglob("*.hpp"), *path.rglob("*.h")]
        for f in files:
            if f.suffix not in {".hpp", ".h"} or not _is_safe_header_path(f, root):
                continue
            if args.check:
                valid, expected = check_header_guard(f, root)
                if not valid:
                    bad_files.append((f, expected))
            else:
                if fix_header_guard(f, root):
                    bad_files.append((f, None))

    if args.check:
        if bad_files:
            print(f"Found {len(bad_files)} files with incorrect guards:")
            for f, expected in bad_files:
                print(f"  {f.relative_to(root)}: expected {expected}")
            sys.exit(1)
        print("All header guards are correct.")
    else:
        if bad_files:
            print(f"Fixed {len(bad_files)} files:")
            for f, _ in bad_files:
                print(f"  {f.relative_to(root)}")
        else:
            print("No header guards needed fixing.")


if __name__ == "__main__":
    main()
