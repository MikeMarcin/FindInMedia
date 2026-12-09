"""Resumable, repertoire-targeted multi-channel/playlist batch indexer for FindInMedia.

Features:
- Resolves one or more YouTube playlist or channel URLs (`--playlist`, `--channel`).
- Filters candidate videos by regex (`--query`) and/or automatically infers repertoire
  keywords from a local ChessStudyBuddy SQLite library (`--from-study-db --player`).
- Skips already-indexed videos cleanly (`chess-pilot.sqlite`).
- Supports compact 2Hz scout-only extraction (`--compact`, ~3.5x smaller SQLite & faster).
- Supports chunking longer videos across consecutive segments (`--full-video`).
- Optional automatic MP4 cleanup after atomic publication (`--cleanup-video`).
- Gentle pacing + HTTP 429 bailout for YouTube captions (`--caption-delay`).
"""
import argparse
import collections
import hashlib
import json
import pathlib
import re
import sqlite3
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]

OPENING_STOPWORDS = {
    'defense', 'defence', 'opening', 'game', 'variation', 'system', 'attack', 'gambit',
    'declined', 'accepted', 'classical', 'modern', 'main', 'line', 'counter', 'closed',
    'open', 'exchange', 'advance', 'with', 'without', 'other', 'normal', 'regular',
    'anti', 'deferred', 'improved', 'queens', 'kings', 'pawn', 'knight', 'bishop',
}


def run_json(cmd, check=True):
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if check and proc.returncode != 0:
        raise RuntimeError(
            f"Command failed ({proc.returncode}): {' '.join(cmd)}\nSTDOUT: {proc.stdout}\nSTDERR: {proc.stderr}"
        )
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
            join assets a on a.source_id = s.source_id
            join active_generations ag on ag.asset_id = a.asset_id
        ''').fetchall()
        return {r[0] for r in rows if r and r[0]}
    except sqlite3.Error:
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


def infer_repertoire_keywords(study_db: pathlib.Path, player: str, top_n: int = 5) -> list[str]:
    """Read the learner's most frequently played opening family names from ChessStudyBuddy."""
    if not study_db.is_file():
        raise FileNotFoundError(f'ChessStudyBuddy database not found: {study_db}')
    conn = sqlite3.connect(f'file:{study_db}?mode=ro', uri=True)
    try:
        rows = conn.execute(
            '''SELECT g.opening, s.raw_json FROM games g
               LEFT JOIN source_games s ON s.game_id = g.id
               WHERE g.white = ? COLLATE NOCASE OR g.black = ? COLLATE NOCASE
               ORDER BY g.id DESC LIMIT 300''',
            (player, player),
        ).fetchall()
    finally:
        conn.close()
    eco_re = re.compile(r'\[ECOUrl\s+"https?://[^"]+/openings/([^"]+)"\]')
    counts: collections.Counter[str] = collections.Counter()
    for opening, raw_json in rows:
        label = (opening or '').strip()
        if not label and raw_json:
            try:
                pgn = json.loads(raw_json).get('pgn', '')
                m = eco_re.search(pgn)
                if m:
                    label = m.group(1).replace('-', ' ')
            except Exception:
                pass
        if not label:
            continue
        low = label.lower()
        if 'caro kann' in low or 'caro-kann' in low:
            counts['Caro-Kann'] += 1
        elif 'jobava' in low or 'chigorin' in low:
            counts['Jobava'] += 1
            counts['London'] += 1
        elif 'london' in low:
            counts['London'] += 1
        else:
            family = re.split(r'[:,]', label, maxsplit=1)[0].strip()
            words = [w for w in re.findall(r"[A-Za-z']{4,}", family) if w.lower() not in OPENING_STOPWORDS]
            if words:
                counts[words[0]] += 1
    return [kw for kw, _ in counts.most_common(top_n)]


def build_segments(item: dict, *, clip_ms: int, full_video: bool, max_video_ms: int) -> list[dict]:
    dur_ms = int(item.get('duration_ms') or clip_ms)
    if dur_ms <= 65_000:
        usable_end = max(3_000, min(dur_ms - 500, clip_ms))
    else:
        usable_end = max(60_000, min(dur_ms - 5_000, max_video_ms))
    if not full_video:
        return [dict(item, start_ms=0, end_ms=min(clip_ms, usable_end))]
    chunks = []
    start = 0
    while start < usable_end:
        end = min(usable_end, start + clip_ms)
        if end - start < 30_000 and chunks:
            break
        chunks.append(dict(item, start_ms=start, end_ms=end))
        start = end
    return chunks


def group_distinct_batches(segments: list[dict]) -> list[list[dict]]:
    """Pair segments into batches of 2-3 ensuring every selection in a batch has a distinct video URL."""
    # Round-robin across videos so multi-segment (--full-video) chunks never share a batch
    by_url: dict[str, list[dict]] = {}
    for seg in segments:
        by_url.setdefault(seg['url'], []).append(seg)
    interleaved: list[dict] = []
    queues = list(by_url.values())
    while queues:
        next_q = []
        for q in queues:
            interleaved.append(q.pop(0))
            if q:
                next_q.append(q)
        queues = next_q

    batches: list[list[dict]] = []
    remaining = list(interleaved)
    while len(remaining) >= 2:
        batch: list[dict] = []
        used_urls: set[str] = set()
        target = 3 if len(remaining) == 3 else 2
        idx = 0
        while idx < len(remaining) and len(batch) < target:
            cand = remaining[idx]
            if cand['url'] not in used_urls:
                batch.append(remaining.pop(idx))
                used_urls.add(cand['url'])
            else:
                idx += 1
        if len(batch) >= 2:
            batches.append(batch)
        else:
            break
    return batches


def main():
    parser = argparse.ArgumentParser(description='Repertoire-targeted multi-channel/playlist chess video indexer')
    parser.add_argument('--fim', type=pathlib.Path, default=ROOT / 'build/dev/fim')
    parser.add_argument('--playlist', action='append', default=[], help='YouTube playlist URL (may repeat)')
    parser.add_argument('--channel', action='append', default=[], help='YouTube channel or /videos or /shorts URL (may repeat)')
    parser.add_argument('--video', action='append', default=[], help='Direct YouTube video or /shorts/ URL (may repeat)')
    parser.add_argument('--include-shorts', action='store_true',
                        help='Also resolve /shorts tabs on @channel inputs and admit videos down to --min-duration-ms')
    parser.add_argument('--min-duration-ms', type=int, default=None,
                        help='Minimum video duration in ms (default 10000 with --include-shorts or --video, else 60000)')
    parser.add_argument('--max-pages', type=int, default=20,
                        help='Max 50-item pages to walk per channel/playlist (default 20 = up to 1,000 videos/channel)')
    parser.add_argument('--compact-every', type=int, default=4,
                        help='Run `fim chess compact` every N batches when --compact is set (default 4)')
    parser.add_argument('--continue-on-error', action='store_true',
                        help='Log failed batches to failed-batches.jsonl and continue indexing remaining videos')
    parser.add_argument('--query', default='', help='Optional case-insensitive regex to filter video titles (e.g. "Caro-Kann|Jobava")')
    parser.add_argument('--from-study-db', type=pathlib.Path, default=None,
                        help='Optional ChessStudyBuddy library.sqlite3 to auto-infer repertoire title keywords')
    parser.add_argument('--player', default='', help='Player username for --from-study-db')
    parser.add_argument('--library', required=True, type=pathlib.Path, help='Target FindInMedia data directory')
    parser.add_argument('--corpus', required=True, type=pathlib.Path, help='Persistent video acquisition directory')
    parser.add_argument('--manifests', required=True, type=pathlib.Path, help='Directory for batch manifests')
    parser.add_argument('--runtime-site-packages', required=True, type=pathlib.Path)
    parser.add_argument('--model-onnx', required=True, type=pathlib.Path)
    parser.add_argument('--limit-per-source', '--limit-per-playlist', dest='limit_per_source', type=int, default=12,
                        help='Max matching videos to queue per channel/playlist')
    parser.add_argument('--max-videos', type=int, default=10, help='Overall cap on new videos queued in this run')
    parser.add_argument('--clip-ms', type=int, default=600_000,
                        help='Analyzed milliseconds per segment (default 10 min; max 15 min per 2-segment batch)')
    parser.add_argument('--full-video', action='store_true',
                        help='Chunk videos longer than --clip-ms into consecutive segments up to --max-video-ms')
    parser.add_argument('--max-video-ms', type=int, default=1_800_000,
                        help='Maximum total duration indexed per video when --full-video is set (default 30 min)')
    parser.add_argument('--compact', action='store_true',
                        help='Use compact 2Hz scout-only extraction (~3.5x smaller SQLite & faster)')
    parser.add_argument('--cleanup-video', action='store_true',
                        help='Delete acquired temporary MP4s from --corpus after each batch publishes cleanly')
    parser.add_argument('--skip-captions', action='store_true', help='Skip YouTube subtitle download step')
    parser.add_argument('--caption-delay', type=float, default=4.0,
                        help='Seconds to pause between YouTube caption downloads to avoid HTTP 429')
    parser.add_argument('--sidecar-bytes', type=int, default=2 * 1024 * 1024 * 1024,
                        help='Explicit sidecar size cap (default 2 GiB)')
    parser.add_argument('--language', default='en')
    parser.add_argument('--dry-run', action='store_true', help='List matched videos and planned batches without downloading')
    args = parser.parse_args()

    sources = list(args.playlist) + list(args.video)
    for ch in args.channel:
        sources.append(ch)
        if args.include_shorts and not ch.rstrip('/').endswith(('/shorts', '/playlists')):
            base_ch = ch.rstrip('/')
            if base_ch.endswith('/videos'):
                base_ch = base_ch[:-len('/videos')]
            sources.append(base_ch + '/shorts')
    if not sources:
        parser.error('Provide at least one --playlist, --channel, or --video URL')
    if args.clip_ms > 900_000:
        raise ValueError('--clip-ms must be <= 900000 (15 min) so 2-segment batches fit the 30-min job cap')

    default_min_dur = 10_000 if (args.include_shorts or args.video or any('/shorts' in s for s in sources)) else 60_000
    min_duration_ms = default_min_dur if args.min_duration_ms is None else args.min_duration_ms

    patterns = []
    if args.query:
        patterns.append(args.query)
    if args.from_study_db:
        if not args.player:
            parser.error('--from-study-db requires --player')
        kws = infer_repertoire_keywords(args.from_study_db, args.player)
        print(f"Inferred repertoire keywords for {args.player}: {kws}", flush=True)
        if kws:
            patterns.append('|'.join(re.escape(k) for k in kws))
    title_re = re.compile('|'.join(f'(?:{p})' for p in patterns), re.IGNORECASE) if patterns else None

    fim = str(args.fim.resolve())
    args.library.mkdir(parents=True, exist_ok=True)
    args.corpus.mkdir(parents=True, exist_ok=True)
    args.manifests.mkdir(parents=True, exist_ok=True)

    done_urls = already_indexed_urls(args.library)
    have_captions = caption_urls(args.library)
    print(f'Target library {args.library} currently has {len(done_urls)} indexed videos and {len(have_captions)} caption tracks.', flush=True)

    pending_segments = []
    seen_urls = set(done_urls)
    queued_videos = 0

    for src_url in sources:
        if queued_videos >= args.max_videos:
            break
        added_here = 0
        total_seen_src = 0
        offset = 0
        pages_walked = 0
        while added_here < args.limit_per_source and queued_videos < args.max_videos and pages_walked < args.max_pages:
            print(f'Resolving {src_url} (offset={offset}) ...', flush=True)
            cmd = [fim, '--data-dir', str(args.corpus), 'source', 'resolve', '--url', src_url, '--json']
            if offset > 0:
                cmd.extend(['--offset', str(offset)])
            try:
                resolved = run_json(cmd)
            except Exception as exc:
                msg = str(exc)
                if 'does not have a shorts tab' in msg.lower() or (args.continue_on_error and src_url.rstrip('/').endswith('/shorts')):
                    print(f'  (no /shorts tab available for {src_url}, skipping)', flush=True)
                    break
                if args.continue_on_error:
                    print(f'  (resolve failed for {src_url}, skipping: {msg[:180]})', flush=True)
                    break
                raise
            snap = resolved['snapshot']
            entries = resolved.get('entries', [])
            total_seen_src += len(entries)
            pages_walked += 1
            for e in entries:
                if added_here >= args.limit_per_source or queued_videos >= args.max_videos:
                    break
                url = e.get('url') or e.get('canonical_url')
                title = e.get('title', url or '')
                if not url or url in seen_urls:
                    continue
                if title_re and not title_re.search(title):
                    continue
                raw_dur = e.get('duration_ms')
                item_source_url = src_url
                item_snap = snap
                if raw_dur is None:
                    # Flat /shorts tabs omit exact duration_ms; resolve single-video metadata so
                    # start_ms..end_ms never exceeds a Short's actual length.
                    try:
                        v_res = run_json([fim, '--data-dir', str(args.corpus), 'source', 'resolve', '--url', url, '--json'])
                        v_entries = v_res.get('entries') or []
                        if v_entries and v_entries[0].get('duration_ms'):
                            raw_dur = v_entries[0]['duration_ms']
                            item_source_url = url
                            item_snap = v_res['snapshot']
                    except Exception:
                        raw_dur = 58_000 if '/shorts' in src_url else args.clip_ms
                dur_ms = int(raw_dur or (58_000 if '/shorts' in src_url else args.clip_ms))
                if dur_ms < min_duration_ms:
                    continue
                base_item = {
                    'url': url,
                    'title': title,
                    'creator': e.get('creator') or resolved.get('creator', ''),
                    'source_url': item_source_url,
                    'snapshot': item_snap,
                    'duration_ms': dur_ms,
                }
                segs = build_segments(base_item, clip_ms=args.clip_ms, full_video=args.full_video, max_video_ms=args.max_video_ms)
                pending_segments.extend(segs)
                seen_urls.add(url)
                added_here += 1
                queued_videos += 1
            if not resolved.get('has_more') or not entries:
                break
            offset = int(resolved.get('next_offset') or (offset + len(entries)))
        print(f'  Matched {added_here} new video(s) from {total_seen_src} resolved entries ({pages_walked} page(s))', flush=True)

    if len(pending_segments) == 0:
        print('No new matching videos to index!', flush=True)
        return
    if len(pending_segments) == 1:
        print('Only 1 segment queued; fim extract requires 2-3 selections per batch. Broaden --query or add another source.', flush=True)
        return

    batches = group_distinct_batches(pending_segments)

    print(f'Planned {len(pending_segments)} segment(s) across {queued_videos} video(s) in {len(batches)} batch(es).', flush=True)
    if args.dry_run:
        for bi, batch in enumerate(batches, 1):
            print(f'  Batch {bi}:')
            for item in batch:
                print(f"    - [{item['creator']}] {item['title']} ({item['start_ms']//1000}s..{item['end_ms']//1000}s) {item['url']}")
        return

    caption_rate_limited = False
    completed_batches = 0
    failed_batches = 0
    for bi, batch in enumerate(batches, 1):
        if len(batch) == 3:
            for item in batch:
                item['end_ms'] = min(item['end_ms'], item['start_ms'] + 600_000)

        tag = hashlib.sha256(('|'.join(f"{x['url']}@{x['start_ms']}" for x in batch)).encode()).hexdigest()[:10]
        print(f'\n=== Batch {bi}/{len(batches)} ({tag}) ===', flush=True)
        for item in batch:
            print(f"  - [{item['creator']}] {item['title']} ({item['start_ms']//1000}s..{item['end_ms']//1000}s)", flush=True)

        sel_path = args.manifests / f'batch-{tag}-selection.json'
        sel_path.write_text(json.dumps({
            'schema': 'findinmedia.pilot-selection.v1',
            'access_basis': 'Owner authorizes ordinary public YouTube intake for local repertoire indexing; public yt-dlp route only',
            'cache_policy': f'Temporary/persistent local corpus under {args.corpus}; local personal study only, no redistribution',
            'status': f'repertoire batch {bi}/{len(batches)}',
            'selections': [{k: item[k] for k in ('url', 'source_url', 'snapshot', 'start_ms', 'end_ms')} for item in batch],
        }, indent=2) + '\n')

        acq_path = args.manifests / f'batch-{tag}-acquired.json'
        acq = None
        try:
            print('  [1/4] Acquiring video streams...', flush=True)
            acq = run_json([fim, '--data-dir', str(args.corpus), 'source', 'acquire', '--selection', str(sel_path), '--json'])
            # Attach discovered creator metadata onto acquired assets so prepare_manifest.py preserves it even if captions fail
            for asset, item in zip(acq.get('assets', []), batch):
                if item.get('creator') and not asset.get('creator'):
                    asset['creator'] = item['creator']
                if item.get('title') and not asset.get('title'):
                    asset['title'] = item['title']
            acq_path.write_text(json.dumps(acq, indent=2) + '\n')

            print('  [2/4] Importing YouTube captions...', flush=True)
            if not args.skip_captions and not caption_rate_limited:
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
                        if '429' in proc.stdout or '429' in proc.stderr:
                            print('    (YouTube HTTP 429 rate limit hit; pausing remaining caption downloads for this run)', flush=True)
                            caption_rate_limited = True
                            break
                        print(f"    (captions unavailable/skipped for {item['url']})", flush=True)
                    if args.caption_delay > 0:
                        time.sleep(args.caption_delay)
            else:
                print('    (captions skipped)', flush=True)

            ext_manifest = args.manifests / f'batch-{tag}-extract.json'
            indices = ','.join(str(k) for k in range(len(batch)))
            print('  [3/4] Auto-detecting boards & orientations...', flush=True)
            prep_cmd = [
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
            ]
            if args.compact:
                prep_cmd.append('--no-refine')
            subprocess.run(prep_cmd, check=True)

            print('  [4/4] Extracting positions and publishing to SQLite...', flush=True)
            res = run_json([fim, '--data-dir', str(args.library), 'chess', 'extract', str(ext_manifest), '--json'])
            (args.manifests / f'batch-{tag}-result.json').write_text(json.dumps(res, indent=2) + '\n')
            occ_total = sum(r.get('occurrences', 0) for r in res.get('results', []))
            completed_batches += 1
            print(
                f"  Batch {bi} COMPLETE: samples={res.get('samples')} occurrences={occ_total} "
                f"elapsed={res.get('elapsed_ms', 0)/1000:.1f}s peak_rss={res.get('peak_rss_bytes', 0)/(1024*1024):.1f} MiB",
                flush=True,
            )
            if args.compact and args.compact_every > 0 and (completed_batches % args.compact_every == 0):
                cres = run_json([fim, '--data-dir', str(args.library), 'chess', 'compact', '--json'])
                print(
                    f"  Compacted SQLite: {cres['bytes_before']/(1024*1024):.1f} MiB -> "
                    f"{cres['bytes_after']/(1024*1024):.1f} MiB "
                    f"(pruned {cres['pruned_samples']} samples, {cres['pruned_observations']} observations)",
                    flush=True,
                )
        except Exception as exc:
            failed_batches += 1
            if not args.continue_on_error:
                raise
            print(f'  Batch {bi} FAILED (continuing): {exc}', flush=True)
            with (args.manifests / 'failed-batches.jsonl').open('a', encoding='utf-8') as fh:
                fh.write(json.dumps({'tag': tag, 'urls': [x['url'] for x in batch], 'error': str(exc)[:600]}) + '\n')
        finally:
            if args.cleanup_video and acq is not None:
                removed = 0
                for asset in acq.get('assets', []):
                    p = pathlib.Path(asset.get('path', ''))
                    if p.is_file() and str(args.corpus.resolve()) in str(p.resolve()):
                        p.unlink(missing_ok=True)
                        removed += 1
                if removed:
                    print(f'  Cleaned up {removed} temporary MP4 file(s) from {args.corpus}.', flush=True)

    if args.compact and completed_batches > 0 and (args.compact_every <= 0 or completed_batches % args.compact_every != 0):
        cres = run_json([fim, '--data-dir', str(args.library), 'chess', 'compact', '--json'])
        print(
            f"\nFinal SQLite compaction: {cres['bytes_before']/(1024*1024):.1f} MiB -> "
            f"{cres['bytes_after']/(1024*1024):.1f} MiB "
            f"(pruned {cres['pruned_samples']} samples, {cres['pruned_observations']} observations)",
            flush=True,
        )

    print(f'\nAll batches finished! ({completed_batches} succeeded, {failed_batches} failed)', flush=True)


if __name__ == '__main__':
    main()
