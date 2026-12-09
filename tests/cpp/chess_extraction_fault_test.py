"""Actual process, disk admission, schema and transaction faults through the CLI.

Uses original artwork and local wrappers only. Evidence is retained when an output
directory is supplied; real corpus assets and holdout are never loaded.
"""
import copy
import json
import os
from pathlib import Path
import signal
import sqlite3
import subprocess
import sys
import time

from chess_extraction_cli_test import ROOT, START, cli, manifest, pin, sha, uid


def write(path, value):
    path.write_text(json.dumps(value, indent=2) + '\n')

def descendants(pid):
    rows=subprocess.check_output(['ps','-axo','pid=,ppid='],text=True)
    edges=[tuple(map(int,row.split())) for row in rows.splitlines() if row.strip()]
    found=set(); parents={pid}
    while parents:
        children={child for child,parent in edges if parent in parents}
        found|=children;parents=children
    return found

def checkpoint(database, job):
    try:
        db=sqlite3.connect(database,timeout=.1)
        row=db.execute('select payload from extraction_jobs where job_id=?',(job,)).fetchone()
        db.close();return json.loads(row[0]) if row else None
    except sqlite3.Error:
        return None

def start_job(binary, library, path):
    return subprocess.Popen([str(binary),'--data-dir',str(library),'chess','extract',str(path),'--json'],
        stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)


def main():
    binary=Path(sys.argv[1]).resolve(); runtime=Path(sys.argv[2]).resolve()
    output=Path(sys.argv[3]).resolve(); output.mkdir(parents=True,exist_ok=True)
    base=manifest(runtime,output)
    cases=[]

    def course(name, value, expected, library=None):
        path=output/(name+'.json'); write(path,value)
        library=library or output/name
        started=time.monotonic(); result=cli(binary,library,'extract',str(path),expected=1)
        assert expected in result['error'], (name,result)
        db=sqlite3.connect(library/'chess-pilot.sqlite')
        assert db.execute('select count(*) from active_generations').fetchone()[0]==0
        db.close()
        cases.append({'case':name,'error':result['error'],'wall_seconds':time.monotonic()-started,'published':0})

    for name,limits,error in [
        ('sample-cap',{'samples':2},'sample_limit'),
        ('memory-cap',{'memory_bytes':1},'budget_exceeded:memory'),
        ('wall-cap',{'wall_ms':50},'budget_exceeded:wall'),
        ('stall-cap',{'stall_ms':100},'decoder_timeout'),
        ('sidecar-cap',{'sidecar_bytes':200000},'budget_exceeded:sidecar'),
        ('free-disk',{'reserve_bytes':2**50},'disk_full')]:
        value=copy.deepcopy(base); value['job_id']=uid(); value['limits']=limits
        course(name,value,error)

    def wrapper(name, body, tool='ffmpeg'):
        path=output/(name+'.py'); path.write_text('#!'+base['runtime']['python']+'\n'+body+'\n'); path.chmod(0o755)
        value=copy.deepcopy(base); value['job_id']=uid(); value['runtime'][tool]=str(path)
        value['runtime']['pins'].append(pin(path)); return value

    flood=wrapper('flood',"import sys\nsys.stderr.write('x'*1100000)", 'ffprobe')
    course('bounded-flood',flood,'diagnostic_limit')
    malformed=wrapper('short-frame',"import sys\nsys.stdout.buffer.write(b'corrupt')")
    course('malformed-frame',malformed,'decoder_failure:short_frame')
    failure=wrapper('exit',"import sys\nsys.exit(9)")
    course('decoder-crash',failure,'decoder_failure')
    status=cli(binary,output/'decoder-crash','extract-status','--run',failure['job_id'])
    assert status['retries']==1 and status['state']=='failed'
    cases.append({'case':'one-transient-retry','retries':status['retries'],'state':status['state']})

    # Pinned original fault executables exercise the extractor boundary itself.
    # Their inspect response describes the original fixture; extract effects then
    # flood, crash or hang as actual child processes rather than offline outcomes.
    def extractor(name, body):
        prelude='import json,os,sys,time\nr=json.loads(sys.stdin.readline())\n'
        prelude+="if r['operation']=='inspect':\n print(json.dumps({'type':'inspected','width':576,'height':560,'time_base':[1,1000],'decoder_origin_ms':0,'duration_ms':4000}),flush=True)\n sys.exit(0)\n"
        return wrapper(name,prelude+body,'python')
    course('extractor-stdout-flood',extractor('extractor-stdout',"while True: os.write(1,b'x'*4096)"),'effect_output_limit')
    course('extractor-stderr-flood',extractor('extractor-stderr',"while True: os.write(2,b'x'*4096)"),'diagnostic_limit')
    course('extractor-crash',extractor('extractor-exit','sys.exit(9)'),'decoder_failure')
    hanging=extractor('extractor-hang','while True: time.sleep(.05)');hanging['limits']={'stall_ms':1000}
    course('extractor-hang',hanging,'decoder_timeout')

    # A slow actual decoder supplies real original pixels before cancellation.
    slow=wrapper('slow',"import os,sys\nos.execv("+repr(base['runtime']['ffmpeg'])+",["+repr(base['runtime']['ffmpeg'])+",'-re']+sys.argv[1:])")
    path=output/'cancel.json'; write(path,slow); library=output/'cancel-resume'
    process=subprocess.Popen([str(binary),'--data-dir',str(library),'chess','extract',str(path),'--json'],
        stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
    deadline=time.monotonic()+15; observed=None
    while time.monotonic()<deadline:
        try:
            db=sqlite3.connect(library/'chess-pilot.sqlite',timeout=.1)
            row=db.execute('select payload from extraction_jobs where job_id=?',(slow['job_id'],)).fetchone()
            db.close()
            if row:
                observed=json.loads(row[0])
                if observed.get('phase')=='scout': break
        except sqlite3.Error:
            pass
        time.sleep(.02)
    assert observed and observed['phase']=='scout'
    time.sleep(.8)
    started=time.monotonic(); process.send_signal(signal.SIGINT); stdout,stderr=process.communicate(timeout=3)
    latency=time.monotonic()-started
    assert process.returncode==1 and json.loads(stdout)['error']=='cancelled',(stdout,stderr)
    assert latency<3
    stopped=cli(binary,library,'extract-status','--run',slow['job_id'])
    assert stopped['state']=='cancelled' and stopped['elapsed_ms']>0
    complete=cli(binary,library,'extract',str(path))
    assert complete['state']=='complete' and complete['samples']==80
    db=sqlite3.connect(library/'chess-pilot.sqlite')
    assert db.execute('select count(*) from extraction_samples').fetchone()[0]==80
    db.close()
    cases.append({'case':'real-decode-cancel-resume','terminal_seconds':latency,
        'samples_after_restart':complete['samples'],'elapsed_ms_after_restart':complete['elapsed_ms'],
        'elapsed_ms_before_restart':stopped['elapsed_ms']})

    # Drift is a public failed resume, preserving the prior generation identities.
    changed=copy.deepcopy(slow); changed['selections'][0]['layout']['version']='changed'
    changed_path=output/'config-drift.json';write(changed_path,changed)
    error=cli(binary,library,'extract',str(changed_path),expected=1)
    assert error['error']=='config_changed'
    assert cli(binary,library,'extract-status','--run',slow['job_id'])['results']==complete['results']
    source=Path(slow['selections'][0]['path']); original=source.read_bytes(); source.write_bytes(original+b'changed')
    error=cli(binary,library,'extract',str(path),expected=1)
    assert error['error']=='source_changed'
    query=cli(binary,library,'query','--fen',START+' w KQkq - 0 1','--mode','placement')
    assert any(row['stale'] for row in query['coverage'])
    source.write_bytes(original)
    assert cli(binary,library,'extract-status','--run',slow['job_id'])['results']==complete['results']
    cases.append({'case':'source-and-config-drift','prior_generations_preserved':True})

    # Atomic publication failure is injected by SQLite itself after complete staging.
    staged=copy.deepcopy(base); staged['job_id']=uid(); staged_path=output/'publish.json';write(staged_path,staged)
    publish_library=output/'publication'
    first=cli(binary,publish_library,'extract',str(staged_path),'--stage-only')
    assert first['state']=='staged'
    db=sqlite3.connect(publish_library/'chess-pilot.sqlite')
    db.execute("create trigger injected_publish_failure before insert on active_generations begin select raise(abort,'injected-publication-failure'); end")
    db.commit();db.close()
    failed=cli(binary,publish_library,'extract',str(staged_path),expected=1)
    assert 'injected-publication-failure' in failed['error'],failed
    db=sqlite3.connect(publish_library/'chess-pilot.sqlite')
    assert db.execute('select count(*) from active_generations').fetchone()[0]==0
    count=db.execute('select count(*) from extraction_samples').fetchone()[0]
    assert count==80
    db.execute('drop trigger injected_publish_failure');db.commit();db.close()
    recovered=cli(binary,publish_library,'extract',str(staged_path))
    assert recovered['state']=='complete' and recovered['samples']==80
    cases.append({'case':'failed-atomic-publication-resume','samples':count,'partial_generation_leaks':0})
    db=sqlite3.connect(publish_library/'chess-pilot.sqlite')
    prior=db.execute('select asset_id,generation_id from active_generations order by asset_id').fetchall()
    db.execute("create trigger injected_replace_failure before insert on active_generations begin select raise(abort,'injected-replace-failure'); end")
    db.commit();db.close()
    failed=cli(binary,publish_library,'resume','--run',staged['selections'][0]['header']['run']['run_id'],expected=1)
    assert 'injected-replace-failure' in failed['error'],failed
    db=sqlite3.connect(publish_library/'chess-pilot.sqlite')
    assert db.execute('select asset_id,generation_id from active_generations order by asset_id').fetchall()==prior
    db.execute('drop trigger injected_replace_failure');db.commit();db.close()
    cases.append({'case':'failed-replacement-preserves-published-generations','prior_generations':len(prior)})

    # A killed host leaves its reserved chunk budget and completed scout samples.
    killed=copy.deepcopy(slow);killed['job_id']=uid();killed_path=output/'killed-parent.json';write(killed_path,killed)
    killed_library=output/'killed-parent';process=start_job(binary,killed_library,killed_path)
    deadline=time.monotonic()+15;before=None;owned=set()
    while time.monotonic()<deadline:
        before=checkpoint(killed_library/'chess-pilot.sqlite',killed['job_id'])
        if before and before.get('phase')=='refining' and len(descendants(process.pid))>=2:
            owned=descendants(process.pid);break
        time.sleep(.02)
    assert owned and before['samples']==8,(owned,before)
    started=time.monotonic();process.kill();process.communicate(timeout=3)
    live=set(owned)
    while live and time.monotonic()-started<3:
        live={pid for pid in live if Path('/proc/'+str(pid)).exists()} if sys.platform!='darwin' else {
            pid for pid in live if subprocess.run(['kill','-0',str(pid)],capture_output=True).returncode==0}
        if live:time.sleep(.02)
    assert not live,live
    child_exit=time.monotonic()-started
    retained=checkpoint(killed_library/'chess-pilot.sqlite',killed['job_id'])
    assert retained['samples']==8 and retained['elapsed_ms']>=30000
    resumed=cli(binary,killed_library,'extract',str(killed_path))
    assert resumed['samples']==80 and resumed['elapsed_ms']>=retained['elapsed_ms']
    cases.append({'case':'killed-parent-child-exit-and-resume','owned_children':len(owned),
        'child_exit_seconds':child_exit,'reserved_elapsed_ms':retained['elapsed_ms'],
        'resumed_elapsed_ms':resumed['elapsed_ms'],'unique_samples':resumed['samples']})

    # Hold an actual SQLite write lock as the decoded window reaches its checkpoint.
    locked=copy.deepcopy(slow);locked['job_id']=uid();locked_path=output/'checkpoint-cancel.json';write(locked_path,locked)
    locked_library=output/'checkpoint-cancel';process=start_job(binary,locked_library,locked_path)
    deadline=time.monotonic()+15
    while time.monotonic()<deadline:
        row=checkpoint(locked_library/'chess-pilot.sqlite',locked['job_id'])
        if row and row.get('phase')=='scout' and len(descendants(process.pid))>=2:break
        time.sleep(.02)
    db=sqlite3.connect(locked_library/'chess-pilot.sqlite');db.execute('begin immediate')
    deadline=time.monotonic()+8
    while descendants(process.pid) and time.monotonic()<deadline:
        time.sleep(.01)
    assert process.poll() is None
    started=time.monotonic();process.send_signal(signal.SIGINT);stdout,stderr=process.communicate(timeout=3)
    checkpoint_latency=time.monotonic()-started;db.rollback();db.close()
    assert json.loads(stdout)['error']=='cancelled' and checkpoint_latency<3,(stdout,stderr)
    recovered=cli(binary,locked_library,'extract',str(locked_path))
    assert recovered['samples']==80
    cases.append({'case':'actual-checkpoint-lock-cancel-resume','terminal_seconds':checkpoint_latency,
        'unique_samples':recovered['samples'],'lock_poll_ms':25})

    # Observe the durable publishing boundary and cancel before its transaction commits.
    publication=copy.deepcopy(base);publication['job_id']=uid();publication_path=output/'publication-cancel.json';write(publication_path,publication)
    publication_library=output/'publication-cancel'
    cli(binary,publication_library,'extract',str(publication_path),'--stage-only')
    # Real SQLite work delays the publication transaction, so the test does not
    # assume a signal outruns a tiny, already complete generation commit.
    db=sqlite3.connect(publication_library/'chess-pilot.sqlite')
    db.execute('''create trigger slow_publication before insert on occurrences begin
        select sum(x) from (with recursive delay(x) as
        (select 1 union all select x+1 from delay where x<20000000) select x from delay);
        end''')
    db.commit();db.close()
    process=start_job(binary,publication_library,publication_path);deadline=time.monotonic()+10
    seen=False
    while process.poll() is None and time.monotonic()<deadline:
        row=checkpoint(publication_library/'chess-pilot.sqlite',publication['job_id'])
        if row and row.get('state')=='publishing':seen=True;break
        time.sleep(.001)
    assert seen,'publishing boundary was not observed'
    time.sleep(.1)
    started=time.monotonic();process.send_signal(signal.SIGINT);stdout,stderr=process.communicate(timeout=3)
    publication_latency=time.monotonic()-started
    assert process.returncode==1 and json.loads(stdout)['error']=='cancelled',(stdout,stderr)
    db=sqlite3.connect(publication_library/'chess-pilot.sqlite')
    assert db.execute('select count(*) from active_generations').fetchone()[0]==0
    assert db.execute('select count(*) from occurrences').fetchone()[0]==0
    db.execute('drop trigger slow_publication');db.commit()
    db.close();recovered=cli(binary,publication_library,'extract',str(publication_path))
    assert recovered['state']=='complete' and recovered['samples']==80
    cases.append({'case':'observed-before-publication-cancel-resume','terminal_seconds':publication_latency,
        'partial_generation_leaks':0,'unique_samples':recovered['samples']})

    # Newer/foreign identity must be rejected before any schema extension write.
    for name,app,version in [('newer',0x46494d43,2),('foreign',0x52555354,1)]:
        root=output/name;root.mkdir();database=root/'chess-pilot.sqlite'
        db=sqlite3.connect(database);db.execute(f'pragma application_id={app}');db.execute(f'pragma user_version={version}');db.execute('create table protected(value)');db.commit();db.close()
        before=sha(database);error=cli(binary,root,'extract',str(staged_path),expected=1)
        assert 'protected' in error['error'].lower() and sha(database)==before
        cases.append({'case':name+'-schema','bytes_unchanged':True})
    write(output/'fault-results.json',{'cases':cases,'holdout_used':False,'real_media_used':False})
    print(json.dumps({'actual_fault_cases':len(cases),'cancel_terminal_seconds':latency,
        'sample_dedup_after_resume':80,'checkpoint_cancel_seconds':checkpoint_latency,
        'publication_cancel_seconds':publication_latency,'killed_host_children_exit_seconds':child_exit}))


if __name__=='__main__':
    main()
