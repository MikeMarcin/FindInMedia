"""Native chess batch acceptance with public readback and cancellable resume."""
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile

from chess_native_extract_test import environment, video


def main():
    binary = Path(sys.argv[1]).resolve()
    ffmpeg = shutil.which('ffmpeg')
    if ffmpeg is None or shutil.which('ffprobe') is None:
        return 77
    with tempfile.TemporaryDirectory(prefix='fim-chess-index-') as directory:
        root = Path(directory)
        library = root / 'library'
        one = root / 'one.mkv'
        two = root / 'two.mkv'
        video(ffmpeg, one, [('start-light.png', 2), ('endgame-arrow.png', 2)])
        video(ffmpeg, two, [('endgame-arrow.png', 2), ('start-light.png', 2)])
        env = environment()
        args = [str(binary), '--data-dir', str(library), 'chess']
        first = subprocess.run(args + ['index', '--source', str(one), '--source', str(two),
                                      '--asr', 'off', '--workers', '2', '--compact',
                                      '--continue-on-error', '--json'],
                               env=env, text=True, capture_output=True, timeout=150)
        assert first.returncode == 0, first.stderr
        batch = json.loads(first.stdout)
        assert batch['schema'] == 'findinmedia.chess-index-batch.v1', batch
        assert batch['state'] == 'complete' and [i['state'] for i in batch['videos']] == ['done', 'done'], batch
        assert all(json.loads(line)['schema'] == 'findinmedia.chess-index-progress.v1'
                   for line in first.stderr.splitlines())
        result = json.loads(subprocess.check_output(args + ['catalog', '--json'], env=env))
        assert len(result['sources']) == 2, result
        starting_fen = 'rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1'
        hits = json.loads(subprocess.check_output(args + ['query', '--fen', starting_fen, '--mode', 'placement',
                                                          '--include-next-position', '--json'], env=env))['hits']
        assert len(hits) == 2 and all(hit['has_unknown_state'] for hit in hits), hits
        again = json.loads(subprocess.check_output(args + ['index', '--source', str(one), '--asr', 'off', '--json'], env=env))
        assert again['videos'][0]['error'] == 'already_published', again
        broken = root / 'broken.mkv'
        broken.write_text('not a video')
        three = root / 'three.mkv'
        video(ffmpeg, three, [('start-light.png', 3), ('endgame-arrow.png', 3)])
        failure = subprocess.run(args + ['index', '--source', str(broken), '--source', str(three),
                                         '--asr', 'off', '--workers', '1', '--continue-on-error', '--json'],
                                 env=env, text=True, capture_output=True, timeout=150)
        split = json.loads(failure.stdout)
        assert split['state'] == 'partial' and [i['state'] for i in split['videos']] == ['failed', 'done'], split
        if os.name != 'nt':
            tools = root / 'tools'
            tools.mkdir()
            downloader = tools / 'yt-dlp'
            downloader.write_text('#!' + sys.executable + r"""
import json, os, pathlib, shutil, sys
a = sys.argv[1:]
url = a[-1]
with pathlib.Path(os.environ["FIM_TEST_DISCOVERY_LOG"]).open("a") as f:
    f.write(json.dumps([url, a]) + "\n")
if "-o" in a:
    shutil.copyfile(os.environ["FIM_TEST_VIDEO"], a[a.index("-o") + 1])
elif "list=PLfixture" in url:
    print(json.dumps({"entries": [
        {"id": "page2000001", "title": "Already published", "duration": 4},
        {"id": "playlist001", "title": "New fixture", "duration": 4},
    ]}))
elif "@retryfair-" in url:
    if os.environ.get("FIM_TEST_UNAVAILABLE"):
        print("Temporary discovery failure", file=sys.stderr)
        raise SystemExit(1)
    lane = url.split("@retryfair-")[1][0]
    print(json.dumps({"entries": [
        {"id": f"fair{lane}{index:06d}", "title": "Round robin fixture", "duration": 4}
        for index in range(4)
    ]}))
elif "@retrylegacy" in url:
    if os.environ.get("FIM_TEST_UNAVAILABLE"):
        print("Temporary discovery failure", file=sys.stderr)
        raise SystemExit(1)
    print(json.dumps({"entries": [
        {"id": "legacy00001", "title": "Recovered fixture", "duration": 4},
        {"id": "legacy00002", "title": "Out of original budget", "duration": 4},
    ]}))
elif "@retryfixture" in url:
    if os.environ.get("FIM_TEST_UNAVAILABLE"):
        print("Temporary discovery failure", file=sys.stderr)
        raise SystemExit(1)
    print(json.dumps({"entries": [{"id": "retry000001", "title": "Recovered fixture", "duration": 4}]}))
elif url.endswith("/shorts"):
    if "@withoutshorts" in url:
        print("This channel does not have a Shorts tab", file=sys.stderr)
        raise SystemExit(1)
    print(json.dumps({"entries": [{"id": "short000001", "title": "Short fixture"}]}))
elif "watch?v=short000001" in url:
    print(json.dumps({"id": "short000001", "title": "Short fixture", "duration": 4}))
elif "watch?v=" in url:
    print(json.dumps({"id": url.split("=")[-1], "title": "Fixture", "duration": 4}))
elif "--playlist-items" in a and a[a.index("--playlist-items") + 1].startswith("51:"):
    print(json.dumps({"entries": [{"id": "page2000001", "title": "Second page", "duration": 4}]}))
elif "@withoutshorts" in url:
    print(json.dumps({"entries": []}))
else:
    print(json.dumps({"entries": [{"id": f"tiny{i:07d}", "title": "Too short", "duration": 1}
                                   for i in range(51)]}))
""")
            downloader.chmod(0o700)
            log = root / 'discovery.jsonl'
            remote_env = dict(env, PATH=str(tools) + os.pathsep + env['PATH'],
                              FIM_TEST_VIDEO=str(one), FIM_TEST_DISCOVERY_LOG=str(log))
            remote_run = subprocess.run(args + ['index', '--source', 'https://www.youtube.com/@fixture/videos',
                                                '--source', 'https://www.youtube.com/@withoutshorts/videos',
                                                '--include-shorts', '--limit-per-source', '4', '--min-duration-ms', '2000',
                                                '--asr', 'off', '--continue-on-error', '--json'], env=remote_env,
                                        capture_output=True, text=True, timeout=150)
            remote = json.loads(remote_run.stdout)
            assert remote_run.returncode == 0 and remote['state'] == 'complete', (remote, remote_run.stderr)
            assert [i['state'] for i in remote['videos']] == ['done', 'skipped', 'done'], remote
            assert remote['videos'][1]['error'] == 'shorts_tab_unavailable', remote
            assert 'page2000001' in remote['videos'][0]['source']
            assert 'short000001' in remote['videos'][2]['source']
            assert any('watch?v=short000001' in json.loads(line)[0] for line in log.read_text().splitlines())
            playlist = 'https://www.youtube.com/playlist?list=PLfixture'
            playlist_index = json.loads(subprocess.check_output(
                args + ['index', '--source', playlist, '--limit-per-source', '1', '--max-videos', '1',
                        '--asr', 'off', '--json'], env=remote_env, timeout=150))
            assert len(playlist_index['videos']) == 1, playlist_index
            assert playlist_index['videos'][0]['state'] == 'done', playlist_index
            assert 'playlist001' in playlist_index['videos'][0]['source'], playlist_index
            scoped = json.loads(subprocess.check_output(
                args + ['query', '--fen', starting_fen, '--mode', 'placement',
                        '--scope-playlist', playlist, '--json'], env=remote_env))
            assert len(scoped['index_generations']) == 2, scoped
            retry_args = args + ['index', '--source', 'https://www.youtube.com/@retryfixture/videos',
                                 '--limit-per-source', '1', '--max-videos', '1', '--asr', 'off',
                                 '--continue-on-error', '--json']
            unavailable = subprocess.run(retry_args, env=dict(remote_env, FIM_TEST_UNAVAILABLE='1'),
                                         capture_output=True, text=True, timeout=30)
            retry = json.loads(unavailable.stdout)
            assert retry['state'] == 'partial' and retry['videos'][0]['error_code'] == 'discovery-failed', retry
            recovered = json.loads(subprocess.check_output(
                args + ['index', '--resume', retry['batch_id'], '--json'], env=remote_env, timeout=150))
            assert recovered['state'] == 'complete' and len(recovered['videos']) == 1, recovered
            assert recovered['videos'][0]['state'] == 'done' and 'retry000001' in recovered['videos'][0]['source']
            legacy_args = [argument.replace('@retryfixture', '@retrylegacy') for argument in retry_args]
            legacy_failure = subprocess.run(legacy_args, env=dict(remote_env, FIM_TEST_UNAVAILABLE='1'),
                                            capture_output=True, text=True, timeout=30)
            legacy = json.loads(legacy_failure.stdout)
            assert legacy['state'] == 'partial', legacy
            for key in ('max_videos', 'limit_per_source', 'include_shorts'):
                legacy.pop(key)
            legacy['videos'][0]['error_code'] = 'acquiring-failed'
            checkpoint = library / 'chess-index-jobs' / legacy['batch_id'] / 'batch.json'
            checkpoint.write_text(json.dumps(legacy))
            retried = json.loads(subprocess.check_output(
                args + ['index', '--resume', legacy['batch_id'], '--json'], env=remote_env, timeout=150))
            assert retried['state'] == 'complete' and len(retried['videos']) == 1, retried
            assert 'legacy00001' in retried['videos'][0]['source'] and retried['videos'][0]['state'] == 'done'
            fair_args = args + ['index', '--source', 'https://www.youtube.com/@retryfair-a/videos',
                                '--source', 'https://www.youtube.com/@retryfair-b/videos',
                                '--max-videos', '4', '--limit-per-source', '4',
                                '--asr', 'off', '--continue-on-error', '--json']
            fair_failure = subprocess.run(fair_args, env=dict(remote_env, FIM_TEST_UNAVAILABLE='1'),
                                          capture_output=True, text=True, timeout=30)
            fair = json.loads(fair_failure.stdout)
            assert fair['state'] == 'partial' and len(fair['videos']) == 2, fair
            fair_retry = json.loads(subprocess.check_output(
                args + ['index', '--resume', fair['batch_id'], '--json'], env=remote_env, timeout=150))
            assert fair_retry['state'] == 'complete', fair_retry
            assert [row['source'].split('=')[-1] for row in fair_retry['videos']] == [
                'faira000000', 'fairb000000', 'faira000001', 'fairb000001']
        restored_folder = root / 'temporarily-missing'
        folder_failure = subprocess.run(
            args + ['index', '--source', str(restored_folder), '--continue-on-error', '--json'],
            env=env, capture_output=True, text=True, timeout=30)
        folder_batch = json.loads(folder_failure.stdout)
        assert folder_batch['state'] == 'partial', folder_batch
        del folder_batch['videos'][0]['error_code']
        folder_checkpoint = library / 'chess-index-jobs' / folder_batch['batch_id'] / 'batch.json'
        folder_checkpoint.write_text(json.dumps(folder_batch))
        restored_folder.mkdir()
        folder_retry = json.loads(subprocess.check_output(
            args + ['index', '--resume', folder_batch['batch_id'], '--json'], env=env, timeout=30))
        assert folder_retry['state'] == 'complete' and folder_retry['videos'] == [], folder_retry
        if os.name != 'nt':
            four = root / 'four.mkv'
            video(ffmpeg, four, [('start-light.png', 3), ('endgame-arrow.png', 3)])
            with subprocess.Popen(args + ['index', '--source', str(four), '--asr', 'off', '--json'],
                                  env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as running:
                event = json.loads(running.stderr.readline())
                assert event['video']['state'] == 'running', event
                running.send_signal(signal.SIGINT)
                stdout, stderr = running.communicate(timeout=20)
                cancelled = json.loads(stdout)
                assert cancelled['state'] == 'cancelled', (cancelled, stderr)
            resumed = subprocess.run(args + ['index', '--resume', event['batch_id'], '--json'],
                                     env=env, text=True, capture_output=True, timeout=150)
            assert resumed.returncode == 0, resumed.stderr
            assert json.loads(resumed.stdout)['videos'][0]['state'] in ('done', 'skipped'), resumed.stdout
    return 0


if __name__ == '__main__':
    sys.exit(main())
