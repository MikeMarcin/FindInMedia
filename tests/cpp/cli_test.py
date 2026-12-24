import subprocess
import sys
import tempfile
import os
from pathlib import Path

exe, fixtures = Path(sys.argv[1]), Path(sys.argv[2])
with tempfile.TemporaryDirectory(prefix="fim-cli-") as temporary:
    def run(*args, success=True):
        result = subprocess.run([str(exe), "--data-dir", temporary, *args], capture_output=True, text=True)
        assert (result.returncode == 0) == success, (args, result.stdout, result.stderr)
        return result
    imported = run("import", str(fixtures / "simple.vtt"), "--title", "Demo").stdout
    media_id = imported.split("\t")[0]
    assert run("import", str(fixtures / "simple.vtt")).stdout.split("\t")[0] == media_id
    assert len(run("list").stdout.splitlines()) == 1
    assert run("list", "--offset", "0").stdout == run("list").stdout
    # An explicit directory must work without a user profile (e.g. a service).
    environment = {key: value for key, value in os.environ.items()
                   if key not in {"HOME", "APPDATA", "LOCALAPPDATA", "XDG_DATA_HOME"}}
    isolated = subprocess.run([str(exe), "--data-dir", temporary, "doctor"],
                              env=environment, capture_output=True, text=True)
    assert isolated.returncode == 0, isolated.stderr
    assert "00:00:03\t" in run("search", "Rollback networking", "--phrase").stdout
    assert not run("search", "rollback OR networking").stdout
    exported = run("transcript", media_id, "--format", "srt").stdout
    assert "00:00:03,000 --> 00:00:05,000" in exported
    assert "ready" in run("doctor").stdout
    scrolling = run("import", str(fixtures / "scrolling.vtt"), "--title", "Scrolling").stdout.split("\t")[0]
    assert run("transcript", scrolling).stdout.splitlines() == [
        "[00:00:00] today we study the sicilian", "[00:00:02] defence with an early castle", "[00:00:05] and then we push"]
    for form in ("txt", "md", "vtt", "srt"):
        assert run("transcript", scrolling, "--format", form).stdout.count("early castle") == 1
        assert run("transcript", scrolling, "--as-captioned", "--format", form).stdout.count("early castle") == 3
    assert "00:00:00\tScrolling\ttoday we study the sicilian defence with an early castle and then we push\n" in run(
        "search", "sicilian defence with an early castle and then", "--phrase").stdout
    run("transcript", scrolling, "--as-spoken", success=False)
    broken = Path(temporary) / "bad.vtt"
    broken.write_text("WEBVTT\n\nbroken\n", encoding="utf-8")
    run("import", str(broken), success=False)
    assert len(run("list").stdout.splitlines()) == 2
    run("search", "***", success=False)
    run("transcript", media_id, "--format", "html", success=False)
    spelling = Path(temporary) / "spelling.vtt"
    spelling.write_text("WEBVTT\n\n00:00:30.000 --> 00:00:35.000\ncalled meeps architecture\n", encoding="utf-8")
    spelling_id = run("import", str(spelling), "--title", "Spelling").stdout.split("\t")[0]
    assert not run("search", "mips").stdout
    expanded = run("search", "mips", "--caption-variants").stdout
    assert "00:00:30\tSpelling\tcalled meeps architecture\tspelling\tmeeps" in expanded
    assert not run("search", "networ").stdout
    assert "\tprefix\tnetworking" in run("search", "networ", "--caption-variants").stdout
    assert not run("search", "mips", "--caption-variants", "--media", media_id).stdout
    assert run("search", "mips", "--caption-variants", "--media", spelling_id).stdout == expanded
    for text, extra in [("mips architecture", ()), ("日本語", ()), ('"mips"', ()), ("mips", ("--phrase",))]:
        assert "Caption variants require" in run("search", text, "--caption-variants", *extra, success=False).stderr
    run("search", "mips", "--phrase", "--any", "--caption-variants", success=False)
    # Negative control: removing the essential caption disables spelling recovery.
    spelling.write_text("WEBVTT\n\n00:00:30.000 --> 00:00:35.000\nunrelated caption\n", encoding="utf-8")
    run("import", str(spelling))
    assert not run("search", "mips", "--caption-variants").stdout
with tempfile.TemporaryDirectory(prefix="fim-cli-shelves-") as temporary:
    def run(*args, success=True):
        result = subprocess.run([str(exe), "--data-dir", temporary, *args], capture_output=True, text=True)
        assert (result.returncode == 0) == success, (args, result.stdout, result.stderr)
        return result
    shelves = Path(temporary) / "shelves.sqlite"
    run("import", str(fixtures / "simple.vtt"), "--title", "Talk")
    assert run("shelves").stdout == "Library\t1\n"
    assert run("list", "--shelf", "library").stdout == run("list").stdout
    # Nothing is written beside the library until a shelf is made.
    assert "no shelf named Golf" in run("search", "rollback", "--shelf", "Golf", success=False).stderr
    assert "no shelf named Golf" in run("import", str(fixtures / "scrolling.vtt"), "--shelf", "Golf", success=False).stderr
    assert "needs a name" in run("search", "rollback", "--shelf", "", success=False).stderr
    assert len(run("list").stdout.splitlines()) == 1 and not shelves.exists()
    assert run("shelves", "--add", "Golf").stdout == "Library\t1\nGolf\t0\n"
    run("shelves", "--add", "GOLF", success=False)
    swing = Path(temporary) / "swing.vtt"
    swing.write_text("WEBVTT\n\n00:00:01.000 --> 00:00:02.000\nno rollback in the swing\n", encoding="utf-8")
    assert not run("import", str(swing), "--title", "Swing", "--shelf", "golf").stderr
    titles = lambda *args: sorted(line.split("\t")[2] for line in run("search", "rollback", *args).stdout.splitlines())
    assert titles() == ["Swing", "Talk"]
    assert titles("--shelf", "Golf") == ["Swing"] and titles("--shelf", "Library") == ["Talk"]
    assert run("list", "--shelf", "Golf", "--offset", "0").stdout.split("\t")[1] == "Swing"
    # Neither a plain import nor one for another shelf takes a recording away.
    run("shelves", "--add", "Talks")
    assert run("import", str(swing), "--title", "Swing").stdout
    assert "stays there" in run("import", str(swing), "--title", "Swing", "--shelf", "Talks").stderr
    assert run("shelves").stdout == "Library\t1\nGolf\t1\nTalks\t0\n"
    # A damaged side file stops only what names a shelf.
    for side in ("-wal", "-shm"):
        Path(str(shelves) + side).unlink(missing_ok=True)
    shelves.write_bytes(b"x" * 4096)
    run("list", "--shelf", "Golf", success=False)
    assert titles() == ["Swing", "Talk"] and shelves.read_bytes() == b"x" * 4096
print("CLI import, reopen, cross-cue search, reimport, export and failure paths pass")
