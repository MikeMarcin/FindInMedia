"""Exercise new and legacy native indexes with synthetic video and disposable databases."""
from contextlib import closing
import json
import os
from pathlib import Path
import shutil
import signal
import sqlite3
import subprocess
import sys
import tempfile

from chess_native_extract_test import START, cli, environment, video


def public_rows(path):
    with closing(sqlite3.connect(path)) as db:
        assert db.execute('PRAGMA integrity_check').fetchone() == ('ok',)
        assert not db.execute('PRAGMA foreign_key_check').fetchall()
        return {name: db.execute(f'SELECT * FROM fim_v1_{name} ORDER BY 1, 2, 3').fetchall()
                for name in ('sources', 'occurrences', 'episode_steps', 'memberships', 'meta')}


def evidence_rows(path):
    with closing(sqlite3.connect(path)) as db:
        return [db.execute(f'SELECT count(*) FROM {table}').fetchone()[0]
                for table in ('extraction_samples', 'observations', 'occurrence_evidence')]


def search(binary, library):
    return cli(binary, library, 'query', '--fen', START + ' w KQkq - 0 1', '--mode', 'placement',
               '--include-next-position')['hits']


def check_positions(hits):
    assert len(hits) == 2
    for hit in hits:
        assert hit['evidence_storage'] == 'positions'
        assert 'diagnostics' not in hit and 'representative_observation_id' not in hit
        assert not any(k.startswith('raw_') for k in hit['position'])
        assert hit['position']['state']['placement'] == START and hit['confidence_status']
    assert hits[0]['next_position'] and hits[0]['anchor_ms'] < hits[1]['anchor_ms']


def main():
    binary = Path(sys.argv[1]).resolve()
    ffmpeg = shutil.which('ffmpeg')
    if not ffmpeg or not shutil.which('ffprobe'):
        return 77
    with tempfile.TemporaryDirectory(prefix='fim-retention-') as temp:
        root = Path(temp)
        movie = root / 'fixture.mkv'
        video(ffmpeg, movie, [('start-light.png', 3), ('endgame-arrow.png', 3), ('start-light.png', 3)])
        index = ['index', '--source', str(movie), '--asr', 'off']
        reduce = ['compact', '--discard-evidence']
        sidecar = 'chess-pilot.sqlite'
        full = root / 'full'
        cli(binary, full, 'info')
        path = full / sidecar
        # An empty pre-feature schema with mandatory observation links and no auto-vacuum.
        with closing(sqlite3.connect(path)) as db:
            sql = db.execute("SELECT sql FROM sqlite_schema WHERE name='occurrences'").fetchone()[0]
            db.execute('DROP TABLE occurrences')
            db.execute(sql.replace('representative_id TEXT REFERENCES', 'representative_id TEXT NOT NULL REFERENCES'))
            db.execute('PRAGMA auto_vacuum=NONE')
            db.execute('VACUUM')
        assert cli(binary, full, *index, '--keep-evidence')['keep_evidence']
        before = search(binary, full)
        saved = public_rows(path)
        assert len(before) == 2 and before[0]['position']['raw_candidates']
        counts = evidence_rows(path)
        assert all(n > 0 for n in counts), counts
        run = before[0]['run_id']
        assert cli(binary, full, 'review', '--run', run)['records']
        # A corrected native run retains its observations and remains reviewable.
        edited = root / 'edited'
        edited.mkdir()
        shutil.copyfile(path, edited / sidecar)
        correction = dict(schema='findinmedia.chess-correction.v1', run_id=run, target_kind='episode',
                          target_id=before[0]['episode_id'], base_revision=0, reason='Reviewed interval',
                          reviewer='Fixture', evidence_ref='Generated board transition',
                          changes={'boundary_reason': 'reviewed interval'})
        cli(binary, edited, 'correct', '--value', json.dumps(correction))
        reviewed = cli(binary, edited, 'review', '--run', run)
        assert reviewed['correction_count'] == 1
        edited_counts = evidence_rows(edited / sidecar)
        assert edited_counts[:2] == counts[:2]
        assert cli(binary, edited, *reduce)['reduced_intervals'] == 0
        assert cli(binary, edited, 'review', '--run', run) == reviewed
        assert evidence_rows(edited / sidecar) == edited_counts
        # Ordinary compaction is never permission to discard referenced samples.
        assert cli(binary, full, 'compact')['reduced_intervals'] == 0
        assert search(binary, full) == before and evidence_rows(path) == counts
        with closing(sqlite3.connect(path)) as db:
            db.execute("CREATE TRIGGER fault BEFORE DELETE ON extraction_samples "
                       "BEGIN SELECT RAISE(ABORT,'forced_cleanup_fault'); END")
        assert 'forced_cleanup_fault' in cli(binary, full, *reduce, expected=1)['error']
        assert evidence_rows(path) == counts and search(binary, full) == before
        assert public_rows(path) == saved
        with closing(sqlite3.connect(path)) as db:
            assert db.execute("SELECT [notnull] FROM pragma_table_info('occurrences') "
                              "WHERE name='representative_id'").fetchone() == (1,)
            db.execute('DROP TRIGGER fault')
        if len(sys.argv) > 2:
            # Exercise the actual confirmation, queue worker, result and Chess Study controls on a copy.
            subprocess.run([sys.argv[2], "chess_cleanup"], check=True, timeout=30,
                           env=environment(QT_QPA_PLATFORM="offscreen", FIM_TEST_CHESS_DATABASE=str(path)))
            assert evidence_rows(path) == counts
        previous_bytes = path.stat().st_size
        result = cli(binary, full, *reduce)
        assert result['reduced_intervals'] == 1 and result['pruned_samples'] == counts[0]
        assert result['pruned_observations'] == counts[1] and evidence_rows(path) == [0, 0, 0]
        assert path.stat().st_size < previous_bytes
        print(f'Legacy sidecar {previous_bytes} -> {path.stat().st_size} bytes, {counts} evidence rows removed.')
        assert public_rows(path) == saved
        after = search(binary, full)
        check_positions(after)
        for original, summary in zip(before, after):
            for key, value in summary.items():
                if key == 'position':
                    assert all(v == original['position'][k] for k, v in value.items())
                elif key != 'evidence_storage':
                    assert original[key] == value, key
        assert cli(binary, full, *reduce)['reduced_intervals'] == 0
        for args in (['review', '--run', run], ['resume', '--run', run],
                     ['correct', '--value', json.dumps(correction)]):
            assert 'positions only' in cli(binary, full, *args, expected=1)['error']
        assert search(binary, full) == after
        assert cli(binary, full, *index)['videos'][0]['error'] == 'already_published'

        # Stop after a durable sample checkpoint, exercise cleanup between attempts and
        # check that changing the preference cannot change the frozen batch on resume.
        library = root / 'automatic'
        path = library / sidecar
        if os.name != 'nt':
            args = [str(binary), '--data-dir', str(library), 'chess', *index, '--json']
            with subprocess.Popen(args, env=environment(), text=True, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE) as process:
                for line in process.stderr:
                    event = json.loads(line)
                    if event['video'].get('position_ms', 0) > 0:
                        process.send_signal(signal.SIGINT)
                        break
                output, errors = process.communicate(timeout=30)
            batch = json.loads(output)
            assert batch['state'] == 'cancelled', (batch, errors)
            partial = evidence_rows(path)
            assert partial[0] > 0
            assert cli(binary, library, *reduce)['reduced_intervals'] == 0
            assert evidence_rows(path) == partial
            (library / 'settings.json').write_text(json.dumps(dict(
                version=1, search_mode='all_words', search_as_you_type=True, result_limit=100,
                playback_lead_in_seconds=0, caption_language='en', export_format='md', keep_chess_evidence=True)))
            result = cli(binary, library, 'index', '--resume', batch['batch_id'])
        else:
            result = cli(binary, library, *index)
        assert result['state'] == 'complete' and not result['keep_evidence']
        assert evidence_rows(path) == [0, 0, 0]
        check_positions(search(binary, library))
        with closing(sqlite3.connect(path)) as db:
            assert db.execute('PRAGMA auto_vacuum').fetchone() == (2,)
            assert db.execute('PRAGMA freelist_count').fetchone() == (0,)
        assert path.stat().st_size < previous_bytes
        print(f'Automatic sidecar {path.stat().st_size} bytes. Results and resume verified.')
        if os.name != 'nt':
            other = root / 'second.mkv'
            shutil.copyfile(movie, other)
            result = cli(binary, library, 'index', '--source', str(other), '--asr', 'off')
            assert result['keep_evidence'] and result['videos'][0]['state'] == 'done', result
            assert evidence_rows(path) == counts
            assert len(search(binary, library)) == 4
    return 0


if __name__ == '__main__':
    sys.exit(main())
