"""Exercise the production Quill sink with disposable data and no live tools."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

binary = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(prefix="private-diagnostics-") as work:
    root = Path(work)
    profile = root / "synthetic-player-name"
    caption = root / "synthetic-secret-title.vtt"
    caption.write_text("WEBVTT\n\n00:00:01.000 --> 00:00:02.000\nprivate subtitle content\n")
    def run():
        subprocess.run([binary, "--data-dir", profile, "import", caption], check=True,
                       capture_output=True, timeout=12)
    run()
    folder = profile / "logs"
    current = folder / "cli.jsonl"
    records = [json.loads(row) for row in current.read_text().splitlines()]
    assert records[0]["event"] == "start" and records[-1]["event"] == "stop"
    assert all(set(record) == {"version", "time", "event", "result"} for record in records)
    assert all(word not in current.read_text() for word in ("synthetic", "private subtitle", str(root)))
    if os.name == "posix":
        assert folder.stat().st_mode & 0o077 == 0
    current.write_bytes(b"x" * 1048576)
    run()
    assert current.stat().st_size < 4096 and (folder / "cli.previous.jsonl").stat().st_size == 1048576
    if os.name == "posix":
        sentinel = root / "unrelated"
        sentinel.write_text("preserve")
        current.unlink()
        current.symlink_to(sentinel)
        run()
        assert sentinel.read_text() == "preserve"
