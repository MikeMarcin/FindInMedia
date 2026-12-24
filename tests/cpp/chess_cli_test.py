"""Public retained-query contracts from original authored values, never footage."""
from pathlib import Path
import base64
import copy
import hashlib
import json
import os
import re
import sqlite3
import subprocess
import sys
import tempfile
import uuid

BINARY = str(Path(sys.argv[1]).resolve())
ROOT = Path(__file__).resolve().parents[2]
CASES = json.loads((ROOT / 'docs/rfcs/amendments/chess-video-pilot-a01/fixtures/match-cases.json').read_text())
ORIGINAL = json.loads((ROOT / 'tests/fixtures/chess/retained-observations.json').read_text())
START = 'rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1'
E4 = 'rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1'
E5 = 'rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2'

def uid(name):
    return str(uuid.uuid5(uuid.NAMESPACE_URL, 'findinmedia:original-retained:' + name))

def squares(placement):
    if placement is None:
        return [None] * 64
    rows = []
    for row in placement.split('/'):
        rank = []
        for c in row:
            rank.extend(['.'] * int(c) if c.isdigit() else [c])
        rows.append(rank)
    return sum(reversed(rows), [])

def declared(fen, partial=False):
    fields = fen.split()
    state = dict(zip(('placement', 'side_to_move', 'castling', 'en_passant', 'halfmove_clock', 'fullmove_number'),
                     (fields[0], fields[1], [] if fields[2] == '-' else list(fields[2]), fields[3], int(fields[4]), int(fields[5]))))
    if partial:
        for name in state:
            if name != 'placement':
                state[name] = None
    return {'state': state, 'orientation': 'white_bottom', 'squares': squares(fields[0]),
            'evidence': {name: {'status': 'unknown' if value is None else 'verified',
                               'origin': '' if value is None else 'manual',
                               'references': [] if value is None else ['original-author-declaration']}
                         for name, value in state.items()}}

def lifecycle_manifest():
    m = copy.deepcopy(ORIGINAL)
    m['source']['source_id'] = uid('lifecycle-source')
    m['asset']['asset_id'] = uid('lifecycle-asset')
    m['run']['run_id'] = uid('lifecycle-run')
    for i, s in enumerate(m['segments']):
        s['segment_id'], s['run_id'] = uid('lifecycle-segment' + str(i)), m['run']['run_id']
    episode = {'episode_id': uid('lifecycle-episode'), 'segment_id': m['segments'][0]['segment_id'],
               'track_id': 'main', 'start_ms': 0, 'end_ms': 12000, 'boundary_reason': 'observed',
               'purpose': 'unknown', 'purpose_status': 'unknown'}
    reset = dict(episode, episode_id=uid('lifecycle-reset'), start_ms=12000, end_ms=30000,
                 parent_id=episode['episode_id'], revisit_id=episode['episode_id'], boundary_reason='reset')
    m['episodes'] = [episode, reset]
    m['observations'] = []
    def add(name, time, fen=START, boundary='observed', anchor='', partial=False, ep=episode):
        obs = {'observation_id': uid(name), 'run_id': m['run']['run_id'], 'segment_id': ep['segment_id'],
               'episode_id': ep['episode_id'], 'track_id': 'main', 'decoder_pts_ms': time, 'source_pts_ms': time,
               'boundary': boundary, 'position': declared(fen, partial), 'crop': {'x': 0, 'y': 0, 'width': 512, 'height': 512},
               'diagnostics': {'origin': 'original-lifecycle-fixture'}}
        if anchor:
            obs['anchor_reference'] = uid(anchor)
        m['observations'].append(obs)
        return obs
    for i, time in enumerate((0, 500, 1000, 1500, 2000)):
        add('dwell' + str(i), time, boundary='observed' if i == 0 else 'dwell')
    add('e4', 2500, E4, 'continuation', 'dwell0', True)
    add('e5', 3000, E5, 'continuation', 'e4', True)
    gap = add('gap', 3500, boundary='gap', partial=True)
    gap['position']['state']['placement'] = None
    gap['position']['evidence']['placement'] = {'status': 'unknown', 'origin': '', 'references': []}
    gap['position']['squares'] = [None] * 64
    add('return', 4000, boundary='backtrack')
    add('reset', 12000, boundary='reset', ep=reset)
    return m

def write(path, value):
    path.write_text(json.dumps(value))
    return str(path)

def invoke(data, *args, error=None):
    command = [BINARY, '--data-dir', str(data), *map(str, args)]
    p = subprocess.run(command, capture_output=True, text=True, timeout=15)
    try:
        result = json.loads(p.stdout)
    except Exception as e:
        raise AssertionError((command, p.returncode, p.stdout[-2000:], p.stderr[-2000:])) from e
    if error is None:
        assert p.returncode == 0 and 'error' not in result, (args, result, p.stderr)
    else:
        assert p.returncode != 0 and error in result.get('error', ''), (args, result, p.stderr)
    return result

def query(data, fen=START, mode='exact', **opts):
    args = ['chess', 'query', '--fen', fen, '--mode', mode, '--json']
    for name, value in opts.items():
        args.extend(['--' + name.replace('_', '-'), value])
    return invoke(data, *args)

def correction(m, target, changes, sequence=0):
    return {'schema': 'findinmedia.chess-correction.v1', 'correction_id': str(uuid.uuid4()),
            'run_id': m['run']['run_id'], 'target_kind': 'observation', 'target_id': uid(target),
            'base_revision': sequence, 'changes': changes, 'reason': 'Original explicit correction fault/repair fixture',
            'reviewer': 'original-fixture-reviewer', 'evidence_ref': 'original hand-authored values', 'recorded_ms': 1}

def main():
    with tempfile.TemporaryDirectory(prefix='fim-chess-public-') as temp:
        scratch = Path(temp)
        traps=scratch/'tool-traps';traps.mkdir();sentinel=scratch/'unexpected-tool-call'
        for program in ('yt-dlp','ffmpeg','ffprobe'):
            trap=traps/program
            trap.write_text('#!'+sys.executable+'\nimport os,pathlib\npathlib.Path(os.environ["FIM_CHESS_TOOL_SENTINEL"]).write_text("unexpected tool effect")\nraise SystemExit(91)\n')
            trap.chmod(0o700)
        os.environ['PATH']=str(traps)+os.pathsep+os.environ['PATH']
        os.environ['FIM_CHESS_TOOL_SENTINEL']=str(sentinel)
        data = scratch / 'match' 
        result = invoke(data, 'chess', 'import-observations', ROOT / 'tests/fixtures/chess/retained-observations.json')
        assert result['published'] and result['observations'] == 25 and result['occurrences'] == 25
        assert not (data / 'library.sqlite3').exists(), 'Caption-free import manufactured a caption library'
        info = invoke(data, 'chess', 'info', '--json')
        assert info['schema'] == 'findinmedia.chess-index.v1' and info['contract_major'] == 1
        assert info['published_occurrence_count'] == 25 and info['binary_version']
        catalog = invoke(data, 'chess', 'catalog', '--limit', '1', '--json')
        assert catalog['schema'] == info['schema'] and len(catalog['sources']) == 1
        public = invoke(data, 'chess', 'query', '--fen', START, '--mode', 'placement',
                        '--source-id', catalog['sources'][0]['source_id'], '--include-next-position', '--json')
        assert public['schema'] == info['schema'] and public['hits']
        assert all('next_position' in match and isinstance(match['has_unknown_state'], bool) for match in public['hits'])
        assert invoke(data, 'chess', 'info', '--json')['library_id'] == info['library_id']
        with sqlite3.connect(data / 'chess-pilot.sqlite') as old_schema:
            before = old_schema.execute('SELECT count(*) FROM observations').fetchone()
            old_schema.executescript("""
                DROP VIEW fim_v1_meta; DROP VIEW fim_v1_sources; DROP VIEW fim_v1_occurrences;
                DROP VIEW fim_v1_episode_steps; DROP VIEW fim_v1_memberships;
            """)
        assert invoke(data, 'chess', 'info', '--json')['library_id'] == info['library_id']
        with sqlite3.connect(data / 'chess-pilot.sqlite') as upgraded:
            assert upgraded.execute('SELECT count(*) FROM observations').fetchone() == before
            assert upgraded.execute('PRAGMA user_version').fetchone() == (1,)
        trace = []
        for case in CASES['query_cases']:
            candidate = uid(case['id'])
            expectation = case['expected']
            spec = case['query']
            qargs = ['--fen', spec['fen']] if 'fen' in spec and spec['variant'] == 'orthodox' else ['--position', write(scratch / 'position.json', dict(spec.get('position', declared(spec['fen'])['state'] if 'fen' in spec else {}), variant=spec['variant']))]
            for label, mode in (('exact_legal', 'exact'), ('fen_identity', 'fen-identity'), ('placement', 'placement')):
                expected_error = expectation.get('error', expectation.get('placement_error' if mode == 'placement' else 'exact_error'))
                if label not in expectation and expected_error is None:
                    continue
                output = invoke(data, 'chess', 'query', *qargs, '--mode', mode, '--json', error=expected_error)
                if expected_error is None:
                    present = candidate in {h['occurrence_id'] for h in output['hits']}
                    assert present == expectation[label], (case['id'], label, present, expectation)
                    assert all(h['match_class'] == label for h in output['hits'])
                trace.append((case['id'], label, 'pass'))
            if expectation.get('related_tag_match'):
                related = invoke(data, 'chess', 'query', '--tag', case['declared_tags'][0], '--mode', 'related')
                assert candidate in {h['occurrence_id'] for h in related['hits']}
                assert all(h['match_class'] == 'related' for h in related['hits'])
        review = invoke(data, 'chess', 'review', '--run', ORIGINAL['run']['run_id'])
        states = {h['occurrence_id']: h for h in review['records']}
        assert states[uid('unknown-ep')]['position']['state']['en_passant'] is None
        assert states[uid('castling-known-none-conflict')]['position']['state']['castling'] == []
        assert states[uid('noncapturable-literal-ep-conflict')]['position']['state']['en_passant'] == '-'
        assert states[uid('orientation-unresolved')]['review_reason']
        page=invoke(data,'chess','review','--run',ORIGINAL['run']['run_id'],'--limit','2')
        reviewed=[]
        while True:
            reviewed.extend(h['occurrence_id'] for h in page['records'])
            if not page['has_more']:break
            page=invoke(data,'chess','review','--run',ORIGINAL['run']['run_id'],'--limit','2','--cursor',page['next_cursor'])
        assert len(reviewed)==len(set(reviewed))==25

        for flag, url in (('scope_video', 'https://youtu.be/abcdefghijk'),
                          ('scope_playlist', 'https://www.youtube.com/playlist?list=PLfixture'),
                          ('scope_channel', 'https://www.youtube.com/@OriginalFixture')):
            scoped = query(data, **{flag: url})
            assert scoped['hits'] and scoped['coverage'] and scoped['scope_status'] == 'selected_indexed_footage'
        missing = query(data, scope_playlist='https://www.youtube.com/playlist?list=PLmissing')
        assert not missing['hits'] and missing['scope_status'] == 'missing_indexed_coverage'
        # Without a shelves file the only shelf is Library, and asking for it changes nothing.
        assert query(data, shelf='Library') == query(data)
        invoke(data, 'chess', 'query', '--fen', START, '--shelf', 'Chess', error='There is no shelf named Chess')
        assert not (data / 'shelves.sqlite').exists()
        first = query(data, limit=2)
        seen = [h['occurrence_id'] for h in first['hits']]
        page = first
        while page['has_more']:
            assert len(page['next_cursor']) <= 2048
            page = query(data, limit=2, cursor=page['next_cursor'])
            seen.extend(h['occurrence_id'] for h in page['hits'])
        assert len(seen) == len(set(seen)) == len(query(data)['hits'])
        invoke(data, 'chess', 'query', '--fen', START, '--cursor', first['next_cursor'], '--mode', 'placement', error='cursor_query_mismatch')
        invoke(data, 'chess', 'resume', '--run', ORIGINAL['run']['run_id'])
        invoke(data, 'chess', 'query', '--fen', START, '--cursor', first['next_cursor'], error='stale_cursor')
        assert set(seen) == {h['occurrence_id'] for h in query(data)['hits']}
        invoke(data, 'chess', 'resume', '--run', ORIGINAL['run']['run_id'], '--config-digest', 'f' * 64, error='run_fingerprint_changed')
        invoke(data, 'chess', 'query', '--fen', START, '--limit', '201', error='query_limit')
        invoke(data, 'chess', 'query', '--fen', START, '--tag', 'x', error='Select one FEN')

        # A full batch-sized active scope must fit a cursor, while old small cursors still work.
        large = scratch / 'large-scope'
        template = json.dumps(ORIGINAL)
        uuid_pattern = r'[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}'
        for index in range(40):
            fixture = re.sub(uuid_pattern, lambda match: uid(f'large-{index}-{match[0]}'), template)
            manifest = scratch / 'large-source.json'
            manifest.write_text(fixture)
            invoke(large, 'chess', 'import-observations', manifest)
            if index == 0:
                legacy_page = query(large, limit=1)
                legacy = json.loads(base64.urlsafe_b64decode(
                    legacy_page['next_cursor'] + '=' * (-len(legacy_page['next_cursor']) % 4)))
                legacy['schema'] = 'findinmedia.chess-cursor.v1'
                del legacy['generation_digest']
                legacy['generations'] = legacy_page['index_generations']
                encoded = base64.urlsafe_b64encode(json.dumps(legacy).encode()).decode().rstrip('=')
                assert query(large, limit=1, cursor=encoded)['hits'] == query(
                    large, limit=1, cursor=legacy_page['next_cursor'])['hits']
        page = query(large, mode='placement', limit=1)
        assert len(page['index_generations']) == 40 and len(page['next_cursor']) <= 2048, page
        following = query(large, mode='placement', limit=1, cursor=page['next_cursor'])
        assert following['hits'][0]['occurrence_id'] != page['hits'][0]['occurrence_id']

        # Positions share a shelf with their video, whether or not it has captions.
        plain = query(large)
        subprocess.run([BINARY, '--data-dir', str(large), 'shelves', '--add', 'Chess'], check=True, capture_output=True)
        address = json.loads(sqlite3.connect(large / 'chess-pilot.sqlite').execute('SELECT payload FROM sources').fetchone()[0])['canonical_url']
        assert query(large) == plain and query(large, shelf='library') == plain
        assert not query(large, shelf='Chess')['hits']
        with sqlite3.connect(large / 'shelves.sqlite') as placed:
            placed.execute('INSERT INTO placements VALUES(?,2)', (address,))
        placed.close()
        assert query(large) == plain and query(large, shelf='chess')['hits'] == plain['hits']
        assert not query(large, shelf='Library')['hits']
        invoke(large, 'chess', 'query', '--fen', START, '--shelf', '', error='needs a name')

        # Actual dwell/branch/anchor projection, plus crash-style DB publication failure.
        m = lifecycle_manifest()
        manifest = scratch / 'lifecycle.json'
        data = scratch / 'lifecycle'
        run = m['run']['run_id']
        invoke(data, 'chess', 'import-observations', write(manifest, m))
        initial = query(data)
        assert [(h['anchor_ms'], h['last_stable_ms']) for h in initial['hits']] == [(0, 2000), (4000, 4000), (12000, 12000)]
        assert {h['branch_purpose'] for h in initial['hits']} == {'unknown'}
        assert query(data, E4)['hits'][0]['continuity'] == 'rules_confirmed_single_ply'
        assert query(data, E5)['hits'][0]['position']['state']['fullmove_number'] == 2
        compacted = invoke(data, 'chess', 'compact')
        assert compacted['pruned_observations'] == 0, compacted
        assert query(data)['hits'] == initial['hits']
        old_generation = initial['index_generations']
        stage = invoke(data, 'chess', 'resume', '--run', run, '--stage-only')
        assert not stage['published'] and query(data)['index_generations'] == old_generation
        dbpath = data / 'chess-pilot.sqlite'
        with sqlite3.connect(dbpath) as db:
            raw_before = db.execute('SELECT observation_id,payload FROM observations ORDER BY observation_id').fetchall()
            db.execute("CREATE TRIGGER original_publication_fault BEFORE INSERT ON occurrences BEGIN SELECT RAISE(ABORT,'original_publication_fault'); END")
        invoke(data, 'chess', 'resume', '--run', run, error='original_publication_fault')
        assert query(data)['index_generations'] == old_generation
        assert invoke(data, 'chess', 'review', '--run', run)['run_state'] == 'failed'
        with sqlite3.connect(dbpath) as db:
            db.execute('DROP TRIGGER original_publication_fault')
            assert db.execute('SELECT count(*) FROM occurrences WHERE generation_id=?', (stage['generation_id'],)).fetchone()[0] == 0
        repaired = invoke(data, 'chess', 'resume', '--run', run)
        assert repaired['published'] and {h['occurrence_id'] for h in query(data)['hits']} == {h['occurrence_id'] for h in initial['hits']}
        assert [(h['last_stable_ms'], h['observation_count']) for h in query(data)['hits']] == [
            (h['last_stable_ms'], h['observation_count']) for h in initial['hits']
        ]
        # Anchor correction cannot preserve keys derived from the old turn.
        corrected = declared(START.replace(' w ', ' b '))
        c = correction(m, 'dwell0', {'position': corrected})
        changed = invoke(data, 'chess', 'correct', write(scratch / 'correction.json', c))
        assert changed['published']
        assert not query(data, E4)['hits'] and not query(data, E5)['hits']
        assert query(data, E4, 'placement')['hits']
        invoke(data, 'chess', 'correct', scratch / 'correction.json', error='stale_base_revision')
        assert changed['lineage']['mapping'], 'Dwell split did not report selection lineage'
        # Correcting a middle sample produces three successors, not only the endpoint pair.
        middle=correction(m,'dwell2',{'position':declared(START.replace(' w ',' b '))})
        middle_result=invoke(data,'chess','correct',write(scratch/'middle.json',middle))
        assert any(len(mapping['new'])==3 for mapping in middle_result['lineage']['mapping'])
        middle_undo=correction(m,'dwell2',{'position':declared(START)},1)
        invoke(data,'chess','correct',write(scratch/'middle-undo.json',middle_undo))

        undo = correction(m, 'dwell0', {'position': declared(START)}, 1)
        restored = invoke(data, 'chess', 'correct', write(scratch / 'undo.json', undo))
        assert restored['published'] and query(data, E4)['hits'] and query(data, E5)['hits']
        with sqlite3.connect(dbpath) as db:
            assert raw_before == db.execute('SELECT observation_id,payload FROM observations ORDER BY observation_id').fetchall()
            assert db.execute('SELECT count(*) FROM corrections').fetchone()[0] == 4
            assert db.execute('PRAGMA application_id').fetchone()[0] == 0x46494D43
            assert db.execute('PRAGMA user_version').fetchone()[0] == 1
            assert not db.execute('PRAGMA foreign_key_check').fetchall()
            for statement in ('UPDATE observations SET payload=payload', 'UPDATE corrections SET payload=payload', 'DELETE FROM corrections'):
                try:
                    db.execute(statement)
                    raise AssertionError('Immutable evidence mutated')
                except sqlite3.DatabaseError:
                    pass
        # Source affine clock survives restart; a missing cache reference is harmless.
        offset = copy.deepcopy(m)
        offset['source']['source_id'], offset['asset']['asset_id'], offset['run']['run_id'] = uid('offset-source'), uid('offset-asset'), uid('offset-run')
        offset['asset']['time_map']['source_offset_ms'] = 108000
        offset['asset']['original_duration_ms'] = 168000
        offset['asset']['reference'] = '/nonexistent/disposable-cache-loss'
        for i, s in enumerate(offset['segments']):
            old = s['segment_id']; s['segment_id'] = uid('offset-seg' + str(i)); s['run_id'] = offset['run']['run_id']
            s['start_ms'] += 108000; s['end_ms'] += 108000
            for e in offset['episodes']:
                if e['segment_id'] == old:
                    e['segment_id'] = s['segment_id']; e['start_ms'] += 108000; e['end_ms'] += 108000
            for obs in offset['observations']:
                if obs['segment_id'] == old:
                    obs['segment_id'] = s['segment_id']; obs['run_id'] = offset['run']['run_id']; obs['source_pts_ms'] += 108000
        offset_data = scratch / 'offset'
        invoke(offset_data, 'chess', 'import-observations', write(scratch / 'offset.json', offset))
        assert query(offset_data)['hits'][0]['anchor_ms'] == 108000
        drift = copy.deepcopy(offset); drift['observations'][0]['source_pts_ms'] += 1
        invoke(scratch / 'bad-clock', 'chess', 'import-observations', write(scratch / 'drift.json', drift), error='source_time_mapping_mismatch')
        # Caption context is optional, bounded, and independently rechecked.
        caption_data = scratch / 'caption'
        caption_data.mkdir()
        caption_file = scratch / 'original.vtt'
        caption_file.write_text('WEBVTT\n\n'+''.join(f'00:00:{2*i:02d}.000 --> 00:00:{2*i+2:02d}.000\n'+('Original instruction '+str(i)+' ')*5+'\n\n' for i in range(20)))
        p = subprocess.run([BINARY, '--data-dir', str(caption_data), 'import', str(caption_file), '--media', m['source']['playback_uri']], capture_output=True, text=True)
        assert p.returncode == 0, p.stderr
        with sqlite3.connect(caption_data / 'library.sqlite3') as db:
            media, key, playback = db.execute('SELECT id,source_key,playback_uri FROM media').fetchone()
        binding = copy.deepcopy(m)
        binding['source']['caption_binding'] = {'library_path': str((caption_data / 'library.sqlite3').resolve()), 'media_id': media, 'source_key': key, 'playback_uri': playback}
        invoke(caption_data, 'chess', 'import-observations', write(scratch / 'binding.json', binding))
        caption_hits = query(caption_data)['hits']
        assert caption_hits[0]['context_status'] == 'available' and len(caption_hits[0]['context']) == 8
        assert sum(len(c['text'].encode()) for c in caption_hits[0]['context'])<=1024
        with sqlite3.connect(caption_data / 'library.sqlite3') as db:
            assert db.execute('PRAGMA user_version').fetchone()[0] == 1
            db.execute("UPDATE media SET source_key='original-replaced-binding'")
        assert query(caption_data)['hits'][0]['context_status'] == 'caption_binding_stale'
        # Schema refusal protects both caption and chess bytes before any migration.
        for filename, application_id, version, table, message in (
                ('chess-pilot.sqlite', 0x52555354, 1, 'rust_private', 'Foreign chess'),
                ('chess-pilot.sqlite', 0, 0, 'unknown', 'Unrecognized chess'),
                ('chess-pilot.sqlite', 0x46494D43, 2, 'future', 'Newer chess'),
                ('library.sqlite3', 0x52555354, 1, 'rust_private', 'caption library'),
                ('library.sqlite3', 0x46494D51, 2, 'future', 'caption library')):
            protected = scratch / str(uuid.uuid4()); protected.mkdir(); path = protected / filename
            with sqlite3.connect(path) as db:
                db.execute(f'PRAGMA application_id={application_id}'); db.execute(f'PRAGMA user_version={version}'); db.execute(f'CREATE TABLE {table}(evidence TEXT)'); db.execute(f"INSERT INTO {table} VALUES('preserve')")
            before = hashlib.sha256(path.read_bytes()).hexdigest()
            invoke(protected, 'chess', 'query', '--fen', START, error=message)
            assert hashlib.sha256(path.read_bytes()).hexdigest() == before
            if filename == 'library.sqlite3':
                assert not (protected / 'chess-pilot.sqlite').exists()
        assert not sentinel.exists(), 'Retained chess operation crossed a process/network boundary'
        assert sum(p.stat().st_size for p in scratch.rglob('*') if p.is_file()) < 64 * 1024 * 1024
        print(json.dumps({'schema': 'findinmedia.chess-public-verification.v1', 'authored_cases': 25,
                          'checks': len(trace), 'outcome': 'pass', 'origin': 'original-synthetic',
                          'projection_atomic_correction_restart_schema_context_scope': 'pass'}))

if __name__ == '__main__':
    main()
