#!/usr/bin/env python3
"""Regenerates the chess vision parity fixtures.

Renders synthetic digital boards from permissively licensed Lichess piece PNGs
(chessnut: Apache-2.0, fantasy: MIT; see README.md), then records what the
Python reference adapter (scripts/chess_pilot/nn_adapter.py with OpenCV DNN)
reads from each frame. The C++ adapter must agree with these records.

    python tests/fixtures/chess_vision/generate.py --pieces DIR --model FILE
"""
import argparse
import json
import pathlib
import random
import sys

import cv2
import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[3]))

from scripts.chess_pilot.adapter import Layout
from scripts.chess_pilot.locator import detect_boards
from scripts.chess_pilot.nn_adapter import OnnxAdapter

HERE = pathlib.Path(__file__).resolve().parent
NAMES = {'P': 'wP', 'N': 'wN', 'B': 'wB', 'R': 'wR', 'Q': 'wQ', 'K': 'wK',
         'p': 'bP', 'n': 'bN', 'b': 'bB', 'r': 'bR', 'q': 'bQ', 'k': 'bK'}
START = 'rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR'
MIDGAME = 'r1bq1rk1/pp2bppp/2n1pn2/3p4/2PP4/2N1PN2/PP2BPPP/R2QKB1R'
ENDGAME = '8/5k2/3p4/1p1Pp2p/pP2Pp1P/P4P1K/8/8'


def expand(placement):
    rows = []
    for rank in placement.split('/'):
        row = ''
        for ch in rank:
            row += '.' * int(ch) if ch.isdigit() else ch
        rows.append(row)
    return rows  # rank 8 first


def render(placement, pieces, light, dark, size, frame=(1280, 720), origin=(80, 40), flipped=False,
           highlights=(), arrow=None, cover=None, seed=0):
    rng = random.Random(seed)
    img = Image.new('RGB', frame, (30, 32, 36))
    draw = ImageDraw.Draw(img)
    # Sidebar clutter: move list stripes and a fake video tile.
    for i in range(14):
        y = 40 + i * 44
        draw.rectangle([origin[0] + size + 40, y, frame[0] - 40, y + 30], fill=(48 + rng.randint(0, 20),) * 3)
    draw.rectangle([frame[0] - 300, frame[1] - 200, frame[0] - 40, frame[1] - 40], fill=(90, 70, 60))
    rows = expand(placement)
    step = size / 8
    for r in range(8):
        for c in range(8):
            br, bc = (7 - r, 7 - c) if flipped else (r, c)
            x0 = origin[0] + round(c * step)
            y0 = origin[1] + round(r * step)
            x1 = origin[0] + round((c + 1) * step)
            y1 = origin[1] + round((r + 1) * step)
            colour = light if (r + c) % 2 == 0 else dark
            if (br, bc) in highlights:
                colour = tuple(int(0.5 * a + 0.5 * b) for a, b in zip(colour, (246, 246, 105)))
            draw.rectangle([x0, y0, x1 - 1, y1 - 1], fill=colour)
            piece = rows[br][bc]
            if piece != '.':
                sprite = pieces[piece].resize((x1 - x0, y1 - y0), Image.Resampling.LANCZOS)
                img.paste(sprite, (x0, y0), sprite)
    if arrow:
        (r0, c0), (r1, c1) = arrow
        p0 = (origin[0] + (c0 + 0.5) * step, origin[1] + (r0 + 0.5) * step)
        p1 = (origin[0] + (c1 + 0.5) * step, origin[1] + (r1 + 0.5) * step)
        overlay = Image.new('RGBA', frame, (0, 0, 0, 0))
        ImageDraw.Draw(overlay).line([p0, p1], fill=(255, 170, 0, 150), width=int(step * 0.18))
        img = Image.alpha_composite(img.convert('RGBA'), overlay).convert('RGB')
        draw = ImageDraw.Draw(img)
    if cover:
        r, c = cover
        x0 = origin[0] + round(c * step)
        y0 = origin[1] + round(r * step)
        draw.ellipse([x0 + 6, y0 + 6, x0 + round(step) - 6, y0 + round(step) - 6], fill=(128, 128, 128))
    return img


def load_pieces(root, name):
    return {ch: Image.open(root / name / f'{file}.png').convert('RGBA') for ch, file in NAMES.items()}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--pieces', required=True, type=pathlib.Path)
    parser.add_argument('--model', required=True, type=pathlib.Path)
    args = parser.parse_args()
    chessnut = load_pieces(args.pieces, 'chessnut')
    fantasy = load_pieces(args.pieces, 'fantasy')
    green = ((238, 238, 210), (118, 150, 86))
    brown = ((240, 217, 181), (181, 136, 99))
    blue = ((222, 227, 230), (140, 162, 173))
    cases = [
        ('start-light', START, chessnut, brown, 640, {}),
        ('midgame-green', MIDGAME, fantasy, green, 608, {'highlights': ((3, 3), (1, 3))}),
        ('midgame-flipped', MIDGAME, chessnut, blue, 576, {'flipped': True}),
        ('endgame-arrow', ENDGAME, fantasy, brown, 640, {'arrow': ((3, 3), (1, 5)), 'highlights': ((6, 7),)}),
        ('start-covered', START, chessnut, green, 640, {'cover': (7, 4)}),
    ]
    records = []
    for name, placement, pieces, theme, size, extra in cases:
        img = render(placement, pieces, theme[0], theme[1], size, **extra)
        img.save(HERE / f'{name}.png', optimize=True)
        records.append((name, placement, extra))
    blank = Image.new('RGB', (1280, 720), (24, 24, 28))
    ImageDraw.Draw(blank).rectangle([200, 150, 1080, 570], fill=(60, 80, 120))
    blank.save(HERE / 'no-board.png', optimize=True)
    records.append(('no-board', None, {}))

    expected = []
    for name, truth, extra in records:
        rgb = np.array(Image.open(HERE / f'{name}.png').convert('RGB'))
        boards = detect_boards(rgb)
        adapter = OnnxAdapter(cv2, str(args.model), auto_locate=True)
        layout = Layout('fixture-v1', 'main', (0, 0, 0, 0), None)
        result = adapter.inspect(rgb, 0, (1, 1000), [layout])
        expected.append({
            'name': name,
            'truth': truth,
            'flipped': bool(extra.get('flipped')),
            'covered': list(extra['cover']) if 'cover' in extra else None,
            'python_box': [boards[0].x, boards[0].y, boards[0].size] if boards else None,
            'python_status': result['status'],
            'python_placement': result['placement'],
            'python_orientation': result.get('orientation'),
        })
    (HERE / 'expected.json').write_text(json.dumps(expected, indent=1) + '\n')
    for item in expected:
        print(item['name'], item['python_status'], item['python_placement'] == item['truth'], item['python_box'])


if __name__ == '__main__':
    main()
