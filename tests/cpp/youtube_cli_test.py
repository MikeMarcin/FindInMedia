#!/usr/bin/env python3
import json
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile

exe = Path(sys.argv[1]).resolve()
fixture = Path(sys.argv[2]).resolve()
with tempfile.TemporaryDirectory(prefix='fim-youtube-test-') as name:
    root = Path(name)
    def run(*args, ok=True, data=root):
        value = subprocess.run([str(exe), '--data-dir', str(data), *args], text=True, capture_output=True, timeout=15)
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
    catalog.close(); db.close()
print('YouTube public CLI contracts pass')
