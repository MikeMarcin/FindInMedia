"""Reproducible private qualification; original fixtures and development only.

No heldout pixels/labels, model download, decoder or publisher is composed.
Run with an explicitly supplied task-local OpenCV runtime and private output.
"""
from collections import Counter
from dataclasses import replace
from datetime import datetime, timezone
import argparse
import hashlib
import json
from pathlib import Path
import resource
import sys
import time

import numpy as np
from PIL import Image

from .adapter import Adapter, Layout
from .templates import bank, render
from .rules import parse_placement

START = 'rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR'
ALL_CLASSES = 'pnbrqkPN/BRQKpnbr/qkPNBRQK/8/8/8/8/8'
THRESHOLDS = (0.005, 0.01, 0.02, 0.04, 0.08)


def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest()


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2, sort_keys=True) + '\n')


def fixtures(cv, output):
    adapter = Adapter(cv)
    outcomes = []

    def check(name, expected, pixels, layout=None, **kwargs):
        layouts = kwargs.pop('layouts', [layout or Layout('original-v1', 'main', (0, 0, 384, 384), 'white_bottom')])
        active_adapter=kwargs.pop('adapter',adapter)
        result = active_adapter.inspect(pixels, kwargs.pop('pts', 15360), kwargs.pop('time_base', (1, 15360)), layouts, **kwargs)
        assert result['status'] == expected, (name, result['status'], expected)
        assert result['auto_publish'] is False
        if 'squares' in result:
            assert len(result['squares']) == 64
            assert result['board_confidence'] is None
            assert all(len(s['candidates']) <= 3 for s in result['squares'])
            assert all(v is None for v in result['hidden_state'].values())
        outcomes.append({'case': name, 'expected_status': expected, 'observed_status': result['status'], 'pass': True})
        return result

    for size, orientation, offset, canvas in [(384, 'white_bottom', (0, 0), None), (512, 'black_bottom', (32, 24), (576, 560))]:
        layout = Layout('original-v1', 'main', (*offset, size, size), orientation)
        for value, suffix in [(START, 'starting'), (ALL_CLASSES, 'all-classes')]:
            pixels = render(value, size, orientation, offset, canvas)
            result = check(f'{size}-{orientation}-{suffix}', 'board', pixels, layout)
            assert result['placement'] == value
            path = output / f'original-{size}-{orientation}-{suffix}.png'
            Image.fromarray(pixels).save(path)
    pixels = render(START)
    layout = Layout('original-v1', 'main', (0, 0, 384, 384), 'white_bottom')
    check('unknown-orientation', 'ambiguous_orientation', pixels, replace(layout, orientation=None))
    check('no-board-uniform', 'no_board', np.full_like(pixels, 80))
    check('tiny-crop', 'insufficient_resolution', render(START, 248), replace(layout, crop=(0, 0, 248, 248)))
    # Minimum pixels admit the grid, but do not certify piece recognition.
    check('minimum-crop-ambiguous', 'ambiguous', render(START, 256), replace(layout, crop=(0, 0, 256, 256)))
    check('perspective', 'unsupported_layout', pixels, replace(layout, perspective=True))
    check('crop-outside-frame', 'unsupported_layout', pixels, replace(layout, crop=(10, 10, 384, 384)))
    check('moving-layout', 'moving_layout', pixels, previous=np.zeros((383, 384, 3), np.uint8))
    check('motion-abstention', 'animation', pixels, previous=np.zeros_like(pixels))
    overlay = pixels.copy(); overlay[145:180, 145:190] = (255, 0, 0)
    result = check('occluded-square', 'ambiguous', overlay)
    assert result['quality']['overlay'] and result['quality']['occlusion'] and result['placement'] is None
    assert any(s['overlay'] and s['resolved'] is None for s in result['squares'])
    # Original stable background highlights preserve visibly drawn glyphs.
    # They deliberately cross the chroma threshold while retaining direct
    # grayscale template agreement; the input pixels are never repaired.
    highlight = pixels.copy()
    for row,col,bg,color in [(6,4,(238,218,181),(255,237,20)),(1,4,(177,137,101),(245,126,20))]:
        patch=highlight[row*48:(row+1)*48,col*48:(col+1)*48]
        patch[np.all(patch==bg,axis=2)]=color
    result = check('stable-visible-glyph-highlights', 'board', highlight, previous=highlight.copy())
    assert result['placement']==START and result['quality']['overlay'] and not result['quality']['occlusion']
    assert sum(s['overlay'] and s['resolved'] is not None for s in result['squares'])==2
    Image.fromarray(highlight).save(output / 'original-visible-glyph-highlights.png')
    # A different-luminance background tint failed the old distance/residual
    # check even though every original glyph/antialias pixel is unchanged.
    red=pixels.copy()
    for row,col,bg in [(6,4,(238,218,181)),(1,4,(177,137,101))]:
        patch=red[row*48:(row+1)*48,col*48:(col+1)*48]
        patch[np.all(patch==bg,axis=2)]=(226,94,88)
    unchanged=red.copy()
    result=check('stable-visible-glyph-red-background-tint','board',red,previous=red.copy())
    assert result['placement']==START and np.array_equal(red,unchanged)
    assert not result['quality']['occlusion']
    assert sum(s['background_tint_variant'] is not None for s in result['squares'])==2
    for row,piece in [(6,'P'),(1,'p')]:
        key=((row+4)%2,piece);mask=adapter.backgrounds[key]
        patch=red[row*48:(row+1)*48,4*48:5*48]
        match=adapter._match(cv.cvtColor(patch,cv.COLOR_RGB2GRAY),np.array((226,94,88),np.uint8),key)
        assert match[3] and np.array_equal(match[2][~mask],adapter.template_pixels[key][~mask])
    Image.fromarray(red).save(output / 'original-red-visible-tint.png')
    damaged=red.copy();damaged[6*48+13:6*48+31,4*48+12:4*48+35]=(226,94,88)
    result=check('red-tint-with-destructive-cover','ambiguous',damaged,previous=damaged.copy())
    assert next(s for s in result['squares'] if s['display_square']==[6,4])['resolved'] is None
    full=red.copy();full[6*48:7*48,4*48:5*48]=(226,94,88)
    result=check('red-tint-whole-piece-cover','ambiguous',full,previous=full.copy())
    assert next(s for s in result['squares'] if s['display_square']==[6,4])['resolved'] is None
    check('drag-on-red-tint','animation',red,previous=np.zeros_like(red))
    same_luminance=pixels.copy();patch=same_luminance[6*48:7*48,4*48:5*48]
    patch[np.all(patch==(245,245,245),axis=2)]=(255,255,150)
    result=check('same-luminance-colored-foreground-conflict','ambiguous',same_luminance,previous=same_luminance.copy())
    assert next(s for s in result['squares'] if s['display_square']==[6,4])['resolved'] is None
    # Same-luminance opaque color fully hiding an original pawn must not
    # become a false empty square merely because the empty template matches.
    hidden=pixels.copy();hidden[6*48:7*48,4*48:5*48]=(255,237,20)
    result=check('whole-piece-colored-cover', 'ambiguous', hidden, previous=hidden.copy())
    affected=next(s for s in result['squares'] if s['display_square']==[6,4])
    assert affected['occlusion'] and affected['resolved'] is None
    Image.fromarray(hidden).save(output / 'original-whole-piece-cover.png')
    # A localized annotation cannot invent the pixels beneath it.
    covered=highlight.copy();covered[6*48+13:6*48+31,4*48+12:4*48+35]=(255,0,0)
    result=check('highlight-with-destructive-cover', 'ambiguous', covered, previous=covered.copy())
    assert next(s for s in result['squares'] if s['display_square']==[6,4])['resolved'] is None
    check('drag-on-highlight', 'animation', highlight, previous=np.zeros_like(highlight))
    second = replace(layout, track='secondary')
    check('two-tracks-need-selection', 'ambiguous_track_selection', pixels, layouts=[layout, second])
    check('two-tracks-selected', 'board', pixels, layouts=[layout, second], selected_track='main')
    check('three-tracks-rejected', 'ambiguous_track_selection', pixels, layouts=[layout, second, replace(layout, track='third')], selected_track='main')
    for clock in [None, (0, 15360), (1,), (1, 2**32), ('1', 15360)]:
        check(f'invalid-clock-{clock}', 'invalid_clock', pixels, time_base=clock)
    check('negative-pts', 'invalid_clock', pixels, pts=-1)
    check('corrupt-frame', 'decoder_failure', np.zeros((384, 384), np.uint8))
    check('oversize-frame', 'budget_exceeded', np.zeros((2161, 8, 3), np.uint8))
    supplied=bank();supplied.pop((0,'q'))
    custom=Adapter(cv,template_bank=supplied,bank_id='original-partial-background-fixture-v1')
    result=custom.inspect(pixels,15360,(1,15360),[layout])
    assert result['placement']==START and result['unavailable_class_backgrounds']['0']==['q']
    assert result['calibration']['template_bank_id']=='original-partial-background-fixture-v1'
    outcomes.append({'case':'supplied-original-bank-missing-pair-explicit','pass':True})
    for name,broken in [('missing-class',{k:v for k,v in bank().items() if k[1]!='q'}),
                        ('malformed-pixels',{**bank(),(0,'p'):np.zeros((49,48,3),np.uint8)}),
                        ('invalid-class',{**bank(),(0,'z'):np.zeros((48,48,3),np.uint8)})]:
        try:Adapter(cv,template_bank=broken)
        except ValueError:pass
        else:raise AssertionError(name)
        outcomes.append({'case':f'supplied-bank-{name}-rejected','pass':True})
    # Authored spatial support, independently of RGB membership: a quantized
    # background can share colors with antialias pixels without erasing them.
    original=bank();support={}
    quantized={};yy,xx=np.indices((48,48))
    for key,image in original.items():
        background=np.array((238,218,181) if key[0]==0 else (177,137,101),np.uint8)
        support[key]=~np.all(image==background,axis=2)
        copy=image.copy();bg=~support[key]
        copy[:,:,0][bg]=np.clip(copy[:,:,0][bg].astype(int)+(xx%5-2)[bg],0,255)
        # Adjacent-square blending contaminates only the outer background.
        border=(xx<2)|(yy<2)|(xx>=46)|(yy>=46)
        copy[bg & border]=(200,120,80)
        quantized[key]=copy
    spatial=Adapter(cv,template_bank=quantized,bank_id='original-quantized-v1',template_support=support,support_id='original-authored-spatial-v1')
    tinted=pixels.copy()
    pieces=parse_placement(START)
    for row in range(8):
        for col in range(8):tinted[row*48:(row+1)*48,col*48:(col+1)*48]=quantized[((row+col)%2,pieces[(7-row)*8+col])]
    check('nonuniform-spatial-unhighlighted','board',tinted,adapter=spatial)
    for row,col,piece in [(6,4,'P'),(1,4,'p')]:
        key=((row+col)%2,piece);patch=tinted[row*48:(row+1)*48,col*48:(col+1)*48]
        patch[:]=quantized[key];bg=~support[key]
        patch[bg]=(226,94,88);patch[:,:,0][bg]=np.clip(patch[:,:,0][bg].astype(int)+(xx%5-2)[bg],0,255)
    result=check('nonuniform-spatial-visible-glyphs','board',tinted,adapter=spatial,previous=tinted.copy())
    assert result['placement']==START and not result['quality']['occlusion']
    for row,piece in [(6,'P'),(1,'p')]:
        key=((row+4)%2,piece);patch=tinted[row*48:(row+1)*48,4*48:5*48]
        match=spatial._match(cv.cvtColor(patch,cv.COLOR_RGB2GRAY),np.array((226,94,88),np.uint8),key)
        assert match[3] and np.array_equal(match[2][support[key]],quantized[key][support[key]])
    damaged=tinted.copy();damaged[6*48+13:6*48+31,4*48+12:4*48+35]=(226,94,88)
    result=check('nonuniform-spatial-destructive-cover','ambiguous',damaged,adapter=spatial,previous=damaged.copy())
    assert next(s for s in result['squares'] if s['display_square']==[6,4])['resolved'] is None
    hidden=tinted.copy();hidden[6*48:7*48,4*48:5*48]=(226,94,88)
    result=check('nonuniform-spatial-whole-glyph-cover','ambiguous',hidden,adapter=spatial,previous=hidden.copy())
    assert next(s for s in result['squares'] if s['display_square']==[6,4])['resolved'] is None
    conflict=tinted.copy();patch=conflict[6*48:7*48,4*48:5*48]
    patch[np.all(patch==(245,245,245),axis=2)]=(255,255,150)
    result=check('nonuniform-spatial-same-luminance-foreground-cover','ambiguous',conflict,adapter=spatial,previous=conflict.copy())
    assert next(s for s in result['squares'] if s['display_square']==[6,4])['resolved'] is None
    check('nonuniform-spatial-drag','animation',tinted,adapter=spatial,previous=np.zeros_like(tinted))
    # Small residual components are background noise; coherent visible strokes
    # cannot establish empty, including when average square distance is low.
    residual=np.zeros((48,48),np.int16);residual[14:20,14:20]=40
    assert adapter._empty_conflict(residual)
    residual[:]=0;residual[14:16,14:16]=40
    assert not adapter._empty_conflict(residual)
    outcomes.append({'case':'empty-connected-foreground-versus-isolated-noise','pass':True})
    residual[:]=0;residual[4:12,3:9]=40
    labels=np.zeros((48,48),bool);labels[:18,:9]=True
    assert adapter._empty_conflict(residual) and not adapter._empty_conflict(residual,labels)
    residual[20:26,20:26]=40
    assert adapter._empty_conflict(residual,labels)
    outcomes.append({'case':'coordinate-label-gate-exclusion-preserves-central-foreground','pass':True})
    check('coordinate-label-regions-full-distance-unchanged','board',pixels,replace(layout,coordinate_label_regions=((7,0,0,0,9,18),)))
    for name,regions in [('too-many',((0,0,0,0,1,1),)*33),('outside',((0,0,47,0,2,2),)),('too-large',((0,0,0,0,18,18),))]:
        check('coordinate-label-'+name+'-rejected','unsupported_layout',pixels,replace(layout,coordinate_label_regions=regions))
    for name,broken,identity in [('missing-key',{k:v for k,v in support.items() if k!=(0,'P')},'bad'),
                                 ('wrong-pixels',{**support,(0,'P'):np.zeros((47,48),bool)},'bad'),
                                 ('empty-has-glyph',{**support,(0,'.'):np.ones((48,48),bool)},'bad'),
                                 ('missing-identity',support,None)]:
        try:Adapter(cv,template_bank=quantized,template_support=broken,support_id=identity)
        except ValueError:pass
        else:raise AssertionError(name)
        outcomes.append({'case':f'spatial-support-{name}-rejected','pass':True})
    Image.fromarray(tinted).save(output/'original-nonuniform-spatial-tint.png')
    template_paths = []
    for (tone, piece), image in bank().items():
        label = 'empty' if piece == '.' else ('white-' if piece.isupper() else 'black-') + piece.lower()
        path = output / f'original-template-{tone}-{label}.png'
        Image.fromarray(image).save(path); template_paths.append(path)
    write_json(output / 'original-fixtures.json', {
        'provenance': 'Original geometric artwork authored in templates.py; no fonts, video crops, remote weights or traced third-party pieces.',
        'template_count': len(template_paths), 'template_hashes': {p.name: digest(p) for p in template_paths},
        'two_configuration_cases': 4, 'cases': outcomes,
        'interpretation': 'Synthetic geometry/contract checks, not unseen layout or real footage accuracy.'})
    return len(outcomes)


def development(cv, root, gold_path, output, full_scout):
    # Reject source2 before deserializing label contents; source2 is never opened.
    rows = []
    with gold_path.open() as stream:
        for line in stream:
            if '"source_ref": "private-source:0"' not in line and '"source_ref": "private-source:1"' not in line:
                continue
            row = json.loads(line)
            assert row['source_ref'] in ('private-source:0', 'private-source:1')
            if row['board_track'] == 'main' and 'stable_dwell' in row['phenomena'] and row['placement'] and not row['unknown_squares']:
                rows.append(row)
    samples = {source: json.loads((root / f'source{source}' / 'samples.json').read_text())['samples'] for source in (0, 1)}
    adapters = {threshold: Adapter(cv, threshold) for threshold in THRESHOLDS}
    stats = {str(t): Counter() for t in THRESHOLDS}
    provenance = []
    started = time.monotonic()
    with (output / 'development-probes.jsonl').open('w') as stream:
        for row in rows:
            source = int(row['source_ref'][-1]); lo = row['onset_interval_ms'][1]; hi = row['end_interval_ms'][0]
            eligible = [s for s in samples[source] if lo <= s['pts_ms'] < hi]
            assert eligible, row['label_id']
            sample = min(eligible, key=lambda s: (abs(s['pts_ms'] - (lo + hi) / 2), s['pts_ms']))
            path = root / f'source{source}' / sample['file']
            image = np.asarray(Image.open(path).convert('RGB'))
            layout = Layout(f'dev-source{source}-main-v1', 'main', (0, 0, image.shape[1], image.shape[0]), row['orientation'])
            results = {}
            for threshold, adapter in adapters.items():
                result = adapter.inspect(image, sample['pts_ms'] * 15360 // 1000, (1, 15360), [layout])
                stats[str(threshold)]['eligible_gold_dwells'] += 1
                key = 'abstentions' if result['placement'] is None else 'exact_probe_boards' if result['placement'] == row['placement'] else 'wrong_probe_boards'
                stats[str(threshold)][key] += 1
                stats[str(threshold)]['resolved_squares'] += sum(s['resolved'] is not None for s in result.get('squares', []))
                results[str(threshold)] = result
            assert sample['pts_ms'] * 15360 % 1000 == 0
            metadata = json.loads((root / f'source{source}' / 'samples.json').read_text())
            record = {'source': source, 'label_id': row['label_id'], 'pts_ms': sample['pts_ms'], 'frame_sha256': digest(path),
                      'source_resolution': [1280,720], 'source_crop': metadata['crop'],
                      'working_resolution': list(image.shape[1::-1]), 'results': results}
            stream.write(json.dumps(record, separators=(',', ':')) + '\n')
            provenance.append({k: record[k] for k in ('source', 'label_id', 'pts_ms', 'frame_sha256')})
    # No threshold with unsupported real precision can enable publication.
    freeze = {'schema': 'findinmedia.development-calibration.v1', 'frozen_at_utc': datetime.now(timezone.utc).isoformat(),
              'threshold': 0.02, 'runner_margin': 0.002, 'auto_publish': False,
              'reason': 'Publication disabled: probe calibration alone cannot qualify whole-occurrence precision/coverage.',
              'development_sources': [0, 1], 'source2_used': False, 'gold_dwells': len(rows),
              'statistics': {k: dict(v) for k, v in stats.items()}, 'probes': provenance,
              'score_interpretation': 'One actual-PTS representative frame per stable main-track development dwell; diagnostics, not occurrence precision.'}
    write_json(output / 'development-calibration-freeze.json', freeze)
    scout = Counter()
    if full_scout:
        adapter = Adapter(cv); previous = None
        with (output / 'development-scout.jsonl').open('w') as stream:
            for source in (0, 1):
                previous = None
                for sample in samples[source]:
                    path = root / f'source{source}' / sample['file']; image = np.asarray(Image.open(path).convert('RGB'))
                    layout = Layout(f'dev-source{source}-main-v1', 'main', (0, 0, image.shape[1], image.shape[0]), 'white_bottom' if source == 0 else 'black_bottom')
                    result = adapter.inspect(image, sample['pts_ms'] * 15360 // 1000, (1, 15360), [layout], previous=previous)
                    previous = image
                    scout[f'source{source}-samples'] += 1; scout[result['status']] += 1
                    scout['complete-review-boards'] += result['placement'] is not None
                    assert result['auto_publish'] is False
                    assert sample['pts_ms'] * 15360 % 1000 == 0
                    stream.write(json.dumps({'source': source, 'pts_ms': sample['pts_ms'], 'source_resolution': [1280,720],
                                             'working_resolution': list(image.shape[1::-1]),
                                             'frame_sha256': digest(path), 'result': result}, separators=(',', ':')) + '\n')
                    if scout[f'source{source}-samples'] % 100 == 0:
                        print(f'development source {source}: {scout[f"source{source}-samples"]} directly processed actual-PTS frames', flush=True)
    report = {'probe_statistics': freeze['statistics'], 'development_scout': dict(scout),
              'wall_seconds': time.monotonic() - started, 'process_peak_rss_bytes': resource.getrusage(resource.RUSAGE_SELF).ru_maxrss,
              'opencv_threads_reported': cv.getNumThreads(), 'opencl_enabled': cv.ocl.useOpenCL(),
              'queue_frames_max': 2, 'extractor_processes': 1, 'decoder_processes': 0,
              'holdout_evaluation': 'Not performed; no source2 pixels or parsed gold used.',
              'full_pipeline_resource_qualification': 'Pending: no decoder/publication, cancellation or recovery integration in this prototype.'}
    write_json(output / 'development-outcome.json', report)
    return report


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--opencv-runtime', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--development-root', type=Path)
    parser.add_argument('--gold', type=Path)
    parser.add_argument('--full-scout', action='store_true')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    sys.path.insert(0, str(args.opencv_runtime))
    import cv2
    count = fixtures(cv2, args.output)
    print(f'Original adapter fixtures: {count} passed, 26 original templates, two geometry/orientation configurations', flush=True)
    if args.development_root:
        if args.gold is None: parser.error('--gold is required for development probes')
        result = development(cv2, args.development_root, args.gold, args.output, args.full_scout)
        print(json.dumps(result, sort_keys=True), flush=True)


if __name__ == '__main__':
    main()
