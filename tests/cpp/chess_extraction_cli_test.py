"""Public extraction composition on original artwork; no real clips or holdout.

Pass an already qualified local OpenCV runtime as the second argument. No tools,
models or dependencies are downloaded by this test.
"""
import copy
from contextlib import nullcontext
import hashlib
import json
import os
from pathlib import Path
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import time
import uuid
import base64
import zlib

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
START = 'rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR'


def sha(path):
    h = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest()


def pin(path):
    path = Path(path).resolve()
    return {'path': str(path), 'sha256': sha(path)}


def uid():
    return str(uuid.uuid4())


def runtime_config(runtime, output):
    qualification = output / 'original-runtime-qualification.json'
    qualification.write_text(json.dumps({'origin': 'original-geometric-fixture',
        'authorization': 'Repository original artwork and already qualified local runtime; no remote weights',
        'license_scope': 'opencv MIT/Apache and supplied third-party notices; Python/Pillow/NumPy/FFmpeg local qualification',
        'automatic_publication': False}) + '\n')
    paths = [Path(sys.executable).resolve(), Path(shutil.which('ffmpeg')).resolve(),
             Path(shutil.which('ffprobe')).resolve(), qualification,
             runtime / 'cv2/cv2.abi3.so', runtime / 'cv2/LICENSE.txt',
             runtime / 'cv2/LICENSE-3RD-PARTY.txt']
    paths += [ROOT / 'scripts/chess_pilot' / name for name in
              ('runtime.py', 'adapter.py', 'templates.py', 'rules.py')]
    return {'python': str(paths[0]), 'ffmpeg': str(paths[1]), 'ffprobe': str(paths[2]),
            'opencv_runtime': str(runtime.resolve()), 'opencv_version': '4.13.0',
            'qualification': str(qualification), 'pins': [pin(path) for path in paths]}


def media(path, orientation, size, offset, canvas, variable=False):
    import numpy as np
    from scripts.chess_pilot.templates import render
    pixels = render(START, size, orientation, offset, canvas)
    width, height = pixels.shape[1], pixels.shape[0]
    command=[shutil.which('ffmpeg'), '-v', 'error', '-threads', '1',
        '-f', 'rawvideo', '-pixel_format', 'rgb24', '-video_size', f'{width}x{height}',
        '-framerate', '10', '-i', 'pipe:0', '-an']
    if variable:
        command += ['-vf', "settb=1/1000,setpts='(N*0.1+if(eq(mod(N,3),0),0,0.033))/TB'", '-fps_mode', 'passthrough', '-enc_time_base', '1:1000']
    command += ['-c:v', 'ffv1', '-level', '3', '-threads', '1', '-pix_fmt', 'bgr0', '-y', str(path)]
    proc = subprocess.Popen(command, stdin=subprocess.PIPE)
    for index in range(40):
        frame = pixels.copy()
        # An opaque original arrow/drag separates two identical dwells.
        if 15 <= index < 19:
            x, y = offset
            frame[y + size * 6 // 8:y + size * 7 // 8,
                  x + size * 4 // 8:x + size * 5 // 8] = (255, 0, 0)
        proc.stdin.write(frame.tobytes())
    proc.stdin.close()
    assert proc.wait() == 0


def manifest(runtime, output):
    template = json.loads((ROOT / 'tests/fixtures/chess/retained-observations.json').read_text())
    selections = []
    runtime_value = runtime_config(runtime, output)
    for index, (orientation, size, offset, canvas) in enumerate([
            ('white_bottom', 384, (0, 0), None),
            ('black_bottom', 512, (32, 24), (576, 560))]):
        path = output / f'original-{index}.mkv'
        media(path, orientation, size, offset, canvas)
        header = {key: copy.deepcopy(template[key]) for key in ('schema', 'origin', 'source', 'asset', 'run')}
        header['origin'] = 'authorized-extractor'
        source, asset, run = header['source'], header['asset'], header['run']
        source.update(source_id=uid(), canonical_url='', title=f'Original board {index}', playback_uri=str(path))
        source.pop('caption_binding', None)
        asset.update(asset_id=uid(), sha256=sha(path), original_duration_ms=4000, reference=str(path),
                     access_basis='original repository fixture', analysis_basis='original fixture verification',
                     cache_basis='disposable local fixture', evidence_ref='original geometric render',
                     retention_policy='retain values only', time_map={'kind': 'affine', 'verified': True,
                     'decoder_origin_ms': 0, 'source_offset_ms': 0})
        run.update(run_id=uid(), checkpoint='SQLite extraction checkpoint', budget={
            'observations': 0, 'elapsed_ms': 0, 'source_bytes': path.stat().st_size})
        header['segments'] = [{'segment_id': uid(), 'run_id': run['run_id'], 'start_ms': 0,
            'end_ms': 4000, 'layout': 'original-geometric', 'layout_version': f'original-{index}-v1',
            'split': 'original-fixture'}]
        layout = {'version': f'original-{index}-v1', 'track': 'main', 'crop': [*offset, size],
            'working_size': size, 'orientation': orientation, 'threshold': .02, 'margin': .002,
            'bank_id': 'original-v1'}
        selections.append({'path': str(path), 'header': header, 'layout': layout,
            'time_base': [1, 1000], 'decoder_origin_ms': 0, 'source_offset_ms': 0})
    return {'schema': 'findinmedia.chess-extraction.v1', 'job_id': uid(),
            'runtime': runtime_value, 'selections': selections}


def cli(binary, directory, *args, expected=0):
    result = subprocess.run([str(binary), '--data-dir', str(directory), 'chess', *args, '--json'],
        capture_output=True, text=True, timeout=60)
    assert result.returncode == expected, (result.returncode, result.stdout, result.stderr)
    return json.loads(result.stdout)


def main():
    binary = Path(sys.argv[1]).resolve()
    runtime = Path(sys.argv[2] if len(sys.argv)>2 else os.environ.get('FIM_CHESS_OPENCV_RUNTIME', ''))
    if not (runtime / 'cv2/cv2.abi3.so').is_file():
        print('Qualified local OpenCV runtime not configured; no installation attempted.')
        return 77
    destination=Path(sys.argv[3]).resolve() if len(sys.argv)>3 else (Path(os.environ['FIM_CHESS_EXTRACTION_EVIDENCE_DIR']).resolve() if os.environ.get('FIM_CHESS_EXTRACTION_EVIDENCE_DIR') else None)
    if destination:
        destination.mkdir(parents=True,exist_ok=True)
    with (nullcontext(str(destination)) if destination else tempfile.TemporaryDirectory(prefix='fim-original-extraction-')) as temporary:
        output = Path(temporary).resolve()
        value = manifest(runtime, output)
        path = output / 'manifest.json'; path.write_text(json.dumps(value))
        library = output / 'library'
        start = time.monotonic()
        result = cli(binary, library, 'extract', str(path))
        assert result['state'] == 'complete' and result['automatic_calibration_accepted'] is False
        assert len(result['results']) == 2 and result['samples'] <= 80
        assert all(v['published'] for v in result['results'])
        for selection in value['selections']:
            run = selection['header']['run']['run_id']
            review = cli(binary, library, 'review', '--run', run)
            boards = [r for r in review['records'] if r['position']['state']['placement'] == START
                      and not r['position']['square_conflict']]
            assert len(boards) == 2, [(r['anchor_ms'], r['position']['square_conflict']) for r in review['records']]
            assert all(r['confidence_status']=='uncalibrated' for r in boards)
            assert all(r['position']['state']['side_to_move'] is None for r in boards)
        query = cli(binary, library, 'query', '--fen', START + ' w KQkq - 0 1', '--mode', 'placement')
        assert query['hits'] == []
        repeated = cli(binary, library, 'extract', str(path))
        assert repeated['results'] == result['results']
        db = sqlite3.connect(library / 'chess-pilot.sqlite')
        assert db.execute('pragma application_id').fetchone()[0] == 0x46494d43
        assert db.execute('pragma user_version').fetchone()[0] == 1
        assert db.execute('select count(*) from extraction_samples').fetchone()[0] == result['samples']
        # Compare hydrated public evidence to immutable raw samples, including
        # literal unknown squares and candidate scores; storage codec is invisible.
        samples={(source,track,pts):json.loads(payload) for source,track,pts,payload in db.execute(
            'select source_id,track,pts,payload from extraction_samples')}
        first_run=value['selections'][0]['header']['run']['run_id']
        first_review=cli(binary,library,'review','--run',first_run)
        for record in first_review['records']:
            position=record['position'];ref=position['raw_candidate_ref']
            raw=samples[(ref['source_id'],ref['track'],ref['pts'])]
            assert position['raw_candidates']==raw['candidates']
            assert position['raw_square_candidates']==raw['squares']
            assert position['unknown_candidate_allowed_each_square'] is True
        assert any(None in row['squares'] for row in samples.values())
        stored=db.execute('select observation_id,payload from observations where run_id=? order by source_ms limit 1',(first_run,)).fetchone()
        envelope=json.loads(stored[1]);assert envelope['encoding']=='qt-zlib-json'
        original=json.loads(zlib.decompress(base64.b64decode(envelope['data'])[4:]))
        raw_seal=db.execute('select payload from extraction_samples order by source_id,track,pts').fetchall()
        generations=db.execute('select * from active_generations order by asset_id').fetchall()
        # SQLite backup creates disposable fault fixtures, preserving the original course.
        failures=[]
        for name,change,error in [
            ('truncated',lambda e:e.update(data=e['data'][:8]),'invalid_retained_encoding'),
            ('unknown-encoding',lambda e:e.update(encoding='future-codec'),'invalid_retained_encoding'),
            ('checksum',lambda e:e.update(sha256='0'*64),'invalid_retained_encoding'),
            ('oversized',lambda e:e.update(data=base64.b64encode((1048576).to_bytes(4,'big')+base64.b64decode(e['data'])[4:]).decode()),'chess_json_limit'),
            ('forged-small-length',lambda e:e.update(data=base64.b64encode((1).to_bytes(4,'big')+zlib.compress(b'x'*(8*1024*1024))).decode()),'invalid_retained_encoding'),
        ]:
            fault=output/('codec-'+name);fault.mkdir();target=sqlite3.connect(fault/'chess-pilot.sqlite');db.backup(target)
            altered=copy.deepcopy(envelope);change(altered)
            target.execute('drop trigger immutable_observations');target.execute('update observations set payload=? where observation_id=?',(json.dumps(altered),stored[0]));target.commit();target.close()
            response=cli(binary,fault,'review','--run',first_run,expected=1)
            assert error in response['error'],response
            failures.append({'case':name,'error':response['error']})
        future=output/'future-storage-capability';future.mkdir();target=sqlite3.connect(future/'chess-pilot.sqlite');db.backup(target)
        target.execute("update runs set header=json_set(header,'$.retained_payload_capability','future-v99')");target.commit();target.close()
        before_future=(future/'chess-pilot.sqlite').read_bytes()
        rejected=cli(binary,future,'review','--run',first_run,expected=1)
        assert rejected['error']=='unsupported_retained_capability'
        assert (future/'chess-pilot.sqlite').read_bytes()==before_future
        failures.append({'case':'future-storage-capability-before-write','error':rejected['error']})
        for name,key,newvalue in [('foreign-job','job_id',uid()),('foreign-source','source_id',uid()),('wrong-hash','raw_sha256','0'*64)]:
            fault=output/('reference-'+name);fault.mkdir();target=sqlite3.connect(fault/'chess-pilot.sqlite');db.backup(target)
            changed=copy.deepcopy(original);changed['position']['raw_candidate_ref'][key]=newvalue
            raw=json.dumps(changed,separators=(',',':')).encode();packed=len(raw).to_bytes(4,'big')+zlib.compress(raw)
            altered=dict(envelope,data=base64.b64encode(packed).decode(),sha256=hashlib.sha256(raw).hexdigest())
            target.execute('drop trigger immutable_observations');target.execute('update observations set payload=? where observation_id=?',(json.dumps(altered),stored[0]));target.commit();target.close()
            response=cli(binary,fault,'review','--run',first_run,expected=1)
            assert 'candidate_reference_conflict' in response['error'],response
            failures.append({'case':name,'error':response['error']})
        db.close()
        board=next(r for r in first_review['records'] if r['position']['state']['placement']==START and not r['position']['square_conflict'])
        corrected=copy.deepcopy(board['position']);corrected.pop('raw_candidates');corrected.pop('raw_candidate_ref');corrected.pop('raw_square_candidates')
        corrected['evidence']['placement']={'status':'verified','origin':'manual','references':['original explicit verification']}
        correction={'schema':'findinmedia.chess-correction.v1','correction_id':uid(),'run_id':first_run,
            'target_kind':'observation','target_id':board['representative_observation_id'],'base_revision':0,
            'changes':{'position':corrected,'tags':['storage-preserved'],'relation_source':'explicit_manual_review'},
            'reason':'Verify manual correction preserves original measurement','reviewer':'original-fixture',
            'evidence_ref':'original-artwork','recorded_ms':1}
        bad_correction=copy.deepcopy(correction);bad_correction['correction_id']=uid()
        bad_correction['changes']['position']['raw_candidate_ref']=dict(board['position']['raw_candidate_ref'],job_id=uid())
        bad_path=output/'foreign-reference-correction.json';bad_path.write_text(json.dumps(bad_correction))
        rejected=cli(binary,library,'correct',str(bad_path),expected=1)
        assert rejected['error']=='candidate_reference_conflict'
        check=sqlite3.connect(library/'chess-pilot.sqlite')
        assert check.execute('select count(*) from corrections').fetchone()[0]==0
        assert check.execute('select * from active_generations order by asset_id').fetchall()==generations
        check.close();failures.append({'case':'foreign-reference-correction-before-write','error':rejected['error']})
        correction_path=output/'storage-correction.json';correction_path.write_text(json.dumps(correction))
        manual=cli(binary,library,'correct',str(correction_path))
        reviewed=cli(binary,library,'review','--run',first_run)
        corrected_record=next(r for r in reviewed['records'] if r['representative_observation_id']==board['representative_observation_id'])
        assert corrected_record['confidence_status']=='manual_verification'
        assert corrected_record['position']['raw_candidates']==board['position']['raw_candidates']
        assert corrected_record['position']['raw_square_candidates']==board['position']['raw_square_candidates']
        related=cli(binary,library,'query','--tag','storage-preserved','--mode','related')
        assert len(related['hits'])==1 and related['hits'][0]['position']['raw_candidates']==board['position']['raw_candidates']
        stale=cli(binary,library,'extract',str(path),expected=1)
        assert stale['error']=='publication_checkpoint_stale'
        db=sqlite3.connect(library/'chess-pilot.sqlite')
        fault=output/'generation-reference';fault.mkdir();target=sqlite3.connect(fault/'chess-pilot.sqlite');db.backup(target)
        occurrence=target.execute('select o.generation_id,o.occurrence_id,o.payload from occurrences o join active_generations a using(generation_id) where o.occurrence_id=?',(related['hits'][0]['occurrence_id'],)).fetchone()
        packed=json.loads(occurrence[2]);expanded=json.loads(zlib.decompress(base64.b64decode(packed['data'])[4:]))
        expanded['position']['raw_candidate_ref']['run_id']=uid()
        raw=json.dumps(expanded,separators=(',',':')).encode()
        packed.update(data=base64.b64encode(len(raw).to_bytes(4,'big')+zlib.compress(raw)).decode(),sha256=hashlib.sha256(raw).hexdigest())
        target.execute('update occurrences set payload=? where generation_id=? and occurrence_id=?',(json.dumps(packed),occurrence[0],occurrence[1]));target.commit();target.close()
        rejected=cli(binary,fault,'query','--tag','storage-preserved','--mode','related',expected=1)
        assert rejected['error']=='candidate_reference_conflict'
        failures.append({'case':'generation-foreign-reference','error':rejected['error']})
        assert db.execute('select payload from extraction_samples order by source_id,track,pts').fetchall()==raw_seal
        assert db.execute('select count(*) from corrections').fetchone()[0]==1
        db.close()
        (output/'storage-regression.json').write_text(json.dumps({'faults':failures,'raw_candidates_exact':True,
            'literal_unknowns_preserved':True,'manual_correction_preserved_raw':True,'public_query_hydrated':True},indent=2)+'\n')
        shifted=copy.deepcopy(value);shifted['job_id']=uid()
        first=shifted['selections'][0]
        first['source_offset_ms']=7000
        first['header']['asset']['time_map']['source_offset_ms']=7000
        first['header']['asset']['original_duration_ms']=11000
        first['header']['segments'][0].update(start_ms=7000,end_ms=11000)
        variable_path=output/'original-variable-rate.mkv'
        media(variable_path,'black_bottom',512,(32,24),(576,560),variable=True)
        second=shifted['selections'][1];second['path']=str(variable_path)
        second['header']['asset'].update(sha256=sha(variable_path),reference=str(variable_path))
        shifted_path=output/'offset-vfr.json';shifted_path.write_text(json.dumps(shifted))
        shifted_library=output/'offset-vfr-library'
        shifted_result=cli(binary,shifted_library,'extract',str(shifted_path))
        db=sqlite3.connect(shifted_library/'chess-pilot.sqlite')
        rows=[json.loads(row[0]) for row in db.execute('select payload from extraction_samples')]
        assert any(row['source_ms']==7000 and row['decoder_ms']==0 for row in rows)
        assert any(row['source_ms']%100!=0 for row in rows if row['source_ms']<7000)
        assert all(row['source_ms']==row['decoder_ms']+(7000 if row['source_ms']>=7000 else 0) for row in rows)
        db.close()
        print(json.dumps({'public_original_configs': 2, 'actual_pts_unique_samples': result['samples'],
            'repeated_review_dwells': 4, 'automatic_query_hits': 0,
            'original_offset_ms':7000,'vfr_actual_pts_preserved':True,
            'peak_app_children_rss_bytes': result['peak_rss_bytes'], 'wall_seconds': time.monotonic()-start}))
    return 0


if __name__ == '__main__':
    sys.exit(main())
