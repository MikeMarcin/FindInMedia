"""Native `fim chess extract` end to end, with no Python chess runtime.

Builds two short lossless videos from the rendered vision fixtures with ffmpeg,
then drives the CLI: extraction and publication, SIGINT cancellation that keeps
the earlier generations, checkpoint resume, missing and tampered bundled
models, and an explicit --model-onnx override recorded in run provenance.
Uses only the standard library, ffmpeg and ffprobe; exits 77 without ffmpeg.
"""
import copy
import hashlib
import json
import os
import shutil
import signal
import sqlite3
import subprocess
import sys
import tempfile
import time
import uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FIXTURES = ROOT / 'tests/fixtures/chess_vision'
MODELS = ROOT / 'resources/models'
START = 'rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR'
ENDGAME = '8/5k2/3p4/1p1Pp2p/pP2Pp1P/P4P1K/8/8'
MIDGAME = 'r1bq1rk1/pp2bppp/2n1pn2/3p4/2PP4/2N1PN2/PP2BPPP/R2QKB1R'


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def pin(path):
    path = Path(path).resolve()
    return {'path': str(path), 'sha256': sha(path)}


def uid():
    return str(uuid.uuid4())


def video(ffmpeg, path, frames):
    """Each (png, seconds) shown in turn at 10 fps, encoded losslessly as RGB."""
    command = [ffmpeg, '-v', 'error', '-threads', '1']
    for png, seconds in frames:
        command += ['-loop', '1', '-framerate', '10', '-t', str(seconds), '-i', str(FIXTURES / png)]
    inputs = ''.join(f'[{i}:v]' for i in range(len(frames)))
    command += ['-filter_complex', f'{inputs}concat=n={len(frames)}:v=1:a=0[v]', '-map', '[v]',
                '-c:v', 'ffv1', '-level', '3', '-pix_fmt', 'bgr0', '-y', str(path)]
    subprocess.run(command, check=True)


def manifest(output, ffmpeg, ffprobe, videos):
    template = json.loads((ROOT / 'tests/fixtures/chess/retained-observations.json').read_text())
    qualification = output / 'native-qualification.json'
    qualification.write_text(json.dumps({'origin': 'repository fixture', 'runtime': 'native C++ ONNX Runtime',
                                         'automatic_publication': False}) + '\n')
    runtime = {'ffmpeg': str(Path(ffmpeg).resolve()), 'ffprobe': str(Path(ffprobe).resolve()),
               'qualification': str(qualification.resolve()),
               'pins': [pin(ffmpeg), pin(ffprobe), pin(qualification)]}
    selections = []
    for index, (path, duration) in enumerate(videos):
        header = {key: copy.deepcopy(template[key]) for key in ('schema', 'origin', 'source', 'asset', 'run')}
        header['origin'] = 'authorized-extractor'
        source, asset, run = header['source'], header['asset'], header['run']
        source.update(source_id=uid(), canonical_url='', title=f'Fixture board {index}', playback_uri=str(path))
        source.pop('caption_binding', None)
        asset.update(asset_id=uid(), sha256=sha(path), original_duration_ms=duration, reference=str(path),
                     access_basis='repository fixture', analysis_basis='native extraction verification',
                     cache_basis='disposable local fixture', evidence_ref='rendered permissive piece sets',
                     retention_policy='retain values only',
                     time_map={'kind': 'affine', 'verified': True, 'decoder_origin_ms': 0, 'source_offset_ms': 0})
        run.update(run_id=uid(), checkpoint='SQLite extraction checkpoint',
                   budget={'observations': 0, 'elapsed_ms': 0, 'source_bytes': path.stat().st_size})
        header['segments'] = [{'segment_id': uid(), 'run_id': run['run_id'], 'start_ms': 0, 'end_ms': duration,
                               'layout': 'fixture-autolocate', 'layout_version': f'fixture-{index}-v1',
                               'split': 'development'}]
        layout = {'version': f'fixture-{index}-v1', 'track': 'main', 'crop': [80, 40, 640], 'working_size': 640,
                  'orientation': 'auto', 'auto_locate': True, 'bank_id': 'square-cnn-v1'}
        selections.append({'path': str(path), 'header': header, 'layout': layout, 'time_base': [1, 1000],
                           'decoder_origin_ms': 0, 'source_offset_ms': 0})
    return {'schema': 'findinmedia.chess-extraction.v1', 'job_id': uid(), 'runtime': runtime,
            'sampling': {'refine_hz': 0}, 'selections': selections}


def environment(**extra):
    env = {key: value for key, value in os.environ.items()
           if not key.startswith('PYTHON') and key not in ('VIRTUAL_ENV', 'FIM_CHESS_MODEL_DIR')}
    env.update(extra)
    return env


def cli(binary, library, *args, expected=0, env=None):
    result = subprocess.run([str(binary), '--data-dir', str(library), 'chess', *args, '--json'],
                            capture_output=True, text=True, timeout=600, env=env or environment(),
                            cwd=tempfile.gettempdir())
    assert result.returncode == expected, (args, result.returncode, result.stdout[-2000:], result.stderr[-2000:])
    return json.loads(result.stdout)


def write(path, value):
    path.write_text(json.dumps(value))
    return path


def placements(library, job):
    db = sqlite3.connect(library / 'chess-pilot.sqlite')
    rows = db.execute('select payload from extraction_samples where job_id = ?', (job,)).fetchall()
    db.close()
    return [json.loads(row[0]) for row in rows]


def main():
    binary = Path(sys.argv[1]).resolve()
    ffmpeg, ffprobe = shutil.which('ffmpeg'), shutil.which('ffprobe')
    if not ffmpeg or not ffprobe:
        print('ffmpeg/ffprobe not found; no installation attempted.')
        return 77
    assert b'scripts/chess_pilot' not in binary.read_bytes(), 'the CLI must not reference the Python runtime'

    with tempfile.TemporaryDirectory(prefix='fim-native-extract-') as temporary:
        output = Path(temporary).resolve()
        first, second = output / 'first.mkv', output / 'second.mkv'
        video(ffmpeg, first, [('start-light.png', 2), ('endgame-arrow.png', 2)])
        video(ffmpeg, second, [('midgame-flipped.png', 4)])
        value = manifest(output, ffmpeg, ffprobe, [(first, 4000), (second, 4000)])
        path = write(output / 'manifest.json', value)
        library = output / 'library'

        # Extraction and publication through the native adapter.
        result = cli(binary, library, 'extract', str(path))
        assert result['state'] == 'complete', result
        assert result['model'] == {'model_id': 'square-cnn-v1', 'origin': 'bundled', 'sha256': sha(MODELS / 'square-cnn-v1.onnx')}
        assert all(item['published'] for item in result['results']), result['results']
        rows = placements(library, value['job_id'])
        assert len(rows) == result['samples'] > 0
        seen = {row['placement'] for row in rows if row['status'] == 'board'}
        assert {START, ENDGAME, MIDGAME} <= seen, seen
        assert all(row['calibration']['model_sha256'] == result['model']['sha256'] for row in rows)
        flipped = [row for row in rows if row['placement'] == MIDGAME]
        assert flipped and all(row['orientation'] == 'black_bottom' for row in flipped)
        for selection in value['selections']:
            review = cli(binary, library, 'review', '--run', selection['header']['run']['run_id'])
            assert review['records'], review
        db = sqlite3.connect(library / 'chess-pilot.sqlite')
        generations = db.execute('select * from active_generations order by asset_id').fetchall()
        headers = [json.loads(h[0]) for h in db.execute('select header from runs').fetchall()]
        db.close()
        assert len(generations) == 2
        assert all(h['run']['model_digest'] == result['model']['sha256'] for h in headers if 'extraction_job_id' in h)
        repeated = cli(binary, library, 'extract', str(path))
        assert repeated['results'] == result['results']

        # Cancellation keeps prior generations; the same manifest then resumes.
        again = copy.deepcopy(value)
        again['job_id'] = uid()
        for selection in again['selections']:
            selection['header']['run']['run_id'] = uid()
            selection['header']['segments'][0]['run_id'] = selection['header']['run']['run_id']
            selection['header']['segments'][0]['segment_id'] = uid()
        again_path = write(output / 'again.json', again)
        process = subprocess.Popen([str(binary), '--data-dir', str(library), 'chess', 'extract', str(again_path), '--json'],
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=environment(),
                                   cwd=tempfile.gettempdir())
        deadline = time.monotonic() + 300
        while time.monotonic() < deadline:
            time.sleep(0.2)
            status = subprocess.run([str(binary), '--data-dir', str(library), 'chess', 'extract-status', '--run',
                                     again['job_id'], '--json'], capture_output=True, text=True, env=environment())
            if status.returncode == 0 and json.loads(status.stdout).get('samples', 0) > 0:
                break
            assert process.poll() is None, process.communicate()
        process.send_signal(signal.SIGINT)
        stdout, _ = process.communicate(timeout=120)
        assert process.returncode == 1 and json.loads(stdout)['error'] == 'cancelled', stdout
        state = cli(binary, library, 'extract-status', '--run', again['job_id'])
        assert state['state'] == 'cancelled' and state['samples'] > 0, state
        interrupted_samples = state['samples']
        db = sqlite3.connect(library / 'chess-pilot.sqlite')
        assert db.execute('select * from active_generations order by asset_id').fetchall() == generations
        db.close()
        resumed = cli(binary, library, 'extract', str(again_path))
        assert resumed['state'] == 'complete' and resumed['samples'] >= interrupted_samples, resumed
        assert resumed['samples'] == result['samples'], (resumed['samples'], result['samples'])
        db = sqlite3.connect(library / 'chess-pilot.sqlite')
        stored = db.execute('select count(*) from extraction_samples where job_id = ?', (again['job_id'],)).fetchone()[0]
        db.close()
        assert stored == resumed['samples'], ('resume keeps each sample once', stored, resumed['samples'])

        # Missing and tampered bundled models fail before any frame or row.
        for name, prepare, error in [
                ('missing', lambda d: None, 'chess_model_missing'),
                ('tampered', lambda d: (shutil.copy(MODELS / 'square-cnn-v1.json', d),
                                        (d / 'square-cnn-v1.onnx').write_bytes(b'\0' + (MODELS / 'square-cnn-v1.onnx').read_bytes()[1:])),
                 'chess_model_integrity_failed'),
                ('manifest-only', lambda d: shutil.copy(MODELS / 'square-cnn-v1.json', d), 'chess_model_missing')]:
            models = output / f'models-{name}'
            models.mkdir()
            prepare(models)
            fresh = output / f'library-{name}'
            failed = cli(binary, fresh, 'extract', str(path), expected=1, env=environment(FIM_CHESS_MODEL_DIR=str(models)))
            assert failed['error'] == error, (name, failed)
            assert not (fresh / 'chess-pilot.sqlite').exists() or sqlite3.connect(fresh / 'chess-pilot.sqlite').execute(
                'select count(*) from extraction_samples').fetchone()[0] == 0, name

        # An explicit override is hashed and recorded in run provenance.
        override = output / 'override.onnx'
        shutil.copy(MODELS / 'square-cnn-v1.onnx', override)
        single = copy.deepcopy(value)
        single['job_id'] = uid()
        for selection in single['selections']:
            selection['header']['run']['run_id'] = uid()
            selection['header']['segments'][0]['run_id'] = selection['header']['run']['run_id']
            selection['header']['segments'][0]['segment_id'] = uid()
        single_path = write(output / 'override.json', single)
        overridden = cli(binary, output / 'library-override', 'extract', str(single_path), '--model-onnx', str(override))
        assert overridden['state'] == 'complete' and overridden['model']['origin'] == 'override'
        assert overridden['model']['sha256'] == sha(override)
        db = sqlite3.connect(output / 'library-override' / 'chess-pilot.sqlite')
        digests = {json.loads(h[0])['run']['model_digest'] for h in db.execute('select header from runs').fetchall()}
        db.close()
        assert digests == {sha(override)}, digests
        print(json.dumps({'samples': result['samples'], 'placements': sorted(seen), 'interrupted_samples': interrupted_samples}))
    return 0


if __name__ == '__main__':
    sys.exit(main())
