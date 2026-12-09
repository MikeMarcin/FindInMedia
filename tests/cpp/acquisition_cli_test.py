#!/usr/bin/env python3
"""Offline public local-source admission and acquisition fault contracts."""
import copy
import hashlib
import json
import os
from pathlib import Path
import signal
import sqlite3
import subprocess
import sys
import tempfile
import time

exe, fixture = (str(Path(arg).resolve()) for arg in sys.argv[1:3])
with tempfile.TemporaryDirectory(prefix='fim-acquisition-test-') as name:
    root = Path(name).resolve()
    sources = [root / f'original-{i}.mp4' for i in range(2)]
    for i, source in enumerate(sources):
        source.write_bytes(f'original local controlled asset {i}'.encode())
    plan = {'schema': 'findinmedia.pilot-selection.v1',
            'access_basis': 'original controlled fixtures, local analysis permitted',
            'cache_policy': 'external local references, private disposable metadata',
            'selections': [{'local_path': str(path),
                            'sha256': hashlib.sha256(path.read_bytes()).hexdigest(),
                            'source_offset_ms': 60000, 'start_ms': 61000, 'end_ms': 66000}
                           for path in sources]}

    def run(label, selected=plan, *, fault=None, ok=True, data=None, probe=fixture):
        selection = root / f'{label}.json'
        selection.write_text(json.dumps(selected))
        data = data or root / label
        value = subprocess.run([exe, '--data-dir', str(data), 'source', 'acquire',
                                '--selection', str(selection), '--downloader', '/nonexistent',
                                '--probe', probe, '--json'], capture_output=True, text=True,
                               timeout=15, env=dict(os.environ, FIM_VIDEO_FAULT=fault or ''))
        assert (value.returncode == 0) == ok, (label, value.stdout, value.stderr)
        return value, json.loads(value.stdout) if value.stdout else None

    value, acquired = run('complete', fault='local-clock')
    assert acquired['complete'] and 'downloader' not in acquired['tools']
    assert all(asset['path'] == str(source) and asset['state'] == 'complete'
               and asset['clock']['source_offset_ms'] == 60000
               and asset['clock']['start_time'] == '2.500000'
               and 'external local reference' in asset['storage']
               for source, asset in zip(sources, acquired['assets']))
    assert not list((root / 'complete' / 'chess-acquisition').rglob('*.mp4'))
    # Admission has its own immutable byte/clock identity and needs no caption
    # row. These public entrypoint checks prepare the later separate sidecar;
    # they do not create or certify a retained chess index.
    with sqlite3.connect(root / 'complete' / 'library.sqlite3') as db:
        assert db.execute('PRAGMA application_id').fetchone()[0] == 0x46494D51
        assert db.execute('PRAGMA user_version').fetchone()[0] == 1
        assert db.execute('SELECT COUNT(*) FROM media').fetchone()[0] == 0
        assert db.execute('SELECT COUNT(*) FROM cues').fetchone()[0] == 0
    assert not (root / 'complete' / 'chess-pilot.sqlite').exists()
    assert acquired['selection'] == plan
    assert all(asset['selection'] == selected and asset['sha256'] == selected['sha256']
               and asset['clock']['duration_ms'] > 0
               for asset, selected in zip(acquired['assets'], plan['selections']))

    # Acquisition cannot reinterpret a foreign/legacy caption database or a
    # newer Qt schema, even when the supplied video selection is otherwise valid.
    for label, app_id, version, expected in [
            ('foreign-library', 0x52555354, 1, 'another application'),
            ('unknown-library', 0, 0, 'not a FindInMedia Qt library'),
            ('future-library', 0x46494D51, 2, 'newer FindInMedia version')]:
        data = root / label
        data.mkdir()
        database = data / 'library.sqlite3'
        with sqlite3.connect(database) as db:
            db.execute('CREATE TABLE preserved_fixture(value TEXT)')
            db.execute("INSERT INTO preserved_fixture VALUES('preserve')")
            db.execute(f'PRAGMA application_id={app_id}')
            db.execute(f'PRAGMA user_version={version}')
        before = hashlib.sha256(database.read_bytes()).hexdigest()
        rejected, _ = run(label, data=data, ok=False, probe='/nonexistent')
        assert expected in rejected.stderr
        assert hashlib.sha256(database.read_bytes()).hexdigest() == before
        assert not (data / 'chess-acquisition').exists()
        assert not (data / 'chess-pilot.sqlite').exists()
    _, resumed = run('complete', data=root / 'complete', probe='/nonexistent')
    assert resumed['complete'] and resumed['assets'] == acquired['assets']

    changed = copy.deepcopy(plan)
    changed['selections'][1]['sha256'] = '0' * 64
    _, partial = run('wrong-hash', changed, ok=False)
    assert not partial['complete'] and partial['assets'][0]['state'] == 'complete'
    assert 'source_changed' in partial['assets'][1]['error']

    for label, edit, expected in [
            ('missing-hash', lambda p: p['selections'][0].pop('sha256'), 'invalid_selection'),
            ('duplicate-bytes', lambda p: p['selections'][1].update(p['selections'][0]), 'invalid_selection'),
            ('mixed-identity', lambda p: p['selections'][0].update(url='https://youtu.be/abcdefghijk'), 'invalid_selection'),
            ('before-offset', lambda p: p['selections'][0].update(start_ms=59999), 'source_clock_unverified'),
            ('fractional-offset', lambda p: p['selections'][0].update(source_offset_ms=60000.5), 'invalid_selection'),
            ('missing-offset', lambda p: p['selections'][0].pop('source_offset_ms'), 'invalid_selection'),
            ('relative-path', lambda p: p['selections'][0].update(local_path='original.mp4'), 'invalid_asset')]:
        selected = copy.deepcopy(plan)
        edit(selected)
        value, _ = run(label, selected, ok=False, probe='/nonexistent')
        assert expected in value.stderr

    link = root / 'linked.mp4'
    link.symlink_to(sources[0])
    linked = copy.deepcopy(plan)
    linked['selections'][0]['local_path'] = str(link)
    assert 'invalid_asset' in run('symlink', linked, ok=False)[0].stderr

    for fault, code in [('negative-clock', 'source_clock_unverified'),
                        ('missing-clock', 'source_clock_unverified'),
                        ('time-base', 'source_clock_unverified'),
                        ('negative-time-base', 'source_clock_unverified'),
                        ('nan-duration', 'source_clock_unverified'),
                        ('huge-duration', 'source_clock_unverified'),
                        ('resolution', 'source_clock_unverified'),
                        ('fractional-resolution', 'source_clock_unverified'),
                        ('no-stream', 'decoder_failure'),
                        ('probe-flood', 'budget_exceeded'),
                        ('probe-crash', 'access_unavailable')]:
        _, failed = run(fault, fault=fault, ok=False)
        assert not failed['complete'] and code in failed['assets'][0]['error']
        assert failed['assets'][1]['state'] == 'pending'
        assert not list((root / fault / 'chess-acquisition').rglob('*.mp4'))

    beyond = copy.deepcopy(plan)
    beyond['selections'][0]['end_ms'] = 73000
    _, failed = run('beyond-duration', beyond, ok=False)
    assert 'source_clock_unverified' in failed['assets'][0]['error']
    _, cumulative = run('cumulative-output', fault='probe-cumulative', ok=False)
    assert cumulative['assets'][0]['state'] == 'complete'
    assert 'budget_exceeded' in cumulative['assets'][1]['error']
    assert cumulative['diagnostic_bytes'] > 1024 ** 2
    value, _ = run('cumulative-output', ok=False, probe='/nonexistent')
    assert 'diagnostic budget exhausted' in value.stderr

    _, failed = run('mutated-during-probe', fault='mutate-local', ok=False)
    assert 'source_changed' in failed['assets'][0]['error']
    sources[0].write_bytes(b'original local controlled asset 0')
    sources[1].write_bytes(b'changed after successful admission')
    _, failed = run('complete', data=root / 'complete', ok=False, probe='/nonexistent')
    assert not failed['complete'] and failed['assets'][0]['state'] == 'complete'
    assert 'source_changed' in failed['assets'][1]['error']
    sources[1].write_bytes(b'original local controlled asset 1')

    # Sparse files exercise pre-effect byte guards without allocating or hashing GiBs.
    large = copy.deepcopy(plan)
    for i in range(2):
        path = root / f'large-{i}.mp4'
        with path.open('wb') as file:
            file.truncate(3 * 1024 ** 3)
        large['selections'][i]['local_path'] = str(path)
    assert 'budget_exceeded' in run('local-byte-total', large, ok=False, probe='/nonexistent')[0].stderr
    mixed = copy.deepcopy(large)
    mixed['selections'][1] = {'url': 'https://youtu.be/abcdefghijk',
                              'source_url': 'https://youtu.be/abcdefghijk',
                              'snapshot': '0' * 64, 'start_ms': 1000, 'end_ms': 6000}
    fingerprint = hashlib.sha256(json.dumps(mixed, sort_keys=True, separators=(',', ':')).encode()).hexdigest()
    mixed_cache = root / 'mixed-byte-total' / 'chess-acquisition' / fingerprint
    mixed_cache.mkdir(parents=True)
    with (mixed_cache / '1.mp4').open('wb') as file:
        file.truncate(3 * 1024 ** 3)
    assert 'Selected source assets exceed 5 GiB' in run('mixed-byte-total', mixed, ok=False, probe='/nonexistent')[0].stderr
    cache = root / 'cache-overflow' / 'chess-acquisition'
    cache.mkdir(parents=True)
    with (cache / 'existing.bin').open('wb') as file:
        file.truncate(5 * 1024 ** 3 + 1)
    assert 'budget_exceeded' in run('cache-overflow', ok=False, probe='/nonexistent')[0].stderr

    _, admitted = run('exhausted-budget')
    checkpoint = next((root / 'exhausted-budget' / 'chess-acquisition').rglob('acquisition.json'))
    admitted['elapsed_ms'] = 120 * 60 * 1000
    checkpoint.write_text(json.dumps(admitted))
    assert 'budget_exceeded' in run('exhausted-budget', ok=False, probe='/nonexistent')[0].stderr

    selection = root / 'cancel.json'
    selection.write_text(json.dumps(plan))
    child = subprocess.Popen([exe, '--data-dir', str(root / 'cancel'), 'source', 'acquire',
                              '--selection', str(selection), '--downloader', '/nonexistent',
                              '--probe', fixture, '--json'], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                             text=True, env=dict(os.environ, FIM_VIDEO_FAULT='probe-hang'))
    time.sleep(.5)
    began = time.monotonic()
    child.send_signal(signal.SIGINT)
    out, err = child.communicate(timeout=3)
    failed = json.loads(out)
    assert time.monotonic() - began < 3 and child.returncode != 0
    assert not failed['complete'] and failed['assets'][0]['state'] == 'cancelled'
print('Offline local-source and acquisition fault contracts pass')
