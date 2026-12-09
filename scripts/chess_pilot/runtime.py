"""Local bounded frame effect. The C++ worker owns admission, budgets and checkpoints.

Pixels stream through one ffmpeg child and at most two working frame arrays. No
media, frame sequences, preview crops, predictions or checkpoints are written here.
"""
import hashlib
import json
import os
from pathlib import Path
import re
import selectors
import subprocess
import sys
from fractions import Fraction
from collections import deque


def emit(value):
    print(json.dumps(value, separators=(',', ':'), allow_nan=False), flush=True)


def inspect(request):
    source = request['selection']
    owner = os.getppid()
    child = subprocess.Popen([request['runtime']['ffprobe'], '-v', 'error',
                             '-select_streams', 'v:0', '-show_entries',
                             'stream=width,height,time_base,start_time,duration:format=duration',
                             '-of', 'json', source['path']], stdout=subprocess.PIPE,
                             stderr=subprocess.PIPE, bufsize=0)
    buffers = {child.stdout: bytearray(), child.stderr: bytearray()}
    selector = selectors.DefaultSelector()
    for stream in buffers:
        selector.register(stream, selectors.EVENT_READ)
    try:
        while selector.get_map():
            if os.getppid() != owner:
                raise ValueError('host_disposed')
            for key, _ in selector.select(timeout=.05):
                block = os.read(key.fileobj.fileno(), 4096)
                if not block:
                    selector.unregister(key.fileobj)
                    continue
                buffers[key.fileobj].extend(block)
                if len(buffers[key.fileobj]) > (65536 if key.fileobj is child.stdout else 4096):
                    raise ValueError('diagnostic_limit')
        if child.wait(timeout=3):
            raise ValueError('decoder_failure')
        value = json.loads(buffers[child.stdout])
    finally:
        if child.poll() is None:
            child.kill(); child.wait(timeout=3)
        selector.close(); child.stdout.close(); child.stderr.close()
    stream = value['streams'][0]
    tb = Fraction(stream['time_base'])
    start = Fraction(stream.get('start_time', '0'))
    duration = Fraction(stream.get('duration', value['format']['duration']))
    emit({'type': 'inspected', 'width': int(stream['width']), 'height': int(stream['height']),
          'time_base': [tb.numerator, tb.denominator],
          'decoder_origin_ms': int(start * 1000), 'duration_ms': int(duration * 1000)})


ADAPTER_CACHE = {'key': None, 'cv2': None, 'adapter': None}


def _get_adapter(runtime, layout):
    cache_key = json.dumps({
        'opencv_runtime': runtime['opencv_runtime'],
        'opencv_version': runtime['opencv_version'],
        'layout': layout,
    }, sort_keys=True)
    if ADAPTER_CACHE['key'] == cache_key:
        return ADAPTER_CACHE['cv2'], ADAPTER_CACHE['adapter']
    if runtime['opencv_runtime'] not in sys.path:
        sys.path.insert(0, runtime['opencv_runtime'])
    import cv2
    import numpy as np
    from PIL import Image
    from scripts.chess_pilot.adapter import Adapter
    if cv2.__version__ != runtime['opencv_version']:
        raise ValueError('config_changed:opencv_version')
    auto_locate = bool(layout.get('auto_locate', False))
    if layout.get('model_path'):
        from scripts.chess_pilot.nn_adapter import OnnxAdapter
        adapter = OnnxAdapter(
            cv2,
            layout['model_path'],
            model_id=layout.get('bank_id', 'square-cnn-v1'),
            min_prob=float(layout.get('min_prob', 0.85)),
            min_margin=float(layout.get('min_margin', 0.40)),
            max_unknown_prob=float(layout.get('max_unknown_prob', 0.95)),
            auto_locate=auto_locate,
        )
    else:
        bank = support = None
        if layout.get('templates'):
            bank = {}; support = {} if layout.get('support_id') else None
            for entry in layout['templates']:
                key = entry['tone'], entry['piece']
                image = Image.open(entry['path'])
                if image.size != (48, 48):
                    raise ValueError('invalid_template')
                bank[key] = np.asarray(image.convert('RGB'))
                if support is not None:
                    image = Image.open(entry['support_path'])
                    if image.size != (48, 48):
                        raise ValueError('invalid_template')
                    support[key] = np.asarray(image) > 0
        adapter = Adapter(cv2, layout['threshold'], layout['margin'], bank,
                          layout['bank_id'], support, layout.get('support_id'))
    ADAPTER_CACHE['key'] = cache_key
    ADAPTER_CACHE['cv2'] = cv2
    ADAPTER_CACHE['adapter'] = adapter
    return cv2, adapter


def extract(request):
    runtime = request['runtime']
    selection = request['selection']
    layout = selection['layout']
    auto_locate = bool(layout.get('auto_locate', False))
    cv2, adapter = _get_adapter(runtime, layout)
    import numpy as np
    from scripts.chess_pilot.adapter import Layout
    x, y, size = layout['crop']
    work = layout['working_size']
    if auto_locate:
        frame_w = int(selection['width'])
        frame_h = int(selection['height'])
        active = Layout(layout['version'], layout['track'], (x, y, size, size),
                        layout.get('orientation'), layout.get('perspective', False),
                        tuple(tuple(v) for v in layout.get('coordinate_label_regions', [])))
    else:
        frame_w = frame_h = work
        active = Layout(layout['version'], layout['track'], (0, 0, work, work),
                        layout['orientation'], layout.get('perspective', False),
                        tuple(tuple(v) for v in layout.get('coordinate_label_regions', [])))
    lo, hi = request['window']
    origin = selection['decoder_origin_ms']
    offset = selection['source_offset_ms']
    decoder_lo = lo - offset + origin
    decoder_hi = hi - offset + origin
    rate = request['rate']
    tb = Fraction(*selection['time_base'])
    # Select the first real decoder frame in each source-time bin. VFR therefore
    # retains actual PTS and missing bins stay gaps. No fps/PTS reset is used.
    # Integer PTS products keep exact bin boundaries exact. Subtracting two
    # rounded t values can select the next frame at a nominal 100ms boundary.
    def bin_expr(pts):
        return f'floor(({pts}*{tb.numerator * 1000}-{decoder_lo * tb.denominator})*{rate}/{tb.denominator * 1000})'
    expr = (f'gte(pts*{tb.numerator * 1000},{decoder_lo * tb.denominator})*'
            f'lt(pts*{tb.numerator * 1000},{decoder_hi * tb.denominator})*'
            f'(isnan(prev_selected_pts)+gt({bin_expr("pts")},{bin_expr("prev_selected_pts")}))')
    excluded = request.get('exclude_pts', [])
    if excluded:
        bins = {int((Fraction(pts) * tb * 1000 - decoder_lo) * rate / 1000) for pts in excluded}
        expr += '*not(' + '+'.join(f'eq({bin_expr("pts")},{value})'
                                 for value in sorted(bins)) + ')'
    # Qualification pins this ordering: source YUV crop -> scale -> RGB (or full frame for auto_locate).
    if auto_locate:
        filters = f"select='{expr}',format=rgb24,showinfo"
    else:
        filters = f"select='{expr}',crop={size}:{size}:{x}:{y},scale={work}:{work}:flags=bicubic,format=rgb24,showinfo"
    command = [runtime['ffmpeg'], '-hide_banner', '-nostdin', '-nostats', '-loglevel', 'info',
               '-threads', '1', '-filter_threads', '1', '-ss',
               f'{max(0, decoder_lo - origin - 2000) / 1000:.9f}',
               '-t', f'{(decoder_hi - max(origin, decoder_lo - 2000)) / 1000:.9f}', '-copyts',
               '-i', selection['path'], '-an', '-sn', '-dn', '-vf', filters,
               '-fps_mode', 'passthrough', '-threads', '1', '-f', 'rawvideo', '-pix_fmt', 'rgb24', 'pipe:1']
    child = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                             bufsize=0, env=os.environ.copy())
    metadata = deque()
    diagnostics = bytearray()
    pattern = re.compile(rb'\bn:\s*\d+\s+pts:\s*(-?\d+)\s+pts_time:')
    owner = os.getppid()
    selector = selectors.DefaultSelector()
    selector.register(child.stdout, selectors.EVENT_READ)
    selector.register(child.stderr, selectors.EVENT_READ)
    pixels_pending = bytearray()
    lines_pending = bytearray()
    previous = None
    previous_pts = None
    frame_size = frame_w * frame_h * 3
    tb = Fraction(*selection['time_base'])
    count = 0
    try:
        while selector.get_map():
            if os.getppid() != owner:
                raise ValueError('host_disposed')
            for key, _ in selector.select(timeout=.05):
                read_size = 262144 if key.fileobj is child.stdout else 4096
                chunk = os.read(key.fileobj.fileno(), read_size)
                if not chunk:
                    selector.unregister(key.fileobj)
                    continue
                if key.fileobj is child.stdout:
                    pixels_pending.extend(chunk)
                    if len(pixels_pending) > 2 * frame_size:
                        raise ValueError('frame_queue_limit')
                else:
                    lines_pending.extend(chunk)
                    if len(lines_pending) > 65536:
                        raise ValueError('diagnostic_limit')
                    while b'\n' in lines_pending:
                        line, _, rest = lines_pending.partition(b'\n')
                        lines_pending = bytearray(rest)
                        match = pattern.search(line)
                        if match:
                            metadata.append(int(match.group(1)))
                            # These are integer clock references, not decoded pixels.
                            # ffmpeg can emit showinfo before its encoded pipe drains.
                            # Pixel buffering below remains at two frames, with pipe backpressure.
                            if len(metadata) > 50:
                                raise ValueError('metadata_limit')
                        elif b'showinfo' not in line:
                            diagnostics.extend(line + b'\n')
                            if len(diagnostics) > 1024 * 1024:
                                raise ValueError('diagnostic_limit')
            while len(pixels_pending) >= frame_size and metadata:
                data = bytes(pixels_pending[:frame_size]); del pixels_pending[:frame_size]
                pts = metadata.popleft()
                if pts < 0:
                    raise ValueError('invalid_clock')
                decoder_ms = int(pts * tb * 1000)
                source_ms = decoder_ms - origin + offset
                if not lo <= source_ms < hi or (previous_pts is not None and pts <= previous_pts):
                    raise ValueError('invalid_clock')
                pixels = np.frombuffer(data, dtype=np.uint8).reshape((frame_h, frame_w, 3))
                result = adapter.inspect(pixels, pts, selection['time_base'], [active],
                                         selected_track=layout['track'], previous=previous)
                if auto_locate and result.get('crop'):
                    cx, cy, cw, ch = result['crop']
                    previous = pixels[cy:cy + ch, cx:cx + cw].copy()
                else:
                    previous = pixels.copy()
                previous_pts = pts
                squares = [None] * 64
                candidates = [None] * 64
                for square in result.get('squares', []):
                    canonical = square['canonical_square']
                    if canonical is not None:
                        index = (int(canonical[1]) - 1) * 8 + ord(canonical[0]) - ord('a')
                        squares[index] = square['resolved']
                    else:
                        row, col = square['display_square']; index = row * 8 + col
                    candidates[index] = [[v['piece'], None if v['raw_distance'] is None else round(v['raw_distance'], 8)]
                                         for v in square['candidates'] if v['piece'] != 'unknown']
                raw_ori = result.get('orientation') if 'orientation' in result else layout.get('orientation')
                resolved_orientation = raw_ori if raw_ori in ('white_bottom', 'black_bottom') else None
                value = {'type': 'sample', 'pts': pts, 'time_base': selection['time_base'],
                         'decoder_ms': decoder_ms, 'source_ms': source_ms,
                         'track': layout['track'], 'status': result['status'],
                         'placement': result.get('placement'), 'orientation': resolved_orientation,
                         'quality': result.get('quality', {}), 'squares': squares,
                         'candidates': candidates, 'unknown_candidate_allowed_each_square': True,
                         'layout_version': layout['version'],
                         'calibration': result.get('calibration', {}),
                         'score_semantics': result.get('score_semantics', 'raw normalized template squared distance, not probability'),
                         'frame_sha256': hashlib.sha256(data).hexdigest(),
                         'transform': 'source-yuv-fullframe-autolocate-rgb-v1' if auto_locate else 'source-yuv-crop-scale-bicubic-rgb-v1'}
                emit(value)
                count += 1
                if count > 50:
                    raise ValueError('sample_limit')
        child.wait(timeout=3)
        if pixels_pending or metadata:
            raise ValueError('decoder_failure:short_frame')
        if child.returncode:
            raise ValueError('decoder_failure')
        emit({'type': 'window_complete', 'samples': count,
              'opencv_threads': cv2.getNumThreads(), 'opencl': cv2.ocl.useOpenCL(),
              'diagnostic_bytes': len(diagnostics), 'diagnostic_tail': diagnostics[-4096:].decode('utf8', 'replace')})
    finally:
        if child.poll() is None:
            child.kill(); child.wait(timeout=3)
        selector.close(); child.stdout.close(); child.stderr.close()



def _read_request_line(owner):
    """Read one newline-delimited JSON request while watching for parent death."""
    fd = sys.stdin.fileno()
    selector = selectors.DefaultSelector()
    selector.register(fd, selectors.EVENT_READ)
    buf = bytearray()
    try:
        while True:
            if os.getppid() != owner:
                raise ValueError('host_disposed')
            events = selector.select(timeout=0.05)
            if not events:
                continue
            chunk = os.read(fd, 4096)
            if not chunk:
                return bytes(buf)
            buf.extend(chunk)
            if len(buf) > 262144:
                raise ValueError('request_limit')
            if b'\n' in buf:
                line, _, extra = buf.partition(b'\n')
                if extra:
                    raise ValueError('request_framing')
                return bytes(line)
    finally:
        selector.close()


def main():
    owner = os.getppid()
    while True:
        raw = _read_request_line(owner)
        if not raw:
            break
        request = json.loads(raw)
        if request['operation'] == 'inspect':
            inspect(request)
        elif request['operation'] == 'extract':
            extract(request)
        else:
            raise ValueError('unsupported_operation')


if __name__ == '__main__':
    try:
        main()
    except Exception as error:
        emit({'type': 'error', 'error': str(error)[:4096]})
        sys.exit(1)
