#!/usr/bin/env python3
"""Scan every tracked file and all local Git history for secrets before a release.

Follows BetterPullReview's scripts/betterleaks.py. Only `setup` uses the network.
Exit 0 means a complete scan found nothing, 1 means findings and 2 means the scan
could not finish. Secret values are never printed.
"""

from __future__ import annotations

import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import platform
import re
import subprocess
import sys
import tarfile
import tempfile
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
SUPPORT = Path(__file__).resolve().with_suffix("")
CACHE = ".cache/betterleaks"
LEAKS = 10
# File names the pinned scanner opens as archives. Matching a few more is harmless.
ARCHIVE_NAME = re.compile(rb"\.(?:7z|br|bz2|gz|lz|lz4|mz|rar|s2|sz|tar|tgz|xz|zip|zst|zz)(?:\.[^/]*)?$", re.I)
# Never serialize the match, line, secret, message or author.
REPORT = ('{{range .}}{{dict "file" .File "rule" .RuleID "line" .StartLine '
          '"commit" .Commit | toJSON}}{{"\\n"}}{{end}}')


class ScanError(Exception):
    """A problem that is safe to print without any scanner output."""


def environment(home: Path) -> dict[str, str]:
    # Inherit no scanner settings, credentials, Git overrides or user configuration.
    return {"PATH": os.environ.get("PATH", os.defpath), "HOME": str(home), "TMPDIR": str(home),
            "XDG_CONFIG_HOME": str(home), "LC_ALL": "C", "NO_COLOR": "1",
            "GIT_CONFIG_NOSYSTEM": "1", "GIT_CONFIG_GLOBAL": os.devnull, "GIT_TERMINAL_PROMPT": "0",
            "GIT_NO_LAZY_FETCH": "1", "GIT_NO_REPLACE_OBJECTS": "1", "GIT_OPTIONAL_LOCKS": "0"}


def run(command: list, scratch: Path, *, data: bytes | None = None, allowed: tuple = (0,)):
    result = subprocess.run(command, cwd=scratch, env=environment(scratch), input=data, capture_output=True)
    if result.returncode not in allowed:
        raise ScanError(f"{Path(command[0]).name} failed. Its output is withheld in case it holds a secret.")
    return result


def git(repo: Path, scratch: Path, *args: str, data: bytes | None = None) -> bytes:
    return run(["git", "-C", str(repo), "-c", "core.fsmonitor=false", "-c", f"core.hooksPath={os.devnull}",
                "-c", "protocol.allow=never", *args], scratch, data=data).stdout


def pinned(repo: Path) -> tuple[dict, dict, Path]:
    release = json.loads((SUPPORT / "release.json").read_text())
    entry = release["platforms"].get(platform.machine()) if platform.system() == "Darwin" else None
    if entry is None:
        raise ScanError("No pinned scanner for this platform.")
    return release, entry, repo / CACHE / release["version"] / platform.machine() / "betterleaks"


def verified(repo: Path) -> Path:
    _, entry, binary = pinned(repo)
    if not binary.is_file():
        raise ScanError("The pinned scanner is missing. Run python3 scripts/betterleaks.py setup.")
    if hashlib.sha256(binary.read_bytes()).hexdigest() != entry["binary_sha256"]:
        raise ScanError(f"The scanner differs from its pin. Inspect and remove {binary}, then run setup.")
    return binary


def setup(repo: Path) -> None:
    release, entry, binary = pinned(repo)
    if not binary.exists():
        url = f"{release['release'].replace('/tag/', '/download/')}/{entry['asset']}"
        with urllib.request.urlopen(url, timeout=90) as response:
            archive = response.read()
        if hashlib.sha256(archive).hexdigest() != entry["sha256"]:
            raise ScanError("The scanner download differs from its pin. Nothing was installed.")
        # Read one regular member. Never extract paths or links from the archive.
        with tarfile.open(fileobj=io.BytesIO(archive)) as package:
            content = package.extractfile(package.getmember("betterleaks")).read()
        binary.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=binary.parent, delete=False) as staged:
            staged.write(content)
        os.chmod(staged.name, 0o700)
        os.replace(staged.name, binary)
    verified(repo)
    print(f"BetterLeaks {release['version']} is installed and matches its pin.")


def copy_tracked(repo: Path, scratch: Path, target: Path) -> int:
    count = 0
    for name in git(repo, scratch, "ls-files", "-z").split(b"\0")[:-1]:
        source, copy = repo / os.fsdecode(name), target / os.fsdecode(name)
        copy.parent.mkdir(parents=True, exist_ok=True)
        if source.is_symlink():
            copy.write_bytes(os.fsencode(os.readlink(source)))
        elif source.is_file():
            copy.write_bytes(source.read_bytes())
        else:
            raise ScanError(f"Tracked path is missing or not a file: {os.fsdecode(name)}")
        count += 1
    return count


def copy_history(repo: Path, scratch: Path, target: Path) -> int:
    # A bare view borrows the local objects without the checkout's ignore files,
    # attributes, hooks or remotes. It keeps every local ref and a detached HEAD.
    if git(repo, scratch, "rev-parse", "--is-shallow-repository").strip() != b"false":
        raise ScanError("Shallow history is incomplete. Use a full clone.")
    objects = git(repo, scratch, "rev-parse", "--path-format=absolute", "--git-path", "objects")
    git(scratch, scratch, "init", "--quiet", "--bare", "--template=", str(target))
    (target / "objects/info").mkdir(parents=True, exist_ok=True)
    (target / "objects/info/alternates").write_bytes(objects)
    refs = git(repo, scratch, "for-each-ref", "--format=update %(refname) %(objectname)")
    refs += b"update refs/scan-head " + git(repo, scratch, "rev-parse", "HEAD")
    git(target, scratch, "update-ref", "--stdin", data=refs)
    return int(git(target, scratch, "rev-list", "--all", "--count"))


def copy_archives(view: Path, scratch: Path, target: Path) -> list[str]:
    """Copy every archive-named file version out of history, once each.

    The history scan reads diffs as text, so it never opens an archive. Returns
    the commit that added each numbered copy.
    """
    listing = git(view, scratch, "log", "--all", "--full-history", "--root", "-m", "--raw",
                  "--no-renames", "--no-abbrev", "-z", "--format=%H")
    commits, commit, fields = {}, "", iter(listing.split(b"\0"))
    for field in fields:
        field = field.lstrip(b"\n")
        if field.startswith(b":"):
            _, file_mode, _, oid, _ = field.split()
            name = next(fields)
            if file_mode.startswith(b"100") and ARCHIVE_NAME.search(name):
                commits[oid, name] = commit  # Newest first, so the oldest commit stays.
        elif field:
            commit = field.decode("ascii")
    for number, (oid, name) in enumerate(commits):
        copy = target / str(number) / os.fsdecode(name)
        copy.parent.mkdir(parents=True)
        copy.write_bytes(git(view, scratch, "cat-file", "blob", oid.decode("ascii")))
    return list(commits.values())


def unread_inputs(stderr: bytes) -> list:
    """Return inputs the scanner skipped; None marks one it did not name.

    The pinned scanner exits 0 after skipping an unreadable file or damaged
    archive. Its warnings are the only sign, apart from the findings summary.
    """
    unread = []
    for line in stderr.splitlines():
        if re.fullmatch(rb"\S+ WRN leaks found: \d+", line):
            continue
        if not re.match(rb"\S+ WRN ", line):
            raise ScanError("The scanner reported an error. This is not a pass.")
        match = re.search(rb' path=("(?:[^"\\]|\\.)*"|[^\s"]+)$', line)
        try:
            path = match[1].decode() if match else None
            unread.append(json.loads(path) if path and path.startswith('"') else path)
        except ValueError:
            unread.append(None)
    return unread


def inspect(binary: Path, scratch: Path, *command: str) -> tuple[list[dict], list]:
    result = run([str(binary), *command, "--config", str(scratch / "config.toml"),
                  "--gitleaks-ignore-path", str(scratch / "empty.ignore"), "--ignore-gitleaks-allow",
                  "--validation=false", "--redact=100", "--max-decode-depth=5", "--max-archive-depth=8",
                  "--max-target-megabytes=0", "--report-format=template",
                  "--report-template", str(scratch / "report.tmpl"), "--report-path=-",
                  f"--exit-code={LEAKS}", "--no-banner", "--no-color", "--log-level=warn"],
                 scratch, allowed=(0, LEAKS))
    unread = unread_inputs(result.stderr)
    findings = [json.loads(line) for line in result.stdout.splitlines()]
    if bool(findings) != (result.returncode == LEAKS):
        raise ScanError("The scanner gave an inconsistent report. This is not a pass.")
    return findings, unread


def scan(repo: Path) -> int:
    binary = verified(repo)
    with tempfile.TemporaryDirectory(prefix="fim-betterleaks-") as name:
        scratch = Path(name).resolve()
        (scratch / "config.toml").write_bytes((SUPPORT / "config.toml").read_bytes())
        (scratch / "empty.ignore").touch()
        (scratch / "report.tmpl").write_text(REPORT)
        # Scan below a parent so a tracked ignore or config file is only content.
        files = copy_tracked(repo, scratch, scratch / "input/files")
        commits = copy_history(repo, scratch, scratch / "history")
        findings, unread = inspect(binary, scratch, "dir", "input")
        past, skipped = inspect(binary, scratch, "git", str(scratch / "history"),
                                "--log-opts=--all --full-history --root -m --text --no-renames "
                                "--no-ext-diff --no-textconv --no-color")
        findings += past
        unread += skipped
        added = copy_archives(scratch / "history", scratch, scratch / "archives")
        if added:
            def original(name: str) -> tuple[str, str]:
                _, number, path = name.split("/", 2)
                return path, added[int(number)]

            inside, skipped = inspect(binary, scratch, "dir", "archives")
            for finding in inside:
                finding["file"], finding["commit"] = original(finding["file"])
            findings += [finding for finding in inside if finding not in findings]
            unread += [name and original(name)[0] for name in skipped]
    for finding in findings:
        finding["file"] = finding["file"].removeprefix("input/files/")
        print(json.dumps(finding))
    print(f"BetterLeaks: {len(findings)} findings in {files} tracked files and {commits} commits.")
    if unread:
        names = sorted({json.dumps(name.removeprefix("input/files/")) for name in unread if name})
        raise ScanError(f"The scanner could not read {len(unread)} inputs. This is not a pass."
                        + (" Paths: " + ", ".join(names[:20]) if names else ""))
    return 1 if findings else 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--repo", type=Path, default=ROOT, help="checkout to scan (default: this one)")
    parser.add_argument("command", choices=("setup", "scan"))
    args = parser.parse_args()
    repo = args.repo.resolve()
    return scan(repo) if args.command == "scan" else setup(repo) or 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except ScanError as error:
        sys.stderr.write(f"BetterLeaks: {error}\n")
        sys.exit(2)
    except (OSError, ValueError, KeyError, tarfile.TarError) as error:
        sys.stderr.write(f"BetterLeaks: {type(error).__name__} stopped the scan. This is not a pass.\n")
        sys.exit(2)
