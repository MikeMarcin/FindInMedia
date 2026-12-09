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
    broken = Path(temporary) / "bad.vtt"
    broken.write_text("WEBVTT\n\nbroken\n", encoding="utf-8")
    run("import", str(broken), success=False)
    assert len(run("list").stdout.splitlines()) == 1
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
print("CLI import, reopen, cross-cue search, reimport, export and failure paths pass")
