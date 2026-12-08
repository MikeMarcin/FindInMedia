"""Resumable batch indexer for YouTube chess playlists into a FindInMedia library.

Resolves one or more YouTube playlist URLs, skips videos already published in the
target library's `chess-pilot.sqlite`, then processes remaining videos in bounded
batches of 2 (acquiring streams via `fim source acquire`, importing English
captions via `fim import-youtube`, auto-locating boards via `prepare_manifest.py`,
and extracting/publishing via `fim chess extract`).
"""
import argparse
import hashlib
import json
import pathlib
import sqlite3
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]


def run_json(cmd, check=True):
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if check and proc.returncode != 0:
        raise RuntimeError(f"Command failed ({proc.returncode}): {' '.join(cmd)}\nSTDOUT: {proc.stdout}\nSTDERR: {proc.stderr}")
    return json.loads(proc.stdout)


def already_indexed_urls(library_dir: pathlib.Path) -> set[str]:
    db = library_dir / 'chess-pilot.sqlite'
    if not db.is_file():
        return set()
    conn = sqlite3.connect(f'file:{db}?mode=ro', uri=True)
    try:
        rows = conn.execute('''
            select distinct json_extract(s.payload, '$.canonical_url')
            from sources s
            join runs r on r.source_id = s.source_id
            join active_generations a on a.generation_id = r.published_generation_id
        ''').fetchall()
        return {r[0] for r in rows if r and r[0]}
    except sqlite3.Error:
        # Fallback if schema differs slightly: check all sources referenced by occurrences
        try:
            rows = conn.execute("select payload from sources").fetchall()
            return {json.loads(r[0]).get('canonical_url') for r in rows if r and r[0]}
        except sqlite3.Error:
            return set()
    finally:
        conn.close()


def caption_urls(library_dir: pathlib.Path) -> set[str]:
    db = library_dir / 'library.sqlite3'
    if not db.is_file():
        return set()
    conn = sqlite3.connect(f'file:{db}?mode=ro', uri=True)
    try:
        return {r[0] for r in conn.execute('select playback_uri from media') if r and r[0]}
    finally:
        conn.close()


def main():
    parser = argparse.ArgumentParser(description='Batch-index YouTube chess playlists into FindInMedia')
    parser.add_argument('--fim', type=pathlib.Path, default=ROOT / 'build/dev/fim')
    parser.add_argument('--playlist', action='append', required=True, help='YouTube playlist URL (may repeat)')
    parser.add_argument('--library', required=True, type=pathlib.Path, help='Target FindInMedia data directory')
    parser.add_argument('--corpus', required=True, type=pathlib.Path, help='Persistent video acquisition directory')
    parser.add_argument('--manifests', required=True, type=pathlib.Path, help='Directory for batch manifests')
    parser.add_argument('--runtime-site-packages', required=True, type=pathlib.Path)
    parser.add_argument('--model-onnx', required=True, type=pathlib.Path)
    parser.add_argument('--limit-per-playlist', type=int, default=6, help='Max videos to consider per playlist')
    parser.add_argument('--clip-ms', type=int, default=600000, help='Analyzed milliseconds per video (default 10 min; max 15 min per 2-video batch)')
    parser.add_argument('--sidecar-bytes', type=int, default=2 * 1024 * 1024 * 1024, help='Explicit sidecar size cap (default 2 GiB)')
    parser.add_argument('--language', default='en')
    args = parser.parse_args()

    if args.clip_ms > 900000:
        raise ValueError('--clip-ms must be <= 900000 (15 min) so 2-video batches fit the 30-min job cap')

    fim = str(args.fim.resolve())
    args.library.mkdir(parents=True, exist_ok=True)
    args.corpus.mkdir(parents=True, exist_ok=True)
    args.manifests.mkdir(parents=True, exist_ok=True)

    done_urls = already_indexed_urls(args.library)
    have_captions = caption_urls(args.library)
    print(f'Target library {args.library} currently has {len(done_urls)} indexed videos and {len(have_captions)} caption tracks.', flush=True)

    pending = []
    seen = set(done_urls)
    for pl_url in args.playlist:
        print(f'Resolving playlist {pl_url} ...', flush=True)
        resolved = run_json([fim, '--data-dir', str(args.corpus), 'source', 'resolve', '--url', pl_url, '--json'])
        snap = resolved['snapshot']
        entries = resolved.get('entries', [])[:args.limit_per_playlist]
        added = 0
        for e in entries:
            url = e.get('url') or e.get('canonical_url')
            if not url or url in seen:
                continue
            dur_ms = int(e.get('duration_ms') or args.clip_ms)
            end_ms = min(args.clip_ms, max(60000, dur_ms - 5000))
            pending.append({
                'url': url,
                'title': e.get('title', url),
                'source_url': pl_url,
                'snapshot': snap,
                'start_ms': 0,
                'end_ms': end_ms,
            })
            seen.add(url)
            added += 1
        print(f'  Queued {added} new videos from playlist (checked top {len(entries)}, snapshot {snap[:10]}...)', flush=True)

    if len(pending) == 0:
        print('All requested playlist videos are already indexed!', flush=True)
        return
    if len(pending) == 1:
        print('Only 1 unindexed video left; fim extract requires 2-3 selections per batch. Add another video or increase --limit-per-playlist.', flush=True)
        return

    # Group into batches of 2 (or 3 if odd tail) so every batch satisfies fim's 2-3 selection contract
    batches = []
    i = 0
    while i < len(pending):
        rem = len(pending) - i
        take = 3 if rem == 3 else 2
        batches.append(pending[i:i + take])
        i += take

    print(f'Processing {len(pending)} videos in {len(batches)} batch(es)...', flush=True)
    for bi, batch in enumerate(batches, 1):
        # Ensure total batch duration <= 1,800,000 ms (30 min)
        if len(batch) == 3:
            for item in batch:
                item['end_ms'] = min(item['end_ms'], 600000)

        tag = hashlib.sha256(('|'.join(x['url'] for x in batch)).encode()).hexdigest()[:10]
        print(f'\n=== Batch {bi}/{len(batches)} ({tag}) ===', flush=True)
        for item in batch:
            print(f"  - {item['title']} ({item['url']}, 0..{item['end_ms']//1000}s)", flush=True)

        # 1. Acquire streams
        sel_path = args.manifests / f'batch-{tag}-selection.json'
        sel_path.write_text(json.dumps({
            'schema': 'findinmedia.pilot-selection.v1',
            'access_basis': 'Owner A01 authorizes ordinary public YouTube intake for local playlist indexing; public yt-dlp route only',
            'cache_policy': f'Persistent local corpus under {args.corpus}; local personal study only, no redistribution',
            'status': f'playlist batch {bi}/{len(batches)}',
            'selections': [{k: item[k] for k in ('url', 'source_url', 'snapshot', 'start_ms', 'end_ms')} for item in batch],
        }, indent=2) + '\n')

        acq_path = args.manifests / f'batch-{tag}-acquired.json'
        print('  [1/4] Acquiring video streams...', flush=True)
        acq = run_json([fim, '--data-dir', str(args.corpus), 'source', 'acquire', '--selection', str(sel_path), '--json'])
        acq_path.write_text(json.dumps(acq, indent=2) + '\n')

        # 2. Import captions (best-effort; missing captions still allow visual indexing)
        print('  [2/4] Importing YouTube captions...', flush=True)
        for item in batch:
            if item['url'] in have_captions:
                continue
            proc = subprocess.run(
                [fim, '--data-dir', str(args.library), 'import-youtube', item['url'], '--language', args.language, '--json'],
                capture_output=True, text=True,
            )
            if proc.returncode == 0:
                have_captions.add(item['url'])
            else:
                print(f"    (captions unavailable/skipped for {item['url']})", flush=True)

        # 3. Auto-locate boards & build extraction manifest
        ext_manifest = args.manifests / f'batch-{tag}-extract.json'
        indices = ','.join(str(k) for k in range(len(batch)))
        print('  [3/4] Auto-detecting boards & orientations...', flush=True)
        subprocess.run([
            sys.executable, str(ROOT / 'scripts/chess_pilot/prepare_manifest.py'),
            '--acquired', str(acq_path),
            '--runtime-site-packages', str(args.runtime_site_packages),
            '--model-onnx', str(args.model_onnx),
            '--caption-library', str(args.library),
            '--output', str(ext_manifest),
            '--indices', indices,
            '--auto-locate',
            '--calibrated',
            '--sidecar-bytes', str(args.sidecar_bytes),
        ], check=True)

        # 4. Run persistent-worker extraction & atomic SQLite publication
        print('  [4/4] Extracting positions and publishing to SQLite...', flush=True)
        res = run_json([fim, '--data-dir', str(args.library), 'chess', 'extract', str(ext_manifest), '--json'])
        (args.manifests / f'batch-{tag}-result.json').write_text(json.dumps(res, indent=2) + '\n')
        occ_total = sum(r.get('occurrences', 0) for r in res.get('results', []))
        print(f"  Batch {bi} COMPLETE: samples={res.get('samples')} occurrences={occ_total} elapsed={res.get('elapsed_ms', 0)/1000:.1f}s peak_rss={res.get('peak_rss_bytes', 0)/(1024*1024):.1f} MiB", flush=True)

    print('\nAll batches complete!', flush=True)


if __name__ == '__main__':
    main()
