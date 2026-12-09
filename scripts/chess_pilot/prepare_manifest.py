"""Build a pinned `findinmedia.chess-extraction.v1` manifest with automatic board localization.

Inspects a few frames of each acquired video with `locator.detect_boards` and
`OnnxAdapter` to discover the chessboard bounding box `[x, y, size]` and board
orientation (`white_bottom` / `black_bottom`) automatically—no hand-measured
pixel crops required. Also enables runtime `auto_locate` tracking when requested.
"""
import argparse
import collections
from fractions import Fraction
import hashlib
import json
import pathlib
import shutil
import sqlite3
import subprocess
import sys
import uuid

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]


def sha256_file(path: pathlib.Path) -> str:
    h = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest()


def pin(path: pathlib.Path) -> dict:
    resolved = path.resolve()
    return {'path': str(resolved), 'sha256': sha256_file(resolved)}


def sample_frame(ffmpeg: str, video_path: str, width: int, height: int, sec: float):
    cmd = [
        ffmpeg, '-v', 'error', '-ss', f'{sec:.3f}', '-i', video_path,
        '-frames:v', '1', '-f', 'rawvideo', '-pix_fmt', 'rgb24', 'pipe:1',
    ]
    raw = subprocess.check_output(cmd)
    if len(raw) != width * height * 3:
        return None
    return np.frombuffer(raw, dtype=np.uint8).reshape((height, width, 3))


def discover_video_layout(ffmpeg, cv2, model_path, asset, probe_points=None):
    """Automatically detect dominant chessboard [x, y, size] and orientation for a video clip."""
    from scripts.chess_pilot.locator import detect_boards
    from scripts.chess_pilot.nn_adapter import OnnxAdapter
    from scripts.chess_pilot.adapter import Layout

    clock = asset['clock']
    w, h = int(clock['width']), int(clock['height'])
    start_s = asset['selection']['start_ms'] / 1000.0
    end_s = asset['selection']['end_ms'] / 1000.0
    span_s = max(1.0, end_s - start_s)
    if probe_points is None:
        if span_s <= 70.0:
            # Dense probing across YouTube Shorts (15-65s)
            probe_points = (2, 5, 9, 14, 20, 27, 35, 45, 55)
        else:
            probe_points = (5, 20, 45, 90, 180, 300, 450)

    adapter = OnnxAdapter(cv2, str(model_path), auto_locate=False)
    boxes = []
    orientations = collections.Counter()

    for offset in probe_points:
        t = start_s + offset
        if t >= end_s:
            continue
        rgb = sample_frame(ffmpeg, asset['path'], w, h, t)
        if rgb is None:
            continue
        boards = detect_boards(rgb, min_size=256, max_boards=1)
        if not boards:
            continue
        b = boards[0]
        boxes.append((b.x, b.y, b.size))
        lay = Layout('probe-v1', 'main', (b.x, b.y, b.size, b.size), 'auto')
        res = adapter.inspect(rgb, int(t * 1000), [1, 1000], [lay], selected_track='main')
        ori = res.get('orientation')
        if ori in ('white_bottom', 'black_bottom'):
            orientations[ori] += 1

    if not boxes:
        raise RuntimeError(f"No chessboard detected in {asset['path']}")

    # Robust median box across probed timestamps
    xs, ys, ss = zip(*boxes)
    crop = [int(round(float(np.median(xs)))), int(round(float(np.median(ys)))), int(round(float(np.median(ss))))]
    orientation = orientations.most_common(1)[0][0] if orientations else None
    return crop, orientation, len(boxes)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--acquired', required=True, type=pathlib.Path)
    parser.add_argument('--runtime-site-packages', required=True, type=pathlib.Path)
    parser.add_argument('--model-onnx', required=True, type=pathlib.Path)
    parser.add_argument('--output', required=True, type=pathlib.Path)
    parser.add_argument('--indices', default='0,1', help='Comma-separated asset indices to include (2 or 3)')
    parser.add_argument('--end-ms', type=int, default=None, help='Optional cap on segment end_ms for fast iteration')
    parser.add_argument('--auto-locate', action='store_true', help='Enable frame-by-frame dynamic board tracking in runtime')
    parser.add_argument('--calibrated', action='store_true', help='Mark manifest calibration_accepted=true for automatic query hits')
    parser.add_argument('--min-prob', type=float, default=0.85)
    parser.add_argument('--min-margin', type=float, default=0.40)
    parser.add_argument('--caption-library', type=pathlib.Path, default=None,
                        help='Optional FindInMedia data directory containing library.sqlite3 to auto-bind captions and titles')
    parser.add_argument('--sidecar-bytes', type=int, default=None,
                        help='Optional explicit limits.sidecar_bytes override for multi-batch playlist libraries')
    parser.add_argument('--no-refine', action='store_true',
                        help='Use compact 2Hz scout-only sampling (skip 10Hz refinement for ~3.5x smaller/faster bulk indexing)')
    parser.add_argument('--creator', default='', help='Optional default creator name when caption library has no title/creator metadata')
    args = parser.parse_args()

    sys.path.insert(0, str(ROOT))
    sys.path.insert(0, str(args.runtime_site_packages.resolve()))
    import cv2

    acq = json.loads(args.acquired.read_text())
    selected_indices = [int(x.strip()) for x in args.indices.split(',') if x.strip()]
    if not (2 <= len(selected_indices) <= 3):
        raise ValueError('fim chess extract requires 2 or 3 selections')

    ffmpeg = str(pathlib.Path(shutil.which('ffmpeg')).resolve())
    ffprobe = str(pathlib.Path(shutil.which('ffprobe')).resolve())
    python_exe = str(pathlib.Path(sys.executable).resolve())
    model_resolved = args.model_onnx.resolve()

    qualification = args.output.resolve().parent / (args.output.stem + '.qualification.json')
    qualification.parent.mkdir(parents=True, exist_ok=True)
    qualification.write_text(json.dumps({
        'origin': 'local-synthetic-open-svg-onnx',
        'authorization': acq['selection']['access_basis'],
        'model_onnx': str(model_resolved),
        'model_sha256': sha256_file(model_resolved),
        'automatic_publication': bool(args.calibrated),
    }, indent=2) + '\n')

    pin_paths = [
        pathlib.Path(python_exe),
        pathlib.Path(ffmpeg),
        pathlib.Path(ffprobe),
        qualification,
        model_resolved,
        args.runtime_site_packages / 'cv2/cv2.abi3.so',
        args.runtime_site_packages / 'cv2/LICENSE.txt',
        args.runtime_site_packages / 'cv2/LICENSE-3RD-PARTY.txt',
    ] + [ROOT / 'scripts/chess_pilot' / name for name in (
        'runtime.py', 'adapter.py', 'templates.py', 'rules.py', 'nn_adapter.py', 'locator.py',
    )]

    runtime_cfg = {
        'python': python_exe,
        'ffmpeg': ffmpeg,
        'ffprobe': ffprobe,
        'opencv_runtime': str(args.runtime_site_packages.resolve()),
        'opencv_version': cv2.__version__,
        'qualification': str(qualification),
        'pins': [pin(p) for p in pin_paths],
    }

    caption_index = {}
    catalog_meta = {}
    caption_db_path = None
    if args.caption_library:
        candidate = (args.caption_library / 'library.sqlite3').resolve()
        if candidate.is_file():
            caption_db_path = str(candidate)
            conn = sqlite3.connect(f'file:{candidate}?mode=ro', uri=True)
            for media_id, title, source_key, playback_uri in conn.execute(
                'select id, title, source_key, playback_uri from media'
            ):
                caption_index[playback_uri] = {
                    'media_id': int(media_id),
                    'title': title,
                    'source_key': source_key,
                    'playback_uri': playback_uri,
                }
            conn.close()
        sources_db = (args.caption_library / 'youtube-sources.sqlite').resolve()
        if sources_db.is_file():
            conn = sqlite3.connect(f'file:{sources_db}?mode=ro', uri=True)
            for row_url, row_title, row_creator in conn.execute(
                'select url, title, creator from batch_items where title != "" or creator != ""'
            ):
                catalog_meta[row_url] = {
                    'title': row_title,
                    'creator': row_creator,
                }
            conn.close()

    template = json.loads((ROOT / 'tests/fixtures/chess/retained-observations.json').read_text())
    selections = []
    for idx in selected_indices:
        asset = acq['assets'][idx]
        crop, orientation, n_found = discover_video_layout(ffmpeg, cv2, model_resolved, asset)
        print(f"Asset {idx} ({asset['selection']['url']}): auto-detected crop={crop}, orientation={orientation} ({n_found} frames)")

        clock = asset['clock']
        tb = Fraction(clock['time_base'])
        start_ms = int(asset['selection']['start_ms'])
        end_ms = int(args.end_ms) if args.end_ms is not None else int(asset['selection']['end_ms'])

        source_id = str(uuid.uuid4())
        asset_id = str(uuid.uuid4())
        run_id = str(uuid.uuid4())
        segment_id = str(uuid.uuid4())

        url = asset['selection']['url']
        cap = caption_index.get(url)
        cat = catalog_meta.get(url, {})
        creator = (
            asset.get('creator')
            or asset.get('selection', {}).get('creator')
            or cat.get('creator')
            or args.creator
            or 'YouTube Creator'
        )
        title = (
            (cap['title'] if cap and cap['title'] and cap['title'] != 'YouTube video' else '')
            or cat.get('title')
            or asset.get('title')
            or (cap['title'] if cap and cap['title'] else '')
            or f"{creator} ({url.split('=')[-1]})"
        )
        source_obj = {
            'source_id': source_id,
            'source_kind': 'youtube_video',
            'canonical_url': url,
            'title': title,
            'creator': creator,
            'playback_uri': url,
            'collection_urls': [asset['selection']['source_url']],
        }
        if cap and caption_db_path:
            source_obj['caption_binding'] = {
                'library_path': caption_db_path,
                'media_id': cap['media_id'],
                'source_key': cap['source_key'],
                'playback_uri': cap['playback_uri'],
            }

        header = {
            'schema': template['schema'],
            'origin': 'authorized-extractor',
            'source': source_obj,
            'asset': {
                'asset_id': asset_id,
                'sha256': asset['sha256'],
                'original_duration_ms': int(clock['duration_ms']),
                'reference': asset['path'],
                'access_basis': acq['selection']['access_basis'],
                'analysis_basis': 'Local board extraction via open-licensed synthetic SquareCNN ONNX model',
                'cache_basis': acq['selection']['cache_policy'],
                'evidence_ref': str(args.acquired.resolve()),
                'retention_policy': 'retain values only',
                'time_map': {
                    'kind': 'affine',
                    'verified': True,
                    'decoder_origin_ms': int(Fraction(clock['start_time']) * 1000),
                    'source_offset_ms': int(clock['source_offset_ms']),
                },
            },
            'run': {
                'run_id': run_id,
                'extractor_digest': sha256_file(ROOT / 'scripts/chess_pilot/nn_adapter.py'),
                'model_digest': sha256_file(model_resolved),
                'config_digest': sha256_file(qualification),
                'rules_digest': sha256_file(ROOT / 'scripts/chess_pilot/rules.py'),
                'tool_version': f'square-cnn-onnx ({model_resolved.name})',
                'build_version': 'findinmedia-chess-pilot-v1',
                'checkpoint': 'SQLite extraction checkpoint',
                'budget': {'observations': 0, 'elapsed_ms': 0, 'source_bytes': int(asset['bytes'])},
            },
            'segments': [{
                'segment_id': segment_id,
                'run_id': run_id,
                'start_ms': start_ms,
                'end_ms': end_ms,
                'layout': 'auto-detected-digital-board',
                'layout_version': f'auto-{idx}-v1',
                'split': 'development',
            }],
        }

        layout = {
            'version': f'auto-{idx}-v1',
            'track': 'main',
            'crop': crop,
            'working_size': 400,
            'orientation': 'auto' if args.auto_locate else orientation,
            'threshold': 0.02,
            'margin': 0.002,
            'bank_id': 'square-cnn-v1',
            'model_path': str(model_resolved),
            'min_prob': args.min_prob,
            'min_margin': args.min_margin,
            'auto_locate': bool(args.auto_locate),
            'calibration_accepted': bool(args.calibrated),
        }

        selections.append({
            'path': asset['path'],
            'width': int(clock['width']),
            'height': int(clock['height']),
            'header': header,
            'layout': layout,
            'time_base': [tb.numerator, tb.denominator],
            'decoder_origin_ms': int(Fraction(clock['start_time']) * 1000),
            'source_offset_ms': int(clock['source_offset_ms']),
        })

    manifest = {
        'schema': 'findinmedia.chess-extraction.v1',
        'job_id': str(uuid.uuid4()),
        'runtime': runtime_cfg,
        'selections': selections,
    }
    if args.sidecar_bytes is not None:
        manifest['limits'] = {'sidecar_bytes': int(args.sidecar_bytes)}
    if args.no_refine:
        manifest['sampling'] = {'refine_hz': 0}
    args.output.write_text(json.dumps(manifest, indent=2) + '\n')
    print(f'Wrote manifest {args.output} ({len(selections)} selections)')


if __name__ == '__main__':
    main()
