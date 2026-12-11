#!/usr/bin/env python3
"""Audit the macOS payload and compare a read-only DMG mount to it."""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import plistlib
import re
import stat
import subprocess
import sys
import tempfile

APP = Path("findinmedia.app")
CONTENTS = APP / "Contents"
APP_ICON = CONTENTS / "Resources/ChessStudyBuddy.icns"
GUI = CONTENTS / "MacOS/findinmedia"
CLI = CONTENTS / "MacOS/fim"
RESOURCES = CONTENTS / "Resources"
FRAMEWORKS = ("QtCore", "QtDBus", "QtGui", "QtWidgets")
PLUGINS = (
    "platforms/libqcocoa.dylib",
    "platforms/libqoffscreen.dylib",
    "styles/libqmacstyle.dylib",
    "imageformats/libqjpeg.dylib",
)
FRAMEWORK_ROOT = CONTENTS / "Frameworks"
ONNX = FRAMEWORK_ROOT / "libonnxruntime.1.dylib"
NOTICES = RESOURCES / "notices"
MODEL = RESOURCES / "models/square-cnn-v1.onnx"
MODEL_HASH = "d5845b65db2d0592a516acd8394d09e9e5c1028bed30537866c22f764e7be5e7"
CONFIGS = {
    CONTENTS / "Resources/qt.conf": b"[Paths]\nPlugins = PlugIns\n",
}
HOME_PATH = re.compile(rb"/(?:Users|home)/[^\s/\0]+")
QT_DIAGNOSTICS = (
    b"/Users/qt/work/qt/qtbase/src/widgets/widgets/qabstractspinbox.cpp",
    b"/Users/qt/work/qt/qtbase/src/widgets/widgets/qdatetimeedit.cpp",
)


class AuditError(Exception):
    """A release obligation failed."""


def require(test: bool, problem: str) -> None:
    if not test:
        raise AuditError(problem)


def run(*args: str | Path) -> str:
    return subprocess.check_output(args, text=True)


def sha256(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def unique_json_object(items: list[tuple[str, object]]) -> dict:
    result = {}
    for key, value in items:
        require(key not in result, f"duplicate release manifest member: {key}")
        result[key] = value
    return result


def resource_hashes(source: Path) -> dict[Path, str]:
    files = {
        RESOURCES / "LICENSE": Path("LICENSE"),
        RESOURCES / "THIRD_PARTY_NOTICES.md": Path("THIRD_PARTY_NOTICES.md"),
        RESOURCES / "FindInMedia.icns": Path("resources/brand/FindInMedia.icns"),
        MODEL.with_suffix(".json"): Path("resources/models/square-cnn-v1.json"),
    }
    # Include only tracked license and attribution files, never local additions.
    notices = run("git", "-C", source, "ls-files", "-z", "third_party/notices").split("\0")
    for name in filter(None, notices):
        path = Path(name)
        require(path.name.startswith(("LICENSE", "COPYING")) or path.name == "qt_attribution.json"
                or path.suffix in (".txt", ".md"), f"unexpected notice: {name}")
        files[NOTICES / path.relative_to("third_party/notices")] = path
    for name in ("DEPENDENCIES.md", "fmt-LICENSE.txt", "SQLite.txt", "qtbase-6.8.3/LICENSES/LGPL-3.0-only.txt",
                 "qtbase-6.8.3/LICENSES/GPL-3.0-only.txt"):
        require(NOTICES / name in files, f"missing notice: {name}")
    hashes = {path: sha256(source / original) for path, original in files.items()}
    pins = {name: digest for digest, name in (line.split() for line in
            (source / "cmake/MacReleaseOnnx.sha256").read_text().splitlines())}
    hashes[NOTICES / "ONNXRuntime-LICENSE"] = pins["LICENSE"]
    hashes[NOTICES / "ONNXRuntime-ThirdPartyNotices.txt"] = pins["ThirdPartyNotices.txt"]
    hashes[MODEL] = MODEL_HASH
    provenance = json.loads((source / files[MODEL.with_suffix(".json")]).read_text())
    require(provenance.get("sha256") == MODEL_HASH and provenance.get("model_id") == MODEL.stem
            and provenance.get("training", {}).get("data"), "unexpected model provenance")
    return hashes


def native_files() -> dict[Path, str]:
    paths = {
        ONNX: "@loader_path",
        CLI: "@executable_path/../Frameworks",
        GUI: "@executable_path/../Frameworks",
    }
    for framework in FRAMEWORKS:
        paths[FRAMEWORK_ROOT / f"{framework}.framework/Versions/A/{framework}"] = "@loader_path/../../../"
    for plugin in PLUGINS:
        paths[CONTENTS / "PlugIns" / plugin] = "@loader_path/../../Frameworks"
    return paths


def expected_inventory(resources: dict[Path, str]) -> tuple[set[Path], dict[Path, str]]:
    files = {
        *resources, *CONFIGS, *native_files(), CONTENTS / "Info.plist", APP_ICON,
        CONTENTS / "_CodeSignature/CodeResources",
    }
    links = {}
    for framework in FRAMEWORKS:
        base = FRAMEWORK_ROOT / f"{framework}.framework"
        version = base / "Versions/A"
        files.update(version / file for file in (
            "Resources/Info.plist", "Resources/PrivacyInfo.xcprivacy", "_CodeSignature/CodeResources",
        ))
        links[base / framework] = f"Versions/Current/{framework}"
        links[base / "Resources"] = "Versions/Current/Resources"
        links[base / "Versions/Current"] = "A"
    return files, links


def audit_native(root: Path, paths: dict[Path, str]) -> None:
    framework_loads = {f"@rpath/{framework}.framework/Versions/A/{framework}" for framework in FRAMEWORKS}
    framework_loads.add("@rpath/libonnxruntime.1.dylib")
    for relative, expected_rpath in paths.items():
        binary = root / relative
        output = run("/usr/bin/otool", "-l", binary)
        rpaths = set(re.findall(r"(?m)^\s*path (\S+) \(offset \d+\)$", output))
        require(rpaths == {expected_rpath}, f"unexpected runtime library search paths in {relative}: {rpaths}")
        references = re.findall(r"(?m)^\s*name (\S+) \(offset \d+\)$", output)
        require(bool(references), f"no Mach-O load commands in {relative}")
        for reference in references:
            require(reference in framework_loads or reference.startswith(("/System/Library/", "/usr/lib/")),
                    f"unexpected Mach-O dependency in {relative}: {reference}")
        if relative in (CLI, GUI):
            require("@rpath/QtCore.framework/Versions/A/QtCore" in references, f"{relative} must load dynamic Qt")
    for relative in (GUI, CLI):
        require(run("/usr/bin/lipo", "-archs", root / relative).split() == [run("uname", "-m").strip()],
                f"wrong architecture in {relative}")
    for relative in (APP, CLI):
        run("/usr/bin/codesign", "--verify", "--deep", "--strict", root / relative)


def audit_payload(
    root: Path, source: Path, release_files: frozenset[Path] = frozenset(), *, mounted: bool = False
) -> tuple[dict, dict[Path, dict]]:
    resources = resource_hashes(source)
    files, links = expected_inventory(resources)
    allowed_dirs = {parent for path in files | links.keys() for parent in path.parents}
    inventory = {}
    if mounted:
        shortcut = root / "Applications"
        require(shortcut.is_symlink() and shortcut.readlink() == Path("/Applications"),
                "image requires an Applications shortcut pointing to /Applications")
    for path in root.rglob("*", recurse_symlinks=False):
        relative = path.relative_to(root)
        mode = path.lstat().st_mode
        if mounted and path == shortcut:
            continue
        if relative in release_files:
            require(stat.S_ISREG(mode), f"invalid release metadata file: {relative}")
            continue
        if stat.S_ISLNK(mode):
            require(relative in links, f"unexpected symbolic link: {relative}")
            target = path.readlink().as_posix()
            require(target == links[relative], f"wrong symbolic link target: {relative} -> {target}")
            inventory[relative] = {"symlink": target}
            continue
        if stat.S_ISDIR(mode):
            require(relative in allowed_dirs, f"unexpected directory: {relative}")
            continue
        require(stat.S_ISREG(mode) and relative in files, f"unexpected release file: {relative}")
        data = path.read_bytes()
        if relative == ONNX:
            # The pinned Microsoft binary contains upstream source locations.
            data = data.replace(b"/Users/cloudtest/vss/_work/", b"")
        if relative.name == "QtWidgets":
            # Qt's unchanged release binary includes two upstream assertion
            # locations. Audit all other home paths, including Mach-O metadata.
            for diagnostic in QT_DIAGNOSTICS:
                data = data.replace(diagnostic + b"\0", b"")
        require(HOME_PATH.search(data) is None, f"developer home path in {relative}")
        if relative in CONFIGS:
            require(data == CONFIGS[relative], f"unexpected configuration defaults in {relative}")
        digest = sha256(path)
        if relative in resources:
            require(digest == resources[relative], f"resource differs from pinned input: {relative}")
        if relative.suffix in (".plist", ".xcprivacy"):
            require(HOME_PATH.search(str(plistlib.loads(data)).encode()) is None,
                    f"developer home path in plist: {relative}")
        inventory[relative] = {"sha256": digest, "executable": bool(mode & stat.S_IXUSR)}
    missing = (files | links.keys()) - inventory.keys()
    require(not missing, "missing required release files: " + ", ".join(map(str, sorted(missing))))

    info = plistlib.loads((root / CONTENTS / "Info.plist").read_bytes())
    require(info.get("CFBundleIdentifier") == "com.findinmedia.qt", "wrong application identifier")
    require(info.get("CFBundleExecutable") == GUI.name, "invalid bundle executable")
    require(info.get("CFBundleIconFile") == APP_ICON.name, "invalid bundle icon")
    version = re.search(r"(?i)project\(\s*FindInMedia\s+VERSION\s+(\d+\.\d+\.\d+)\s", (source / "CMakeLists.txt").read_text())
    require(version is not None and info.get("CFBundleShortVersionString") == info.get("CFBundleVersion")
            == version.group(1), "wrong release version")
    require(info.get("CFBundleIconFile") == "FindInMedia.icns", "wrong bundle icon")
    for framework in FRAMEWORKS:
        framework_plist = FRAMEWORK_ROOT / f"{framework}.framework/Versions/A/Resources/Info.plist"
        qt_info = plistlib.loads((root / framework_plist).read_bytes())
        require(qt_info.get("CFBundleVersion") == "6.8.3", f"wrong version of {framework}")
    audit_native(root, native_files())
    return info, inventory


def audit_image(image: Path, source: Path, expected: dict[Path, dict]) -> None:
    run("/usr/bin/codesign", "--verify", "--strict", image)
    run("/usr/bin/hdiutil", "verify", image)
    with tempfile.TemporaryDirectory(prefix="fim-release-mount-") as directory:
        mount = Path(directory) / "image"
        run("/usr/bin/hdiutil", "attach", "-readonly", "-nobrowse", "-mountpoint", mount, image)
        try:
            _, actual = audit_payload(mount, source, mounted=True)
            require(actual == expected, "mounted DMG payload differs from unpacked release")
        finally:
            run("/usr/bin/hdiutil", "detach", mount)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("payload", type=Path)
    parser.add_argument("--source", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--image", type=Path)
    parser.add_argument("--write-manifest", type=Path)
    parser.add_argument("--verify-manifest", action="store_true",
                        help="verify the release manifest and SHA256SUMS alongside the unpacked payload")
    parser.add_argument("--expect-source-revision",
                        help="require this exact clean Git candidate in the release manifest")
    args = parser.parse_args()
    if args.write_manifest is not None and args.image is None:
        parser.error("--write-manifest requires --image")
    if args.verify_manifest and (args.image is None or args.write_manifest is not None):
        parser.error("--verify-manifest requires --image and cannot be used with --write-manifest")
    if args.expect_source_revision is not None:
        if args.write_manifest is None and not args.verify_manifest:
            parser.error("--expect-source-revision requires a manifest")
        if re.fullmatch(r"[0-9a-f]{40}|[0-9a-f]{64}", args.expect_source_revision) is None:
            parser.error("--expect-source-revision requires a full Git object ID")
    if args.write_manifest is not None and args.write_manifest.exists():
        parser.error("--write-manifest must name a new file")

    manifest_path = args.payload / "release-manifest.json"
    sums_path = args.payload / "SHA256SUMS.txt"
    release_files = frozenset()
    if args.verify_manifest:
        require(args.image.resolve().parent == args.payload.resolve(), "image must be in the release directory")
        release_files = frozenset((Path(args.image.name), Path(manifest_path.name), Path(sums_path.name)))

    info, entries = audit_payload(args.payload, args.source, release_files)
    if args.image is not None:
        audit_image(args.image.resolve(), args.source, entries)
    if args.write_manifest is not None or args.verify_manifest:
        verified_manifest = {
            "version": info["CFBundleShortVersionString"],
            "architecture": run("/usr/bin/lipo", "-archs", args.payload / GUI).split(),
            "qt_version": "6.8.3",
            "image": {"name": args.image.name, "sha256": sha256(args.image)},
            "payload": {path.as_posix(): entries[path] for path in sorted(entries)},
        }
        if args.verify_manifest:
            saved = json.loads(manifest_path.read_text(encoding="utf-8"), object_pairs_hook=unique_json_object)
            require(isinstance(saved, dict) and set(saved) == set(verified_manifest) | {
                "source_revision", "source_tracked_changes",
            }, "unexpected or missing release manifest members")
            require(all(saved[key] == value for key, value in verified_manifest.items()),
                    "release manifest differs from audited payload or image")
            source_revision = saved["source_revision"]
            require(isinstance(source_revision, str)
                    and re.fullmatch(r"[0-9a-f]{40}|[0-9a-f]{64}", source_revision) is not None,
                    "invalid revision in release manifest")
            require(saved["source_tracked_changes"] is False, "release manifest describes a dirty source candidate")
            resolved = run("git", "-C", args.source, "rev-parse", "--verify", f"{source_revision}^{{commit}}").strip()
            require(resolved == source_revision, "release manifest revision does not identify a Git commit")
            if args.expect_source_revision is not None:
                require(source_revision == args.expect_source_revision, "release manifest revision differs from expected candidate")
            lines = sums_path.read_text(encoding="utf-8").splitlines()
            expected = [
                f"{verified_manifest['image']['sha256']}  {args.image.name}",
                f"{sha256(manifest_path)}  {manifest_path.name}",
            ]
            require(lines == expected, "artifact checksum file differs from audited artifacts")
        else:
            source_revision = run("git", "-C", args.source, "rev-parse", "HEAD").strip()
            if args.expect_source_revision is not None:
                require(source_revision == args.expect_source_revision, "source changed during release assembly")
            require(not run("git", "-C", args.source, "status", "--porcelain", "--untracked-files=no").strip(),
                    "commit tracked source changes before packaging a release")
            verified_manifest["source_revision"] = source_revision
            verified_manifest["source_tracked_changes"] = False
            with args.write_manifest.open("x", encoding="utf-8") as stream:
                stream.write(json.dumps(verified_manifest, indent=2) + "\n")
    print(f"Tool-only release audit passed ({len(entries)} payload files and links).")


if __name__ == "__main__":
    try:
        main()
    except (AuditError, OSError, ValueError, plistlib.InvalidFileException, subprocess.CalledProcessError) as error:
        sys.exit(f"Release audit failed: {error}")
