#!/usr/bin/env python3
"""Exercise a copied FindInMedia app with synthetic video and caption fixtures."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def smoke(payload: Path, work: Path) -> None:
    binaries = payload / "FindInMedia.app/Contents/MacOS"
    cli = binaries / "fim"
    profile = work / "empty"
    env = {"PATH": "/usr/bin:/bin", "HOME": str(work), "TMPDIR": str(work), "LANG": "en_US.UTF-8"}
    log = work / "desktop.log"
    with log.open("w") as output:
        process = subprocess.Popen(
            [binaries / "FindInMedia", "--data-dir", profile], cwd=work,
            env=env | {"QT_QPA_PLATFORM": "offscreen", "QT_DEBUG_PLUGINS": "1"},
            stdout=output, stderr=subprocess.STDOUT,
        )
        try:
            for _ in range(200):
                text = log.read_text(errors="replace")
                if process.poll() is not None:
                    raise RuntimeError(f"Desktop exited during startup. {text[-1000:]}")
                if (profile / "library.sqlite3").is_file() and any(
                    "libqoffscreen.dylib" in line and "loaded library" in line for line in text.splitlines()
                ):
                    break
                time.sleep(0.05)
            else:
                raise RuntimeError(f"Desktop did not open the disposable library. {text[-1000:]}")
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()

    doctor = subprocess.check_output([cli, "--data-dir", profile, "doctor"], env=env, cwd=work, text=True, timeout=10)
    if "SQLite FTS5: ready" not in doctor or "Indexed media: 0" not in doctor:
        raise RuntimeError(f"Expected an empty healthy library. {doctor}")
    tests = ROOT / "tests/cpp"
    subprocess.run([sys.executable, "-I", tests / "cli_test.py", cli, ROOT / "tests/fixtures"],
                   cwd=work, env=env, check=True, timeout=60)
    # Only the native video fixture needs the external ffmpeg/ffprobe tools.
    result = subprocess.run([sys.executable, "-I", tests / "chess_native_extract_test.py", cli],
                            cwd=work, env=env | {"PATH": os.environ["PATH"]}, timeout=900)
    if result.returncode == 77:
        raise RuntimeError("Provide ffmpeg and ffprobe on PATH to verify the bundled model.")
    result.check_returncode()
    # Includes a real overlong decoder step and recovery on a smaller window.
    subprocess.run([sys.executable, "-I", "-B", tests / "media_import_test.py", cli],
                   cwd=work, env=env | {"PATH": os.environ["PATH"]}, check=True, timeout=300)
    print("Copied desktop, whole-channel caption import and native chess extraction passed.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("payload", type=Path)
    args = parser.parse_args()
    try:
        with tempfile.TemporaryDirectory(prefix="fim-release-smoke-") as directory:
            smoke(args.payload.resolve(), Path(directory))
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        sys.exit(f"Release smoke failed: {error}")
