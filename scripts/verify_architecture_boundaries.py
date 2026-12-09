#!/usr/bin/env python3
"""Run FindInMedia's architecture boundary gates (RFC-FIM-0018).

    python3 scripts/verify_architecture_boundaries.py --root . --gate architecture|core

The engine is the AgentSkills skill ``cpp-architecture-rules``, a pinned
MASK install deployed under ``.agents/skills``; FindInMedia's rules live in
``scripts/architecture_boundaries``. Exit 0 pass, 1 violations, 2 usage, an
incomplete check, or an engine that is missing or not the version
``.mask.lock.json`` pins. The deployed files are hashed as MASK hashes a
payload and compared with the lock's ``payload_digest``, so a stale install,
a dev-link to edited sources or a copy all refuse the same way.
"""

import sys
from pathlib import Path

# Keep this block free of syntax newer than the version it refuses, so an
# older interpreter reports the floor instead of failing to parse.
MINIMUM_PYTHON = (3, 13)

if sys.version_info < MINIMUM_PYTHON:
    sys.stderr.write(
        "verify_architecture_boundaries.py requires Python {}.{} or newer; this is "
        "{}.{}.{} at {}.\n".format(
            MINIMUM_PYTHON[0],
            MINIMUM_PYTHON[1],
            sys.version_info[0],
            sys.version_info[1],
            sys.version_info[2],
            sys.executable,
        )
    )
    raise SystemExit(2)

import hashlib
import json
import os

REPOSITORY_ROOT = Path(__file__).resolve().parents[1]
ENGINE_SKILL = "cpp-architecture-rules"
ENGINE_ROOT = REPOSITORY_ROOT / ".agents" / "skills" / ENGINE_SKILL
ENGINE_SCRIPTS = ENGINE_ROOT / "scripts"
LOCK = REPOSITORY_ROOT / ".mask.lock.json"


def payload_digest(root: Path) -> str:
    """MASK's payload identity for the files under ``root``: SHA-256 over the
    canonical JSON of each file's path, mode, size and SHA-256, sorted by path.
    Interpreter caches are not payload. Windows has no executable bit, so
    every file counts as 100644 there, as MASK reads it."""
    entries = []
    for directory, directories, names in os.walk(root):
        directories[:] = [name for name in directories if name != "__pycache__"]
        for name in names:
            if name.endswith((".pyc", ".pyo")):
                continue
            path = Path(directory) / name
            data = path.read_bytes()
            executable = os.name != "nt" and bool(path.stat().st_mode & 0o111)
            entries.append(
                {
                    "path": path.relative_to(root).as_posix(),
                    "mode": "100755" if executable else "100644",
                    "size": len(data),
                    "sha256": hashlib.sha256(data).hexdigest(),
                }
            )
    entries.sort(key=lambda entry: entry["path"])
    canonical = json.dumps(entries, sort_keys=True, ensure_ascii=False, separators=(",", ":"))
    return "sha256:" + hashlib.sha256(canonical.encode("utf-8")).hexdigest()


def locked_digest(lock: Path) -> str | None:
    try:
        packages = json.loads(lock.read_text(encoding="utf-8"))["packages"]
    except (OSError, ValueError, KeyError, TypeError):
        return None
    for package in packages if isinstance(packages, list) else ():
        if isinstance(package, dict) and package.get("id") == ENGINE_SKILL:
            digest = package.get("payload_digest")
            return digest if isinstance(digest, str) else None
    return None


def engine_problem(engine_root: Path = ENGINE_ROOT, lock: Path = LOCK) -> str | None:
    """Why the deployed engine cannot run this gate, or None."""
    where = f".agents/skills/{ENGINE_SKILL} in {engine_root.parents[2]}"
    if not (engine_root / "scripts" / "cpp_architecture_rules" / "__init__.py").is_file():
        return f"the {ENGINE_SKILL} skill is not deployed at {where}"
    expected = locked_digest(lock)
    if expected is None:
        return f"{lock.name} pins no {ENGINE_SKILL} payload"
    try:
        found = payload_digest(engine_root)
    except OSError as error:
        return f"the {ENGINE_SKILL} skill at {where} cannot be read ({error})"
    if found != expected:
        return (
            f"the {ENGINE_SKILL} skill at {where} is not the version {lock.name} pins "
            f"(payload {found}, pinned {expected})"
        )
    return None


def main(argv: list[str]) -> int:
    problem = engine_problem()
    if problem is not None:
        sys.stderr.write(
            f"verify_architecture_boundaries.py: {problem}; run `mask repair` in "
            f"{REPOSITORY_ROOT}. The gate cannot run without it.\n"
        )
        return 2
    sys.path.insert(0, str(ENGINE_SCRIPTS))
    sys.path.insert(0, str(REPOSITORY_ROOT / "scripts"))
    from architecture_boundaries import GATES
    from cpp_architecture_rules import cli

    return cli.main(argv, GATES, prog="verify_architecture_boundaries.py")


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
