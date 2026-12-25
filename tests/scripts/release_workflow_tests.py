"""Offline release controls. No real Git refs, signing identities or GitHub calls."""
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "scripts"))
import publish_release as release


class ReleaseTests(unittest.TestCase):
    def setUp(self):
        workspace = TemporaryDirectory()
        self.addCleanup(workspace.cleanup)
        self.root = Path(workspace.name)
        self.assets = {}
        for name in ("product.dmg", "release-manifest.json", "SHA256SUMS.txt"):
            path = self.root / name
            path.write_text(name)
            self.assets[name] = release.sha256(path)
        self.tag = "v1.2.3-rc.1"
        self.prerelease = True
        self.visibility = "private"
        self.revision = "a" * 40
        self.push = f"https://{release.GITHUB}.git"
        self.existing = ""
        self.mutations = []
        self.corrupt = False
        runner = patch.object(release, "run", self.command)
        runner.start()
        self.addCleanup(runner.stop)

    def command(self, *args):
        if args[:2] == ("git", "remote"):
            return self.push if "--push" in args else f"https://{release.GITHUB}.git"
        if args[0] in ("spctl", "xcrun", "/usr/bin/codesign"):
            return ""
        if args[:2] == ("gh", "api"):
            if "--paginate" in args:
                return self.existing
            if "PATCH" in args:
                self.assertIn(f"repos/{release.REPO}/releases/7", args)
                self.assertIn("make_latest=false" if self.prerelease else "make_latest=true", args)
                self.mutations.append("publish")
                return ""
            if args[-1].endswith(f"/git/ref/tags/{self.tag}"):
                return json.dumps({"object": {"type": "tag", "sha": "b" * 40}})
            if args[-1].endswith("/git/tags/" + "b" * 40):
                return json.dumps({"object": {"type": "commit", "sha": self.revision}})
            if args[-1].endswith("/releases/latest"):
                return json.dumps({"id": 7})
            self.assertEqual(args[-1], f"repos/{release.REPO}")
            return json.dumps({"visibility": self.visibility, "full_name": release.REPO})
        self.assertEqual(args[:2], ("gh", "release"))
        self.assertIn(release.GITHUB, args)
        if args[2] == "create":
            self.assertEqual("--prerelease" in args, self.prerelease)
            for flag in ("--draft", "--verify-tag"):
                self.assertIn(flag, args)
            self.assertEqual({a.name for a in args if isinstance(a, Path)}, set(self.assets))
            self.mutations.append("draft")
        elif args[2] == "view":
            return json.dumps(dict(databaseId=7, isDraft="publish" not in self.mutations, tagName=self.tag,
                                   isPrerelease=self.prerelease, name=f"{release.PROJECT} {self.tag}", body="notes",
                                   assets=[{"name": name} for name in self.assets], url="fixture"))
        elif args[2] == "download":
            name = args[args.index("--pattern") + 1]
            (Path(args[args.index("--dir") + 1]) / name).write_text("bad" if self.corrupt else name)
        else:
            self.fail(args)
        return ""

    def publish(self):
        release.publish(self.tag, "a" * 40, "private", self.prerelease, "notes", self.assets, self.root)

    def test_stable_is_latest(self):
        self.prerelease = False
        self.tag = "v1.2.3"
        self.publish()
        self.assertEqual(self.mutations, ["draft", "publish"])

    def test_candidate_remains_prerelease(self):
        self.publish()
        self.assertEqual(self.mutations, ["draft", "publish"])

    def test_wrong_origin_visibility_tag_and_prior_release_stop_before_upload(self):
        for field, value in (("push", self.push + "\n" + self.push), ("push", self.push + ".wrong"),
                             ("existing", self.tag), ("visibility", "public"), ("revision", "0" * 40)):
            with self.subTest(field=field), patch.object(self, field, value):
                with self.assertRaises(release.AuditError):
                    self.publish()
                self.assertFalse(self.mutations)

    def test_different_download_leaves_draft_unpublished(self):
        self.corrupt = True
        with self.assertRaisesRegex(release.AuditError, "download differs"):
            self.publish()
        self.assertEqual(self.mutations, ["draft"])

    def test_failed_secret_scan_stops_before_any_release_check(self):
        calls = []

        def child(command, **_):
            calls.append([str(part) for part in command])
            raise release.subprocess.CalledProcessError(1, command)

        def local(*args):
            return "" if args[1] == "status" else self.command(*args) if args[1] == "remote" else self.revision

        argv = ["publish_release.py", str(self.root), "--tag", self.tag, "--notes-file", "absent", "--publish"]
        with patch.object(release, "run", local), patch.object(release.subprocess, "run", child), \
                patch.object(sys, "argv", argv), self.assertRaises(release.subprocess.CalledProcessError):
            release.main()
        self.assertEqual([call[-1] for call in calls], ["scan"])
        self.assertFalse(self.mutations)


if __name__ == "__main__":
    unittest.main()
