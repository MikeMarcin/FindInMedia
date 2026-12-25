#!/usr/bin/env python3
"""Stands in for both agents when copied to a file called claude or codex.

It keeps what it was given in calls.jsonl beside itself. It replies with the next of steps.json, else with the first of
rules.json whose words are in the prompt, else that there is nothing. A step may hold until the file named "go" exists.
"""
import json
import os
import pathlib
import sys
import time

root = pathlib.Path(__file__).parent
name, args = pathlib.Path(sys.argv[0]).name, sys.argv[1:]


def load(file, otherwise):
    path = root / file
    return json.loads(path.read_text()) if path.exists() else otherwise


if args == ['--version']:
    print(f'{name} 2.1.0')
    sys.exit()
if args[:2] in (['auth', 'status'], ['login', 'status']):
    out = (root / 'signed-out').exists()
    print(('Not logged in' if out else 'Logged in') if name == 'codex' else json.dumps({'loggedIn': not out}))
    sys.exit(out)

prompt = sys.stdin.read()
with open(root / 'calls.jsonl', 'a') as calls:
    calls.write(json.dumps({'name': name, 'args': args, 'prompt': prompt, 'files': os.listdir('.'),
                            'env': sorted(k for k in os.environ if k.startswith(('GIT_', 'CLAUDE')))}) + '\n')
steps = load('steps.json', [])
if steps:
    step = steps.pop(0)
    (root / 'steps.json').write_text(json.dumps(steps))
else:
    step = next((step for words, step in load('rules.json', []) if words in prompt), {'reply': '{"none":true}'})
time.sleep(step.get('sleep', 0))
deadline = time.monotonic() + 30
while step.get('hold') and not (root / 'go').exists() and time.monotonic() < deadline:
    time.sleep(0.01)
if 'fail' in step:
    sys.stderr.write(step['fail'])
    sys.exit(1)
if name == 'codex':
    print(json.dumps({'type': 'thread.started'}))
    print(json.dumps({'type': 'item.completed', 'item': {'type': 'agent_message', 'text': step['reply']}}))
else:
    print(json.dumps({'is_error': 'error' in step, 'result': step.get('error', step.get('reply'))}))
