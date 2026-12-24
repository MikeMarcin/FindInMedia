#!/usr/bin/env python3
import json
import os
import signal
import time
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile

exe = Path(sys.argv[1]).resolve()
fixture = Path(sys.argv[2]).resolve()
with tempfile.TemporaryDirectory(prefix='fim-youtube-test-') as name:
    root = Path(name)
    def run(*args, ok=True, data=root, env=None):
        value = subprocess.run([str(exe), '--data-dir', str(data), *args], text=True, capture_output=True, timeout=15, env=env)
        assert (value.returncode == 0) == ok, (args, value.returncode, value.stdout, value.stderr)
        return value
    def discover(url, *args):
        return json.loads(run('source', 'resolve', '--url', url, '--downloader', str(fixture), '--json', *args).stdout)
    playlist = 'https://www.youtube.com/playlist?list=PLfixture'
    page = discover(playlist)
    assert len(page['entries']) == 3 and page['entries'][0]['duration_ms'] == 12000
    pages = discover('https://www.youtube.com/playlist?list=PLpages')
    assert len(pages['entries']) == 50 and pages['has_more'] and pages['next_offset'] == 50
    assert len(discover('https://www.youtube.com/playlist?list=PLpages', '--offset', '50')['entries']) == 25
    assert discover(playlist)['snapshot'] == page['snapshot']
    for bad in ['PLmalformed', 'PLflood']:
        run('source', 'resolve', '--url', 'https://www.youtube.com/playlist?list=' + bad, '--downloader', str(fixture), ok=False)
    selection = root/'selection.json'
    selection.write_text(json.dumps({'snapshot': 'stale', 'videos':[page['entries'][0]['url']]}))
    run('import-youtube', playlist, '--selection', str(selection), '--downloader', str(fixture), '--json', ok=False)
    batch = json.loads(run('import-youtube', playlist, '--limit', '3', '--downloader', str(fixture), '--json', ok=False).stdout)
    assert batch['imported'] == 2 and batch['failed'] == 1
    db = sqlite3.connect(root/'library.sqlite3')
    ids = db.execute('SELECT id,source_key FROM media ORDER BY id').fetchall()
    assert len(ids) == 2 and all('#captions=en' in key for _, key in ids)
    hits = run('search', 'rollback', '--scope-playlist', playlist).stdout
    assert len(hits.splitlines()) == 2 and '00:02' in hits
    assert len(run('search', 'rollback', '--scope-channel', 'https://www.youtube.com/channel/UCfixture').stdout.splitlines()) == 2
    assert len(run('search', 'rollback', '--scope-video', 'https://youtu.be/abcdefghijk').stdout.splitlines()) == 1
    for option, url, count in [('--scope-playlist', playlist, 2),
                               ('--scope-channel', 'https://www.youtube.com/channel/UCfixture', 2),
                               ('--scope-video', 'https://youtu.be/abcdefghijk', 1)]:
        assert not run('search', 'rollb', option, url).stdout
        recovered = run('search', 'rollb', '--caption-variants', option, url).stdout.splitlines()
        assert len(recovered) == count and all(hit.endswith('\tprefix\trollback') for hit in recovered)
    run('search', 'rollback', '--scope-playlist', 'https://www.youtube.com/playlist?list=PLunknown', ok=False)
    again = json.loads(run('import-youtube', playlist, '--limit', '2', '--downloader', str(fixture), '--json').stdout)
    assert again['skipped'] == 2 and again['imported'] == 0
    fresh = json.loads(run('import-youtube', playlist, '--limit', '2', '--refresh', '--downloader', str(fixture), '--json').stdout)
    assert fresh['imported'] == 2
    assert db.execute('SELECT id,source_key FROM media ORDER BY id').fetchall() == ids
    # Reopening a failed batch retries only its unfinished entry; success identities survive.
    resumed = json.loads(run('import-youtube', '--resume', batch['batch_id'], '--downloader', str(fixture), '--json', ok=False).stdout)
    assert resumed['imported'] == 2 and resumed['failed'] == 1
    assert len(db.execute('SELECT * FROM cues').fetchall()) == 2
    # Nested playlists share one video and must not duplicate its captions/member identity.
    nested = json.loads(run('import-youtube', 'https://www.youtube.com/@Fixture/playlists', '--limit', '2', '--downloader', str(fixture), '--json').stdout)
    assert nested['skipped'] == 2
    assert len(run('search', 'rollback', '--scope-channel', 'https://www.youtube.com/@Fixture/playlists').stdout.splitlines()) == 2
    spanish = json.loads(run('import-youtube', 'https://youtu.be/abcdefghijk', '--language', 'es', '--downloader', str(fixture), '--json').stdout)
    assert spanish['imported'] == 1 and db.execute('SELECT count(*) FROM media').fetchone()[0] == 3
    # A channel's videos land on the named shelf with its caption language. A video on another shelf stays there.
    shelved = root/'shelved'; shelved.mkdir()
    for shelf in ('Chess', 'Golf'):
        run('shelves', '--add', shelf, data=shelved)
    with sqlite3.connect(shelved/'shelves.sqlite') as habits:
        habits.execute("UPDATE shelves SET caption_language='es' WHERE name='Chess'")
    habits.close()
    tool = ('--downloader', str(fixture), '--json')
    run('import-youtube', 'https://youtu.be/abcdefghijk', '--shelf', 'Golf', *tool, data=shelved)
    landed = run('import-youtube', playlist, '--limit', '2', '--shelf', 'chess', *tool, data=shelved)
    assert json.loads(landed.stdout)['imported'] == 2
    assert '1 on Chess. 1 already on Golf stayed there.' in landed.stderr
    keys = lambda path: sorted(row[0].split('#')[1] for row in sqlite3.connect(path).execute('SELECT source_key FROM media'))
    assert keys(shelved/'library.sqlite3') == ['captions=en', 'captions=es', 'captions=es']
    assert run('shelves', data=shelved).stdout == 'Library\t0\nChess\t1\nGolf\t2\n'
    assert len(run('search', 'rollback', '--shelf', 'Chess', data=shelved).stdout.splitlines()) == 1
    assert len(run('search', 'rollback', '--shelf', 'Golf', '--scope-playlist', playlist, data=shelved).stdout.splitlines()) == 2
    run('import-youtube', playlist, '--shelf', 'Go', *tool, data=shelved, ok=False)
    # Acquisition uses real controlled processes, immutable selected membership and private files.
    acquisition = root/'acquisition-selection.json'
    plan = {'schema':'findinmedia.pilot-selection.v1','access_basis':'original controlled fixture',
            'cache_policy':'disposable test assets; no external publication',
            'selections':[{'url':entry['url'],'source_url':playlist,'snapshot':page['snapshot'],
                           'start_ms':0,'end_ms':6000} for entry in page['entries'][:2]]}
    acquisition.write_text(json.dumps(plan))
    acquired = json.loads(run('source','acquire','--selection',str(acquisition),'--downloader',str(fixture),'--probe',str(fixture),'--json').stdout)
    assert acquired['complete'] and all(a['state']=='complete' and a['clock']['source_offset_ms']==0 for a in acquired['assets'])
    reused = json.loads(run('source','acquire','--selection',str(acquisition),'--downloader','/nonexistent','--probe','/nonexistent','--json').stdout)
    assert reused['assets'] == acquired['assets'] and reused['elapsed_ms'] >= acquired['elapsed_ms']
    Path(acquired['assets'][0]['path']).write_bytes(b'changed')
    changed = json.loads(run('source','acquire','--selection',str(acquisition),'--json',ok=False).stdout)
    assert 'source_changed' in changed['assets'][0]['error'] and not changed['complete']
    # A later sibling access failure leaves its completed predecessor intact and non-decode-eligible.
    plan['selections'][1]['url'] = page['entries'][2]['url']
    acquisition.write_text(json.dumps(plan))
    refused = json.loads(run('source','acquire','--selection',str(acquisition),'--downloader',str(fixture),'--probe',str(fixture),'--json',ok=False).stdout)
    assert not refused['complete'] and refused['assets'][0]['state']=='complete' and refused['assets'][1]['state']=='failed'
    assert 'access_unavailable' in refused['assets'][1]['error']
    # Admission never launches tools for oversized selections or changed snapshots.
    plan['selections'][0]['end_ms'] = 20*60*1000+1
    acquisition.write_text(json.dumps(plan))
    assert 'budget_exceeded' in run('source','acquire','--selection',str(acquisition),'--downloader','/nonexistent','--json',ok=False).stderr
    plan['selections'][0]['end_ms'] = 6000
    plan['selections'][1]['url'] = page['entries'][1]['url']
    acquisition.write_text(json.dumps(plan))
    for fault, code in [('large','budget_exceeded'), ('clock','source_clock_unverified'),
                        ('duration-mismatch','source_clock_unverified'),
                        ('probe-flood','budget_exceeded')]:
        env = dict(os.environ, FIM_VIDEO_FAULT=fault)
        failed = json.loads(run('source','acquire','--selection',str(acquisition),'--downloader',str(fixture),'--probe',str(fixture),'--json',data=root/fault,env=env,ok=False).stdout)
        assert not failed['complete'] and code in failed['assets'][0]['error']
        assert not list((root/fault/'chess-acquisition').rglob('*.mp4'))
    stale_plan = json.loads(json.dumps(plan))
    stale_plan['selections'][0]['snapshot'] = '0' * 64
    acquisition.write_text(json.dumps(stale_plan))
    stale_acquisition = json.loads(run('source','acquire','--selection',str(acquisition),'--downloader',str(fixture),'--probe',str(fixture),'--json',data=root/'stale-membership',ok=False).stdout)
    assert 'source_changed' in stale_acquisition['assets'][0]['error']
    assert not list((root/'stale-membership'/'chess-acquisition').rglob('*.mp4'))
    acquisition.write_text(json.dumps(plan))
    hanging = subprocess.Popen([str(exe),'--data-dir',str(root/'cancel'),'source','acquire','--selection',str(acquisition),'--downloader',str(fixture),'--probe',str(fixture),'--json'],text=True,stdout=subprocess.PIPE,stderr=subprocess.PIPE,env=dict(os.environ,FIM_VIDEO_FAULT='hang'))
    time.sleep(.5)
    began = time.monotonic()
    hanging.send_signal(signal.SIGINT)
    out, err = hanging.communicate(timeout=3)
    cancelled_acquisition = json.loads(out)
    assert time.monotonic()-began < 3 and hanging.returncode != 0
    assert cancelled_acquisition['assets'][0]['state']=='cancelled' and not cancelled_acquisition['complete']
    # Foreign catalog cannot be normalized or written as a Qt catalog.
    foreign = root/'foreign'; foreign.mkdir()
    other = sqlite3.connect(foreign/'youtube-sources.sqlite'); other.execute('CREATE TABLE user_data(value)'); other.execute("INSERT INTO user_data VALUES('preserve')"); other.commit()
    run('collections', '--json', data=foreign, ok=False)
    assert other.execute('SELECT * FROM user_data').fetchall() == [('preserve',)]
    other.close()
    # Protect future versions; no writes to tables/version on refusal.
    catalog = sqlite3.connect(root/'youtube-sources.sqlite'); catalog.execute('PRAGMA user_version=9'); catalog.commit()
    run('collections', '--json', ok=False)
    assert catalog.execute('PRAGMA user_version').fetchone()[0] == 9
    catalog.execute('PRAGMA user_version=1'); catalog.commit()
    assert catalog.execute('SELECT count(*) FROM snapshots').fetchone()[0] > 0
    import shutil
    moved = root/'moved'; moved.mkdir()
    catalog.execute('PRAGMA wal_checkpoint(TRUNCATE)')
    shutil.copyfile(root/'youtube-sources.sqlite', moved/'youtube-sources.sqlite')
    assert 'different Qt library' in run('collections', '--json', data=moved, ok=False).stderr
    # Stale cross-store source key must suppress results even if the numeric id still exists.
    db.execute("UPDATE media SET source_key='replacement' WHERE id=?", (ids[0][0],)); db.commit()
    stale = run('search', 'rollback', '--scope-playlist', playlist)
    assert 'stale' in stale.stderr
    stale_hits = stale.stdout.splitlines()
    assert len(stale_hits) == 2 and ids[0][0] not in {int(hit.split('\t')[0]) for hit in stale_hits}
    stale_variants = run('search', 'rollb', '--caption-variants', '--scope-playlist', playlist)
    assert 'stale' in stale_variants.stderr
    assert ids[0][0] not in {int(hit.split('\t')[0]) for hit in stale_variants.stdout.splitlines()}
    catalog.close(); db.close()
print('YouTube public CLI contracts pass')
