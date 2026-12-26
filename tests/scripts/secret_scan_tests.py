"""Secret scan controls in disposable repositories. No network."""
import io
import json
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "scripts/betterleaks.py"
CACHE = ".cache/betterleaks"
# Assembled here so this file never contains a token-shaped literal.
TOKEN = "ghp_" + "9fK2xQ7LmZ4bT8vWc3RyN6sHdJ1gPaE5uXoB"


class SecretScanTests(unittest.TestCase):
    def setUp(self):
        workspace = TemporaryDirectory()
        self.addCleanup(workspace.cleanup)
        self.repo = Path(workspace.name).resolve()
        self.git("init", "--quiet")
        self.commit("README.md", "A clean start.\n")

    def git(self, *args):
        subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@example.invalid",
                        "-c", "commit.gpgsign=false", "-c", "core.hooksPath=/dev/null", *args],
                       cwd=self.repo, check=True, capture_output=True)

    def commit(self, name, text):
        path = self.repo / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        self.git("add", "--force", name)
        self.git("commit", "--quiet", "-m", "change")

    def scan(self):
        return subprocess.run([sys.executable, "-B", SCRIPT, "--repo", self.repo, "scan"],
                              capture_output=True, text=True)

    def install(self):
        if not (ROOT / CACHE).is_dir():
            self.skipTest("Run python3 scripts/betterleaks.py setup to exercise the scanner.")
        shutil.copytree(ROOT / CACHE, self.repo / CACHE)

    def found(self):
        result = self.scan()
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertNotIn(TOKEN, result.stdout + result.stderr)
        return [json.loads(line) for line in result.stdout.splitlines()[:-1]]

    def test_missing_or_changed_scanner_is_not_a_pass(self):
        self.assertEqual(self.scan().returncode, 2)
        self.install()
        binary = next((self.repo / CACHE).rglob("betterleaks"))
        binary.write_bytes(b"#!/bin/sh\nexit 0\n")
        self.assertEqual(self.scan().returncode, 2)

    def test_clean_repository_passes(self):
        self.install()
        result = self.scan()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("0 findings in 1 tracked files and 1 commits", result.stdout)

    def test_tracked_secret_is_found_without_printing_it(self):
        self.install()
        # Neither an inline comment nor a tracked ignore or config file may hide it.
        self.commit(".gitleaksignore", "tests/notes.md:github-pat:1\n")
        self.commit(".betterleaks.toml", 'title = "hide"\nprefilter = "true"\n')
        self.commit("tests/notes.md", f"token = {TOKEN} # gitleaks:allow betterleaks:allow\n")
        findings = self.found()
        self.assertTrue(any(f["file"] == "tests/notes.md" and not f["commit"] for f in findings), findings)

    def test_damaged_archive_is_not_a_pass(self):
        self.install()
        archive = io.BytesIO()
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as package:
            package.writestr("inner.txt", f"token = {TOKEN}\n")
        path = self.repo / "notes.zip"
        path.write_bytes(archive.getvalue())
        self.git("add", "notes.zip")
        self.assertTrue(any("notes.zip" in f["file"] for f in self.found()))
        path.write_bytes(archive.getvalue()[:-30])
        self.git("add", "notes.zip")
        self.commit("found.txt", f"token = {TOKEN}\n")
        result = self.scan()
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertIn("notes.zip", result.stderr)
        # Findings elsewhere still appear, and the value never does.
        self.assertIn('"found.txt"', result.stdout)
        self.assertNotIn(TOKEN, result.stdout + result.stderr)

    def test_deleted_archive_is_opened(self):
        self.install()
        archive = io.BytesIO()
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as package:
            package.writestr("inner.txt", f"token = {TOKEN}\n")
        for name, content in (("old.zip", archive.getvalue()), ("damaged.zip", archive.getvalue()[:-30])):
            (self.repo / name).write_bytes(content)
            self.git("add", name)
            self.git("commit", "--quiet", "-m", "add")
            self.git("rm", "--quiet", name)
            self.git("commit", "--quiet", "-m", "delete")
            if name == "old.zip":
                added = subprocess.run(["git", "rev-parse", "HEAD~"], cwd=self.repo, check=True,
                                       capture_output=True, text=True).stdout.strip()
                findings = self.found()
                self.assertTrue(findings and all(f["file"].startswith("old.zip") and f["commit"] == added
                                                 for f in findings), findings)
        result = self.scan()
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertIn("damaged.zip", result.stderr)

    def test_secret_deleted_from_another_branch_is_found(self):
        self.install()
        self.git("checkout", "--quiet", "-b", "side")
        self.commit("old.txt", f"token = {TOKEN}\n")
        self.commit("old.txt", "removed\n")
        self.git("checkout", "--quiet", "-")
        findings = self.found()
        self.assertTrue(findings and all(f["file"] == "old.txt" and f["commit"] for f in findings), findings)


if __name__ == "__main__":
    unittest.main()
