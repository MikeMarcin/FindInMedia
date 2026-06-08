#!/usr/bin/env python3
"""
Build a single Markdown dump of the FindInMedia project state.

The output is meant to be uploaded to ChatGPT as a project source. It includes
the FindInMedia workspace source, desktop app, tests, helper scripts, and docs
while skipping generated build output, caches, and binary artifacts.
"""

from __future__ import annotations

import argparse
import os
import sys
from dataclasses import dataclass
from datetime import datetime
from pathlib import Path


TEXT_EXTENSIONS = {
    ".c",
    ".cc",
    ".cmake",
    ".cpp",
    ".css",
    ".html",
    ".h",
    ".hpp",
    ".ipp",
    ".js",
    ".json",
    ".jsonc",
    ".md",
    ".mjs",
    ".plist",
    ".rs",
    ".srt",
    ".sh",
    ".slint",
    ".sql",
    ".toml",
    ".ts",
    ".tsx",
    ".txt",
    ".vtt",
    ".xml",
    ".yaml",
    ".yml",
}
TEXT_FILE_NAMES = {
    ".clang-format",
    ".editorconfig",
    ".gitignore",
    "Cargo.lock",
    "CMakeLists.txt",
    "LICENSE",
    "Makefile",
    "NOTICE",
    "README",
}
ALWAYS_SKIP_DIRS = {
    ".git",
    ".pytest_cache",
    "__pycache__",
}
GENERATED_SKIP_DIRS = {
    ".cache",
    ".next",
    ".slint",
    ".tauri",
    ".turbo",
    ".vite",
    "artifacts",
    "build",
    "coverage",
    "debug",
    "dist",
    "node_modules",
    "target",
    "verification",
}
SKIP_FILE_NAMES = {
    ".DS_Store",
    "compile_commands.json",
}


@dataclass(frozen=True)
class DumpFile:
    path: Path
    rel_path: str
    kind: str


def parse_args() -> argparse.Namespace:
    repo_root = Path(__file__).resolve().parents[1]

    parser = argparse.ArgumentParser(
        description="Create a single Markdown source dump for FindInMedia."
    )
    parser.add_argument(
        "--root",
        type=Path,
        default=repo_root,
        help="Repository root. Defaults to the parent of this script's directory.",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=Path("artifacts/findinmedia_project_source.md"),
        help="Output Markdown file, relative to --root unless absolute.",
    )
    parser.add_argument(
        "--stdout",
        action="store_true",
        help="Write the dump to stdout instead of --output.",
    )
    parser.add_argument(
        "--include-generated",
        action="store_true",
        help="Include generated directories that are skipped by default.",
    )
    return parser.parse_args()


def resolve_under(base: Path, path: Path) -> Path:
    if path.is_absolute():
        return path.resolve()
    return (base / path).resolve()


def rel_path(path: Path, root: Path) -> str:
    try:
        return path.relative_to(root).as_posix()
    except ValueError:
        return path.as_posix()


def is_skipped(
    path: Path,
    root: Path,
    include_generated: bool,
    exclude_paths: set[Path],
) -> bool:
    if path.resolve() in exclude_paths:
        return True

    try:
        parts = path.relative_to(root).parts
    except ValueError:
        parts = path.parts

    skip_dirs = set(ALWAYS_SKIP_DIRS)
    if not include_generated:
        skip_dirs.update(GENERATED_SKIP_DIRS)

    return any(part in skip_dirs for part in parts) or path.name in SKIP_FILE_NAMES


def is_text_source(path: Path) -> bool:
    return path.suffix.lower() in TEXT_EXTENSIONS or path.name in TEXT_FILE_NAMES


def classify(path: Path, root: Path) -> str:
    try:
        parts = path.relative_to(root).parts
    except ValueError:
        return "source"

    if not parts:
        return "source"

    top = parts[0]
    if top == "apps":
        return "desktop-app"
    if top == "crates":
        return "crate"
    if top == "docs":
        return "docs"
    if top == "scripts":
        return "script"
    if top == "tests":
        return "test"
    if top == "tools":
        return "tool"
    if top == ".vscode":
        return "editor-config"
    if path.name == "Cargo.lock":
        return "lockfile"
    if path.name == "README.md":
        return "docs"
    if path.name in {".gitignore", "Cargo.toml"}:
        return "workspace-config"
    return "project"


def read_text(path: Path) -> str:
    return path.read_text(encoding="utf-8", errors="replace")


def discover_findinmedia_files(
    root: Path,
    include_generated: bool,
    exclude_paths: set[Path],
) -> list[Path]:
    files: list[Path] = []
    for current_dir, dirnames, filenames in os.walk(root):
        current_path = Path(current_dir)
        dirnames[:] = [
            dirname
            for dirname in dirnames
            if not is_skipped(
                current_path / dirname,
                root,
                include_generated,
                exclude_paths,
            )
        ]

        for filename in filenames:
            path = current_path / filename
            if is_skipped(path, root, include_generated, exclude_paths):
                continue
            if is_text_source(path):
                files.append(path.resolve())

    preferred_front = [
        "README.md",
        "Cargo.toml",
        "Cargo.lock",
        ".gitignore",
        ".vscode/extensions.json",
        ".vscode/settings.json",
        ".vscode/tasks.json",
        ".vscode/launch.json",
        "apps/desktop/Cargo.toml",
        "apps/desktop/build.rs",
        "crates/fim-core/Cargo.toml",
        "crates/fim-core/src/lib.rs",
    ]
    file_set = set(files)
    ordered: list[Path] = []
    seen: set[Path] = set()

    for rel in preferred_front:
        path = (root / rel).resolve()
        if path in file_set and path not in seen:
            ordered.append(path)
            seen.add(path)

    for path in sorted(file_set - seen, key=lambda p: rel_path(p, root)):
        ordered.append(path)

    return ordered


def language_for(path: Path) -> str:
    suffix = path.suffix.lower()
    return {
        ".c": "c",
        ".cc": "cpp",
        ".cmake": "cmake",
        ".cpp": "cpp",
        ".css": "css",
        ".h": "cpp",
        ".hpp": "cpp",
        ".html": "html",
        ".ipp": "cpp",
        ".js": "javascript",
        ".json": "json",
        ".jsonc": "jsonc",
        ".md": "markdown",
        ".mjs": "javascript",
        ".plist": "xml",
        ".rs": "rust",
        ".srt": "text",
        ".sh": "bash",
        ".slint": "slint",
        ".sql": "sql",
        ".toml": "toml",
        ".ts": "typescript",
        ".tsx": "tsx",
        ".vtt": "text",
        ".xml": "xml",
        ".yaml": "yaml",
        ".yml": "yaml",
    }.get(suffix, "text")


def fence_for(text: str) -> str:
    longest = 0
    current = 0
    for char in text:
        if char == "`":
            current += 1
            longest = max(longest, current)
        else:
            current = 0
    return "`" * max(3, longest + 1)


def line_count(text: str) -> int:
    if not text:
        return 0
    return text.count("\n") + (0 if text.endswith("\n") else 1)


def render_dump(files: list[DumpFile], root: Path) -> str:
    generated_at = datetime.now().astimezone().isoformat(timespec="seconds")
    total_bytes = sum(file.path.stat().st_size for file in files)
    counts_by_kind: dict[str, int] = {}
    for file in files:
        counts_by_kind[file.kind] = counts_by_kind.get(file.kind, 0) + 1
    kind_summary = ", ".join(
        f"{kind}: {count}" for kind, count in sorted(counts_by_kind.items())
    )

    lines: list[str] = [
        "# FindInMedia Project Source",
        "",
        f"Generated: {generated_at}",
        f"Repository root: `{root}`",
        f"Included files: {len(files)} ({kind_summary})",
        f"Included bytes: {total_bytes}",
        "",
        "This dump is intended for ChatGPT project sources. It contains the current",
        "FindInMedia source state while excluding generated build output, caches, and",
        "binary artifacts.",
        "",
        "## File Manifest",
        "",
        "```text",
    ]

    for file in files:
        lines.append(f"{file.rel_path} [{file.kind}]")
    lines.extend(["```", "", "## Files", ""])

    for file in files:
        text = read_text(file.path)
        fence = fence_for(text)
        language = language_for(file.path)
        lines.extend(
            [
                f"### {file.rel_path}",
                "",
                f"Kind: `{file.kind}`",
                f"Lines: {line_count(text)}",
                "",
                f"{fence}{language}",
                text.rstrip(),
                fence,
                "",
            ]
        )

    return "\n".join(lines)


def main() -> int:
    args = parse_args()
    root = args.root.resolve()
    output = resolve_under(root, args.output)

    if not root.exists() or not root.is_dir():
        print(f"error: repository root not found: {root}", file=sys.stderr)
        return 2

    if not (root / "Cargo.toml").exists():
        print(f"error: expected FindInMedia Cargo.toml under: {root}", file=sys.stderr)
        return 2

    exclude_paths = {output.resolve()}
    source_paths = discover_findinmedia_files(
        root=root,
        include_generated=args.include_generated,
        exclude_paths=exclude_paths,
    )
    if not source_paths:
        print(f"error: no FindInMedia source files found under {root}", file=sys.stderr)
        return 2

    files = [
        DumpFile(path=path, rel_path=rel_path(path, root), kind=classify(path, root))
        for path in source_paths
    ]
    dump = render_dump(files, root)

    if args.stdout:
        sys.stdout.write(dump)
        sys.stdout.write("\n")
    else:
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_text(dump + "\n", encoding="utf-8")
        print(f"wrote {output}")
        print(f"included {len(files)} files")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
