"""`fim update` against a stand-in for GitHub: what it says, what it returns and what it leaves alone."""

import json
import pathlib
import platform
import subprocess
import sys
import tempfile
import time

FIM, HOST = sys.argv[1:3]
SITE = 'https://github.com/MikeMarcin/FindInMedia'
ARCH = 'arm64' if platform.machine() in ('arm64', 'aarch64') else 'x86_64'

with tempfile.TemporaryDirectory(prefix='fim-update-cli-') as folder:
    root = pathlib.Path(folder)
    answers = root / 'answers'
    answers.mkdir()
    data = root / 'data'
    host = subprocess.Popen([sys.executable, '-B', HOST, str(answers)])
    try:
        deadline = time.monotonic() + 20
        while not (answers / 'port').exists():
            assert time.monotonic() < deadline and host.poll() is None, 'The stand-in did not start'
            time.sleep(0.02)
        api = f"http://127.0.0.1:{(answers / 'port').read_text()}/latest"

        def offer(version, **changes):
            name = f'FindInMedia-{version}-{ARCH}.dmg'
            release = {
                'tag_name': f'v{version}', 'draft': False, 'prerelease': False, 'published_at': '2026-12-24T00:00:00Z',
                'body': 'Intro\n\n## Changes\n\n- Something new',
                'assets': [{'name': name, 'state': 'uploaded', 'size': 1000, 'digest': 'sha256:' + 'a' * 64,
                            'browser_download_url': f'{SITE}/releases/download/v{version}/{name}'}],
            } | changes
            (answers / 'latest.json').write_text(json.dumps({'body': json.dumps(release)}))

        def update(*args):
            return subprocess.run([FIM, '--data-dir', str(data), 'update', *args, '--api-url', api],
                                  capture_output=True, text=True, timeout=60)

        offer('999.0.0')
        told = update()
        assert told.returncode == 0, told
        assert 'FindInMedia 999.0.0 is available. You have ' in told.stdout
        assert f'{SITE}/releases/tag/v999.0.0' in told.stdout
        report = json.loads(update('--json').stdout)
        assert report['schema'] == 'findinmedia.update-check.v1' and report['status'] == 'available'
        assert report['version'] == '999.0.0' and report['notes'].strip().endswith('Something new')
        # A development build says why it can't replace itself.
        assert report['self_update'] is False and report['self_update_reason']
        assert report['self_update_reason'] in told.stdout

        offer(report['running'])
        current = update()
        assert current.returncode == 0 and 'is up to date' in current.stdout, current
        assert json.loads(update('--json').stdout)['status'] == 'current'

        for broken in ({'body': 'not json'}, {'status': 403, 'body': '{}'}, {'status': 500, 'body': ''}):
            (answers / 'latest.json').write_text(json.dumps(broken))
            unknown = update()
            assert unknown.returncode == 1 and unknown.stderr.strip() and not unknown.stdout, unknown
            unknown = update('--json')
            assert unknown.returncode == 1 and json.loads(unknown.stdout)['status'] == 'unknown', unknown
            assert json.loads(unknown.stdout)['problem']

        asked = (answers / 'requests').read_text()
        refused = update('--install')
        assert refused.returncode != 0 and 'update [--json]' in refused.stderr
        assert (answers / 'requests').read_text() == asked, 'A refused command still asked'
        assert set(line for line in asked.splitlines() if not line.startswith(' ')) == {'/latest'}
        assert not data.exists(), 'A check opened a library'
    finally:
        host.terminate()
        host.wait()
print('Update command: available, current, unknown and refused pass')
