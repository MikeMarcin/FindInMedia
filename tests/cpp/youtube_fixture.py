#!/usr/bin/env python3
"""A real controlled yt-dlp child: bounded public-contract outputs, no network."""
import json
import os
from pathlib import Path
import sys
import time

args = sys.argv[1:]
if args == ['--version'] or args == ['-version']:
    print('controlled acquisition fixture v1')
    sys.exit(0)
if '-show_entries' in args:
    print(json.dumps({'streams':[{'width':1280,'height':720,'start_time':('1.000000' if os.environ.get('FIM_VIDEO_FAULT') == 'clock' else '0.000000'),'duration':'12.000000','time_base':'1/90000'}]}))
    sys.exit(0)
if '--max-filesize' in args:
    fault = os.environ.get('FIM_VIDEO_FAULT')
    if fault == 'large':
        with open(args[args.index('--output') + 1], 'wb') as file:
            file.truncate(1024*1024*1024+1)
        sys.exit(0)
    if fault == 'hang':
        time.sleep(120)
    if 'missing0001' in args[-1]:
        print('Video access denied', file=sys.stderr)
        sys.exit(1)
    Path(args[args.index('--output') + 1]).write_bytes(b'controlled-video-asset-v1')
    sys.exit(0)
url = args[-1]
video_ids = ['abcdefghijk', 'lmnopqrstuv', 'missing0001']
if 'PLhang' in url:
    time.sleep(120)
if 'PLflood' in url:
    sys.stdout.write('x' * (1024 * 1024 + 1))
    sys.exit(0)
if 'PLmalformed' in url:
    print('{invalid')
    sys.exit(0)
if '--dump-single-json' in args:
    def video(vid):
        return {'id': vid, 'url': vid, 'title': 'Fixture ' + vid,
                'channel': 'Fixture channel', 'channel_id': 'UCfixture',
                'availability': 'public', 'duration': 12}
    if 'watch?' in url:
        value = video(url.split('v=')[1])
    elif '/playlists' in url:
        value = {'id': 'UCfixture', 'title': 'Fixture channel', 'entries': [
            {'_type': 'url', 'id': 'PLfixture', 'url': 'https://www.youtube.com/playlist?list=PLfixture', 'title': 'Fixture playlist'},
            {'_type': 'url', 'id': 'PLoverlap', 'url': 'https://www.youtube.com/playlist?list=PLoverlap', 'title': 'Overlap'}]}
    elif 'PLcycle' in url:
        value = {'id': 'PLcycle', 'entries': [{'_type': 'url', 'id': 'PLcycle', 'url': url}]}
    else:
        sequence = [video(v) for v in video_ids]
        if 'PLoverlap' in url:
            sequence = [video(video_ids[0])]
        if 'PLpages' in url:
            sequence = [video(f'{n:011d}') for n in range(75)]
        start, end = map(int, args[args.index('--playlist-items') + 1].split(':'))
        value = {'id': 'PLfixture', 'title': 'Fixture collection', 'channel': 'Fixture channel',
                 'entries': sequence[start-1:end]}
    print(json.dumps(value))
else:
    vid = url.split('v=')[1]
    if vid == 'missing0001':
        print('Captions unavailable', file=sys.stderr)
        sys.exit(1)
    output = Path(args[args.index('-o') + 1])
    lang = args[args.index('--sub-langs') + 1].split('.')[0]
    output.with_suffix('.info.json').write_text(json.dumps({'title': 'Fixture ' + vid}))
    output.with_suffix('.' + lang + '.vtt').write_text('WEBVTT\n\n00:00:02.000 --> 00:00:04.000\nrollback networking ' + lang + '\n')
