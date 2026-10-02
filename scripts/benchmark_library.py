#!/usr/bin/env python3
"""Measure the installed CLI against a disposable representative caption library."""
import argparse
import json
import platform
import statistics
import subprocess
import tempfile
import time
from pathlib import Path


def timestamp(milliseconds):
    hours, remainder = divmod(milliseconds, 3_600_000)
    minutes, remainder = divmod(remainder, 60_000)
    seconds, fraction = divmod(remainder, 1000)
    return f"{hours:02}:{minutes:02}:{seconds:02}.{fraction:03}"


def benchmark(executable, count):
    with tempfile.TemporaryDirectory(prefix="fim-benchmark-") as temporary:
        root = Path(temporary)
        caption = root / "recording.vtt"
        midpoint = count // 2
        rows = ["WEBVTT\n"]
        for index in range(count):
            text = f"Common speech for recording number {index}."
            if index == midpoint:
                text = "Introducing rollback"
            elif index == midpoint + 1:
                text = "networking with deterministic predictions."
            elif index == midpoint - 13:
                text += " rarebenchmarkneedle"
            rows.append(f"{timestamp(index * 1000)} --> {timestamp(index * 1000 + 1500)}\n{text}\n")
        caption.write_text("\n".join(rows), encoding="utf-8")

        def run(*arguments):
            start = time.perf_counter()
            result = subprocess.run(
                [str(executable), "--data-dir", str(root / "library"), *arguments],
                text=True, capture_output=True, timeout=30, check=True)
            return result, (time.perf_counter() - start) * 1000

        imported, import_ms = run("import", str(caption), "--title", "Benchmark recording")
        media_id = imported.stdout.split("\t")[0]
        assert f"{count} captions" in imported.stdout
        rare, rare_ms = run("search", "rarebenchmarkneedle")
        assert timestamp((midpoint - 13) * 1000).split(".")[0] in rare.stdout
        phrase, phrase_ms = run("search", "rollback networking", "--phrase")
        assert timestamp(midpoint * 1000).split(".")[0] in phrase.stdout
        assert len(phrase.stdout.splitlines()) == 1
        broad_ms = []
        for _ in range(8):
            broad, elapsed = run("search", "common", "--limit", "200")
            assert len(broad.stdout.splitlines()) == 200
            assert "More matches" in broad.stderr
            broad_ms.append(elapsed)
        reimported, reimport_ms = run("import", str(caption))
        assert reimported.stdout.split("\t")[0] == media_id
        listing, _ = run("list")
        assert len(listing.stdout.splitlines()) == 1
        transcript, export_ms = run("transcript", media_id, "--format", "vtt")
        assert transcript.stdout.count(" --> ") == count
        report = {
            "platform": platform.platform(),
            "machine": platform.machine(),
            "caption_count": count,
            "caption_bytes": caption.stat().st_size,
            "database_bytes": (root / "library/library.sqlite3").stat().st_size,
            "import_ms": round(import_ms, 2),
            "reimport_ms": round(reimport_ms, 2),
            "rare_query_ms": round(rare_ms, 2),
            "cross_cue_phrase_ms": round(phrase_ms, 2),
            "broad_query_median_ms": round(statistics.median(broad_ms), 2),
            "broad_query_max_ms": round(max(broad_ms), 2),
            "export_ms": round(export_ms, 2),
            "measurement": "Wall time includes process startup; eight broad-query samples.",
            "checks": "Durable reopen, exact timestamp, 200-result cap, stable reimport identity, complete export.",
        }
        try:
            import resource
            peak = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss
            report["child_peak_rss_mib"] = round(peak / (1024 * 1024 if platform.system() == "Darwin" else 1024), 2)
        except ImportError:
            pass
        return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cues", type=int, default=20_000)
    parser.add_argument("--out", type=Path)
    args = parser.parse_args()
    if not 5_000 <= args.cues <= 100_000:
        parser.error("--cues must be between 5000 and 100000")
    report = benchmark(args.executable.resolve(), args.cues)
    rendered = json.dumps(report, indent=2) + "\n"
    if args.out:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(rendered, encoding="utf-8")
    print(rendered, end="")
