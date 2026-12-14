"""Whole channel, rate limiting and optional native chess indexing without network access."""
import json
import os
from pathlib import Path
import shutil
import sqlite3
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from chess_native_extract_test import START, cli, environment, video


def main():
    binary = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="fim-media-test-") as temp:
        root = Path(temp)
        tools = root / ".local/bin"
        tools.mkdir(parents=True)
        # Mimic Finder. Neither the downloader nor the JS runtime is on PATH.
        for name in ("deno", "ffprobe", "ffmpeg"):
            target = sys.executable if name == "deno" else shutil.which(name)
            if target:
                (tools / name).symlink_to(target)
        downloader = tools / "yt-dlp"
        downloader.write_text("#!" + sys.executable + r"""
from pathlib import Path
import json, os, sys, shutil
args = sys.argv[1:]
assert Path(args[args.index('--js-runtimes')+1].removeprefix('deno:')).samefile(Path(__file__).with_name('deno'))
url = args[-1]
with Path(os.environ['CALLS']).open('a') as calls:
    calls.write(url + '\n')
if '--flat-playlist' in args:
    start, end = map(int, args[args.index('--playlist-items')+1].split(':'))
    ids = list(range(55))
    if '/shorts' in url:
        ids = [54,55]
    if '/streams' in url:
        ids = [56]
    if 'chessfixture' in url:
        ids = [100]
    print(json.dumps({'title':'Fixture', 'entries':[
        {'id':f'{n:011d}', 'title':'Chess fixture', 'duration':4} for n in ids[start-1:end]]}))
elif '--write-subs' in args:
    track = args[args.index('--sub-langs') + 1]
    assert track == 'en' or (track == 'en-orig' and url.endswith('00000000005'))
    if track == 'en' and url.endswith('00000000005') and not os.environ.get("LIMIT"):
        Path(args[args.index('-o') + 1]+'.info.json').write_text(json.dumps({"automatic_captions":{"en-orig":[{}]}}))
        sys.exit(0)
    assert '--skip-download' in args
    assert args[args.index('--sleep-subtitles') + 1] == '5'
    if os.environ.get('LIMIT') or url.endswith('00000000100'):
        print('[youtube] extracting secret URL\nERROR: HTTP Error 429: Too Many Requests', file=sys.stderr)
        sys.exit(1)
    Path(args[args.index('-o')+1]+'.en.vtt').write_text('WEBVTT\n\n00:00:00.000 --> 00:00:01.000\nsecret captions\n')
else:
    assert '--max-filesize' in args and 'watch?v=00000000100' in url
    shutil.copyfile(os.environ['MOVIE'],args[args.index('-o')+1])
""")
        downloader.chmod(0o700)
        calls = root / "calls"
        movie = root / "fixture.mkv"
        env = environment(PATH="/usr/bin:/bin", HOME=str(root), CALLS=str(calls), MOVIE=str(movie))
        env.pop("FIM_ASR_MODEL", None)
        base = [str(binary), "--data-dir", str(root / "library"), "import-youtube"]
        channel = "https://www.youtube.com/@fixture"

        def run(*args, expected=0, **values):
            proc = subprocess.run(base + list(args), env=env | values, text=True,
                                  capture_output=True, timeout=160)
            assert proc.returncode == expected, (proc.stdout, proc.stderr[-1400:])
            return json.loads(proc.stdout)

        first = run(channel, "--all", expected=1, LIMIT="1")
        assert first["rate_limited"] and first["unfinished"] == 50, first
        assert len(calls.read_text().splitlines()) == 2
        report = run(channel, "--all", "--include-tabs")
        assert report["completed"] == 57 and not report["unfinished"], report
        calls.write_text("")
        assert run(channel, "--all")["completed"] == 55
        assert len(calls.read_text().splitlines()) == 2, "a re-run downloaded retained captions"
        logs = (root / "library/logs/cli.jsonl").read_text()
        assert all(word not in logs for word in ("secret", "fixture", "youtube.com", str(root)))
        assert any(row["event"] == "caption_http" and row["result"] == 429
                   for row in map(json.loads, logs.splitlines()))
        if not shutil.which("ffmpeg") or not shutil.which("ffprobe"):
            return 77
        # Sparse actual PTS give us a real second and third interval without
        # decoding twenty minutes of duplicated test frames.
        scenes = root / "scenes.mkv"
        video(shutil.which("ffmpeg"), scenes, [("start-light.png", 2), ("endgame-arrow.png", 2),
                                                ("start-light.png", 2)])
        subprocess.run([shutil.which("ffmpeg"), "-v", "error", "-i", scenes,
                        "-vf", "setpts=PTS+floor(N/20)*598/TB", "-fps_mode", "passthrough",
                        "-c:v", "ffv1", "-level", "3", "-pix_fmt", "bgr0", "-y", movie], check=True)
        prefix = root / "prefix"
        index = ["index", "--source", str(movie), "--asr", "off"]
        clipped = cli(binary, prefix, *index, "--clip-ms", "600000", env=env)
        assert clipped["videos"][0]["scanned_ms"] == 600000
        # A legacy probe rounded the same source up by a millisecond. Check
        # that real duration and hash conflicts still block continuation.
        with sqlite3.connect(prefix / "chess-pilot.sqlite") as db:
            original = db.execute("select byte_hash from assets").fetchone()[0]
            db.execute("update assets set duration_ms = duration_ms + 2")
        assert cli(binary, prefix, *index, expected=1, env=env)["videos"][0]["error"] == "source_changed"
        with sqlite3.connect(prefix / "chess-pilot.sqlite") as db:
            db.execute("update assets set duration_ms = duration_ms - 1, byte_hash = ?", ("0" * 64,))
        assert cli(binary, prefix, *index, expected=1, env=env)["videos"][0]["error"] == "source_changed"
        with sqlite3.connect(prefix / "chess-pilot.sqlite") as db:
            db.execute("update assets set byte_hash = ?", (original,))
        completed = cli(binary, prefix, *index, env=env)
        assert completed["videos"][0]["scanned_ms"] == 1202001, completed
        assert cli(binary, prefix, *index, env=env)["videos"][0]["error"] == "already_published"
        with sqlite3.connect(prefix / "chess-pilot.sqlite") as db:
            segments = db.execute("select start_ms, end_ms from segments order by start_ms").fetchall()
            assert segments == [(0,600000),(600000,1200000),(1200000,1202001)], segments
        if len(sys.argv) > 2:
            subprocess.run([sys.argv[2], "local_chess_import"], timeout=115, check=True,
                           env=env | {"QT_QPA_PLATFORM": "offscreen", "FIM_TEST_LOCAL_VIDEO": str(movie)})
        # Ordinary decoder info exceeds 1 MiB across windows. A single effect
        # flooding stderr is still refused even if it labels the output as info.
        decoder = tools / "ffmpeg"
        decoder.unlink()
        decoder.write_text("#!" + sys.executable + r"""
import os,sys,time
from pathlib import Path
# Emit diagnostics to stay above the no-output threshold, but overrun
# the 30-second decode/recognition window once. The same import must finish.
if "-vf" in sys.argv:
    log = Path(os.environ["DECODES"])
    first = not log.exists()
    with log.open("a") as f:
        f.write(sys.argv[sys.argv.index("-vf") + 1] + "\n")
    if first:
        for _ in range(34):
            print("[info] waiting", file=sys.stderr, flush=True)
            time.sleep(1)
sys.stderr.write('[info] ' + 'x' * 23991 + '\n')
sys.stderr.flush()
os.execv(os.environ['REAL_FFMPEG'], [os.environ['REAL_FFMPEG']] + sys.argv[1:])
""")
        decoder.chmod(0o700)
        env["REAL_FFMPEG"] = shutil.which("ffmpeg")
        decodes = root / "decode-steps"
        env["DECODES"] = str(decodes)
        chess = run("https://www.youtube.com/@chessfixture", "--all", "--chess", expected=1)
        if chess["chess_failed"]:
            print([json.loads(j.read_text())["videos"] for j in (root / "library/chess-index-jobs").glob("*/batch.json")])
        assert chess["unfinished"] == 1 and chess["chess_ready"] == 1 and not chess["chess_failed"], chess
        steps = decodes.read_text().splitlines()
        assert steps[0] != steps[1] and "20000000" in steps[0] and "10000000" in steps[1], steps[:2]
        catalog = json.loads(subprocess.check_output(base[:-1] + ["chess", "catalog", "--json"], env=env))
        assert len(catalog["sources"]) == 1, catalog
        hits = cli(binary, root / "library", "query", "--fen", START + " w KQkq - 0 1",
                   "--mode", "placement", env=env)["hits"]
        assert len(hits) == 2 and max(hit["anchor_ms"] for hit in hits) >= 1200000, hits
        decoder.write_text("#!" + sys.executable + "\nimport sys\nsys.stderr.write('x' * 1100000)\n")
        flood = cli(binary, root / "flood", *index, expected=1, env=env)
        assert flood["videos"][0]["error"] == "diagnostic_limit", flood
        with sqlite3.connect(root / "library/library.sqlite3") as db:
            assert db.execute("select count(*) from media").fetchone()[0] == 57
        print("57 unique videos imported. Caption rate limiting did not block native chess extraction.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
