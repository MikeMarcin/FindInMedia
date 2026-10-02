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
print("CLI import, reopen, cross-cue search, reimport, export and failure paths pass")
