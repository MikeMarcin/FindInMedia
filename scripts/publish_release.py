#!/usr/bin/env python3
"""Audit a macOS candidate offline, or explicitly publish a verified existing tag."""
import argparse
import json
from pathlib import Path
import platform
import re
import subprocess
import sys
import tempfile

from audit_release_bundle import APP, AuditError, require, sha256

ROOT = Path(__file__).resolve().parents[1]
PROJECT = "FindInMedia"
REPO = f"MikeMarcin/{PROJECT}"
GITHUB = f"github.com/{REPO}"


def run(*command: str | Path) -> str:
    return subprocess.check_output(command, cwd=ROOT, text=True).strip()


def api(path: str):
    return json.loads(run("gh", "api", "--hostname", "github.com", f"repos/{REPO}{path}"))


def check_origin() -> None:
    allowed = {f"https://{GITHUB}.git", f"https://{GITHUB}", f"git@github.com:{REPO}.git",
               f"ssh://git@{GITHUB}.git"}
    for options in ((), ("--push",)):
        urls = run("git", "remote", "get-url", *options, "--all", "origin").splitlines()
        require(len(urls) == 1 and urls[0] in allowed, f"expected a single origin for {GITHUB}")


def check_remote(tag: str, revision: str, visibility: str) -> None:
    check_origin()
    repo = api("")
    require(repo["full_name"] == REPO and repo["visibility"] == visibility, "wrong repository or visibility")
    target = api(f"/git/ref/tags/{tag}")["object"]
    if target["type"] == "tag":
        target = api(f"/git/tags/{target['sha']}")["object"]
    require(target["type"] == "commit" and target["sha"] == revision, "remote tag does not resolve to this commit")


def publish(tag: str, revision: str, visibility: str, prerelease: bool, notes: str,
            assets: dict[str, str], directory: Path) -> None:
    image = directory / next(name for name in assets if name.endswith(".dmg"))
    # Refuse local ad-hoc products before any Apple or GitHub operation.
    for product in (image, directory / APP):
        run("/usr/bin/codesign", "--verify", "--strict", "-R=anchor apple generic and certificate leaf[field.1.2.840.113635.100.6.1.13] exists", product)
    run("xcrun", "stapler", "validate", image)
    run("spctl", "--assess", "--type", "open", "--context", "context:primary-signature", image)
    run("spctl", "--assess", "--type", "execute", directory / APP)
    tags = run("gh", "api", "--hostname", "github.com", "--paginate", f"repos/{REPO}/releases",
               "--jq", ".[].tag_name").splitlines()
    require(tag not in tags, "release or draft already exists, inspect it before continuing")
    check_remote(tag, revision, visibility)
    title = f"{PROJECT} {tag}"
    release = ["gh", "release"]
    flags = ["--repo", GITHUB]
    print(f"Creating draft for {GITHUB} {tag}. Inspect remote state before any retry.", flush=True)
    run(*release, "create", tag, *flags, "--draft", "--verify-tag", "--title", title, "--notes", notes,
        *(["--prerelease"] if prerelease else []), *(directory / name for name in assets))

    def verify(draft: bool) -> dict:
        state = json.loads(run(*release, "view", tag, *flags, "--json",
                               "databaseId,tagName,name,body,isDraft,isPrerelease,assets,url"))
        require(state["tagName"] == tag and state["name"] == title and state["isDraft"] is draft
                and state["isPrerelease"] is prerelease, "unexpected GitHub release state")
        require(state["body"].strip() == notes, "unexpected release notes")
        require(sorted(item["name"] for item in state["assets"]) == sorted(assets), "unexpected upload set")
        with tempfile.TemporaryDirectory(prefix="release-download-") as tmp:
            for name, digest in assets.items():
                run(*release, "download", tag, *flags, "--dir", tmp, "--pattern", name)
                require(sha256(Path(tmp) / name) == digest, f"download differs from local {name}")
        return state

    draft = verify(True)
    check_remote(tag, revision, visibility)
    # Address the exact draft that passed verification, even if another tag appears.
    run("gh", "api", "--hostname", "github.com", "--method", "PATCH",
        f"repos/{REPO}/releases/{draft['databaseId']}", "-F", "draft=false",
        "-f", "make_latest=false" if prerelease else "make_latest=true")
    published = verify(False)
    require(published["databaseId"] == draft["databaseId"], "release identity changed")
    check_remote(tag, revision, visibility)
    if not prerelease:
        require(api("/releases/latest")["id"] == draft["databaseId"], "stable release is not Latest")
    print(published["url"])


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="output from scripts/package-macos-release.sh")
    parser.add_argument("--tag", required=True, help="vX.Y.Z or vX.Y.Z-rc.N")
    parser.add_argument("--notes-file", type=Path, required=True)
    parser.add_argument("--public", action="store_true", help="require existing public visibility (default private)")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--dry-run", action="store_true", help="local checks only (default)")
    mode.add_argument("--publish", action="store_true", help="create, verify and publish a GitHub release")
    args = parser.parse_args()
    match = re.fullmatch(r"v(\d+\.\d+\.\d+)(-rc\.[1-9]\d*)?", args.tag)
    require(match is not None, "invalid version tag")
    version, rc = match.groups()
    directory = args.directory.resolve()
    check_origin()
    require(not run("git", "status", "--porcelain", "--untracked-files=no"), "commit tracked changes first")
    revision = run("git", "rev-parse", "HEAD")
    # A published tag exposes its whole history, so scan that along with the files.
    subprocess.run([sys.executable, "-B", ROOT / ".agents/skills/secret-scan/scripts/secret_scan.py", "all"], cwd=ROOT, check=True)
    image = directory / f"{PROJECT}-{version}-{platform.machine()}.dmg"
    manifest = directory / "release-manifest.json"
    sums = directory / "SHA256SUMS.txt"
    for path in (image, manifest, sums):
        require(path.is_file() and not path.is_symlink(), f"missing or unsafe asset {path.name}")
    assets = {path.name: sha256(path) for path in (image, manifest, sums)}
    subprocess.run([sys.executable, ROOT / "scripts/audit_release_bundle.py", directory, "--image", image,
                    "--verify-manifest", "--expect-source-revision", revision], cwd=ROOT, check=True)
    require(json.loads(manifest.read_text())["version"] == version, "tag and bundle version differ")
    notes = args.notes_file.read_text().strip()
    url = f"https://{GITHUB}/releases/download/{args.tag}/{image.name}"
    preamble, heading, _ = notes.partition("\n## Changes")
    require(f"]({url})" in preamble and heading and "{{" not in notes,
            f"include the exact installer link ({url}) and a Changes section")
    visibility = "public" if args.public else "private"
    print(f"{REPO} ({visibility}) {args.tag} at {revision}")
    for name, digest in assets.items():
        require(sha256(directory / name) == digest, f"{name} changed during verification")
        print(f"{digest}  {name}")
    if args.publish:
        publish(args.tag, revision, visibility, bool(rc), notes, assets, directory)
    else:
        print("Offline dry run passed. Signing trust, remote state and publication were not exercised.")


if __name__ == "__main__":
    try:
        main()
    except (AuditError, OSError, KeyError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"Release stopped. {error}")
