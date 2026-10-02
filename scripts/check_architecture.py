#!/usr/bin/env python3
"""Keep actual source dependencies inside their architectural owners."""
from pathlib import Path
import re
import sys

root = Path(__file__).resolve().parents[1]
errors = []
for path in (root / "src/core").rglob("*"):
    if path.suffix not in (".hpp", ".cpp"):
        continue
    source = path.read_text()
    for forbidden in (
        r"#\s*include\s*[<\"](?:Q[A-Z]|Qt|sqlite|filesystem|fstream|thread|future|chrono|random|stop_token)",
        r"\b(?:getenv|system|popen|time|clock|sqlite3_\w+)\s*\(",
    ):
        if re.search(forbidden, source):
            errors.append(f"{path.relative_to(root)}: effect dependency in deterministic core")
for path in (root / "src/adapters/qt").rglob("*"):
    if path.suffix not in (".hpp", ".cpp"):
        continue
    source = path.read_text()
    if re.search(r"\b(?:QProcess|QFile\b|QSettings|QSaveFile|QDesktopServices|QNetwork\w*|sqlite3_\w*|std::filesystem|std::fstream)", source):
        errors.append(f"{path.relative_to(root)}: effect in presentation")
    if '"fim/library.hpp"' in source:
        errors.append(f"{path.relative_to(root)}: persistence API in presentation")
if errors:
    print("\n".join(errors), file=sys.stderr)
    sys.exit(1)
print("Architecture boundaries pass")
