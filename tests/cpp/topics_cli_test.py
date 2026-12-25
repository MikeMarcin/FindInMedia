"""Find topics through the real CLI with agents that follow a script instead of a model."""
import json
import os
from pathlib import Path
import re
import signal
import sqlite3
import subprocess
import sys
import tempfile
import time

# Stands in for both agents. It keeps what it was given and replies as the scenario file says.
AGENT = r'''
import json, os, pathlib, sys, time
root = pathlib.Path(__file__).parent
name, args = pathlib.Path(sys.argv[0]).name, sys.argv[1:]
prompt = sys.stdin.read()
with open(root / 'calls.jsonl', 'a') as calls:
    calls.write(json.dumps({'name': name, 'args': args, 'prompt': prompt, 'files': os.listdir('.'),
                            'env': sorted(k for k in os.environ if k.startswith(('GIT_', 'CLAUDE')))}) + '\n')
steps = json.loads((root / 'steps.json').read_text())
step = steps.pop(0) if steps else {'reply': '{"none":true}'}
(root / 'steps.json').write_text(json.dumps(steps))
time.sleep(step.get('sleep', 0))
if 'fail' in step:
    sys.stderr.write(step['fail'])
    sys.exit(1)
if name == 'codex':
    print(json.dumps({'type': 'thread.started'}))
    print(json.dumps({'type': 'item.completed', 'item': {'type': 'agent_message', 'text': step['reply']}}))
else:
    print(json.dumps({'is_error': 'error' in step, 'result': step.get('error', step.get('reply'))}))
'''


def stamp(seconds):
    return f'{seconds // 3600:02}:{seconds // 60 % 60:02}:{seconds % 60:02}'


def topic(start, text, quote, end=None):
    return json.dumps({'start': stamp(start), 'end': stamp(start + 30 if end is None else end), 'topic': text, 'quote': quote})


def dump(path):
    with sqlite3.connect(path) as db:
        return list(db.iterdump())


binary = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(prefix='fim-topics-') as temporary:
    root = Path(temporary)
    data, tools = root / 'data', root / 'tools'
    tools.mkdir()
    for name in ('claude', 'codex'):
        (tools / name).write_text('#!' + sys.executable + '\n' + AGENT)
        (tools / name).chmod(0o700)
    env = dict(os.environ, PATH=str(tools) + os.pathsep + os.environ['PATH'], GIT_ASKPASS='x', CLAUDECODE='1')

    def command(*args):
        return [str(binary), '--data-dir', str(data), *args]

    def run(*args, success=True):
        result = subprocess.run(command(*args), env=env, capture_output=True, text=True)
        assert (result.returncode == 0) == success, (args, result.stdout, result.stderr)
        return result

    def script(*steps):
        (tools / 'steps.json').write_text(json.dumps(steps))
        (tools / 'calls.jsonl').write_text('')

    def calls():
        return [json.loads(line) for line in (tools / 'calls.jsonl').read_text().splitlines()]

    def caption(name, lines, **options):
        path = root / name
        path.write_text('WEBVTT\n\n' + '\n\n'.join(f'{stamp(at)}.000 --> {stamp(at + 4)}.000\n{text}' for at, text in lines) + '\n')
        return run('import', str(path), '--title', name.split('.')[0], *options.get('extra', ())).stdout.split('\t')[0]

    ending = caption('Ending.vtt', [(0, 'just push it'), (5, 'and he runs out of moves'), (200, 'that is the trick')])
    # Long enough for three sections.
    lecture = caption('Lecture.vtt', [(i * 5, f'sentence number {i} of a long lecture about nothing much') for i in range(1100)])
    script()
    everything = [('search', 'moves'), ('search', 'lecture', '--limit', '20'), ('search', 'mooves', '--caption-variants'),
                  ('transcript', ending), ('transcript', lecture, '--format', 'vtt'), ('list',), ('shelves',)]
    before = [run(*args).stdout for args in everything]
    library = dump(data / 'library.sqlite3')

    # Asking for what there is none of sends and creates nothing.
    assert run('topics', 'list', ending).stdout == '' and run('topics', 'remove', ending).stdout == 'Removed 0 topics\n'
    assert run('search', 'moves', '--with-topics').stdout == before[0].replace('\n', '\tsaid\n')
    run('topics', 'find', success=False)
    run('topics', 'find', ending, '--shelf', 'Library', success=False)
    run('topics', 'find', ending, '--agent', 'sh', success=False)
    run('topics', 'find', ending, '--model=--x', success=False)
    assert not calls() and not (data / 'topics.sqlite').exists()

    # Bad proposals are dropped and counted, good ones are kept.
    script({'reply': '```json\n' + '\n'.join([
        topic(2, 'Zugzwang in a pawn ending', 'He runs out of moves!'), 'not json', '{"start":3}',
        topic(4000, 'Elsewhere', 'runs out of moves'), topic(0, 'Made up', 'words nobody said'),
        topic(0, 'x' * 500, 'runs out of moves')]) + '\n```'})
    found = run('topics', 'find', ending)
    assert found.stdout == 'Found 1 topic in 1 transcript. Dropped 5 that did not match the transcript.\n', found.stdout
    assert 'Claude Code will read 1 transcript.' in found.stderr and 'Reading 1 of 1: Ending' in found.stderr
    sent = calls()[0]
    assert sent['files'] == [] and 'GIT_ASKPASS' not in sent['env'] and 'CLAUDECODE' not in sent['env']
    assert sent['args'][sent['args'].index('--tools') + 1] == '' and '--model' not in sent['args']
    assert 'just push it' in sent['prompt'] and str(root) not in sent['prompt'] + ' '.join(sent['args'])
    assert run('topics', 'list', ending).stdout == '00:00:00\t00:00:32\tZugzwang in a pawn ending\tHe runs out of moves!\n'
    assert run('search', 'zugzwang').stdout == ''
    assert run('search', 'zugzwang', '--with-topics').stdout == f'{ending}\t00:00:00\tEnding\tZugzwang in a pawn ending\ttopic\n'
    assert dump(data / 'library.sqlite3') == library and [run(*args).stdout for args in everything] == before
    script()
    assert run('topics', 'find', ending).stdout == 'Nothing new to read.\n' and not calls()

    # A failed section is left for the next run, which sends only that one.
    part = lambda seconds: {'reply': topic(seconds, f'Part at {seconds}', f'sentence number {seconds // 5} of a long')}
    script(part(0), {'fail': 'fetch failed: network'}, part(5000))
    failed = run('topics', 'find', lecture, success=False)
    assert 'Found 2 topics in 0 of 1 transcript. Claude Code could not be reached.' in failed.stdout, failed.stdout
    all_parts = [call['prompt'] for call in calls()]
    assert len(all_parts) == 3
    script(part(2500))
    assert run('topics', 'find', lecture).stdout == 'Found 1 topic in 1 transcript.\n'
    assert [call['prompt'] for call in calls()] == all_parts[1:2]
    assert len(run('topics', 'list', lecture).stdout.splitlines()) == 3

    # Interrupting keeps what was finished and leaves no agent behind.
    script(part(0), {'sleep': 30, 'reply': ''})
    running = subprocess.Popen(command('topics', 'find', lecture, '--again'), env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    while len(calls()) < 2:
        time.sleep(0.05)
    running.send_signal(signal.SIGINT)
    out, _ = running.communicate(timeout=15)
    assert running.returncode == 1 and 'Stopped; run it again' in out, out
    assert len(run('topics', 'list', lecture).stdout.splitlines()) == 3

    # Problems that would only repeat end the run at once, others after three; none repeats what the agent printed.
    for steps, expected, asked in [
            ([{'error': 'Invalid API key · Please run /login secret-detail'}], 'is not signed in', 1),
            ([{'fail': "You've hit your usage limit secret-detail"}], 'usage limit', 1),
            ([{'fail': 'secret-detail'}] * 5, 'did not answer', 3),
            ([{'reply': ''}] * 5, 'reply was empty', 3),
            ([{'reply': topic(0, 'Wrong', 'words nobody said')}] * 5, 'could be matched', 3)]:
        script(*steps)
        result = run('topics', 'find', lecture, ending, '--again', success=False)
        assert expected in result.stdout and 'secret-detail' not in result.stdout + result.stderr, result
        assert len(calls()) == asked, (expected, len(calls()))
    assert len(run('topics', 'list', lecture).stdout.splitlines()) == 3

    # The other agent, a model, and a reply that says there is nothing.
    script({'reply': topic(0, 'Codex topic', 'just push it')})
    run('topics', 'find', ending, '--again', '--agent', 'codex', '--model', 'some-model')
    sent = calls()[0]
    assert sent['name'] == 'codex' and sent['args'][-3:] == ['--model', 'some-model', '-'] and 'shell_tool' in sent['args']
    assert 'Codex topic' in run('topics', 'list', ending).stdout and 'Zugzwang' not in run('topics', 'list', ending).stdout
    script({'reply': '{"none":true}'})
    assert run('topics', 'find', ending, '--again').stdout == 'Found 0 topics in 1 transcript.\n'

    # A shelf decides. Never holds for its name and for its recordings, and the shelf's note is passed on.
    run('shelves', '--add', 'Private')
    secret = caption('Secret.vtt', [(0, 'nobody else should read this')], extra=('--shelf', 'Private'))
    with sqlite3.connect(data / 'shelves.sqlite') as db:
        db.execute("UPDATE shelves SET topic_note='name every opening' WHERE name='Private'")
    script({'reply': topic(0, 'A private matter', 'nobody else should')})
    assert run('topics', 'find', '--shelf', 'private').stdout == 'Found 1 topic in 1 transcript.\n'
    assert 'also look for: name every opening\n' in calls()[0]['prompt']
    with sqlite3.connect(data / 'shelves.sqlite') as db:
        db.execute("UPDATE shelves SET topic_policy=2 WHERE name='Private'")
    script()
    assert 'Left out 1 on a shelf that is never read.' in run('topics', 'find', secret, '--again', success=False).stdout
    run('topics', 'find', '--shelf', 'private', '--again', success=False)
    assert not calls()
    assert 'Left out 1' in run('topics', 'find', secret, ending, '--again').stdout and len(calls()) == 1
    # Set to never while its first part is being read: the second is not sent.
    script({'sleep': 1.5, 'reply': '{"none":true}'})
    running = subprocess.Popen(command('topics', 'find', lecture, '--again'), env=env, stdout=subprocess.PIPE, text=True)
    while not calls():
        time.sleep(0.05)
    with sqlite3.connect(data / 'shelves.sqlite') as db:
        db.execute("UPDATE shelves SET topic_policy=2 WHERE name='Library'")
    out, _ = running.communicate(timeout=15)
    assert len(calls()) == 1 and 'Left out 1' in out, (len(calls()), out)
    # Not being able to tell is not permission.
    script()
    for side in ('-wal', '-shm'):
        Path(str(data / 'shelves.sqlite') + side).unlink(missing_ok=True)
    (data / 'shelves.sqlite').write_bytes(b'x' * 4096)
    run('topics', 'find', ending, '--again', success=False)
    assert not calls()
    (data / 'shelves.sqlite').unlink()

    # Topics gone, everything is as it was.
    run('topics', 'remove', ending, lecture, secret)
    (root / 'Secret.vtt').unlink()
    with sqlite3.connect(data / 'topics.sqlite') as db:
        assert db.execute('SELECT (SELECT count(*) FROM topics),(SELECT count(*) FROM sections)').fetchone() == (0, 0)
    after = [run(*args).stdout for args in everything[:5]]
    assert after == before[:5]
    assert set(library) - set(dump(data / 'library.sqlite3')) <= {line for line in library if 'sqlite_sequence' in line or '_fts' in line}
    assert run('search', 'moves', '--with-topics').stdout == before[0].replace('\n', '\tsaid\n')
print('Topics: checking, resuming, interrupting, failures, shelves and removal pass')
