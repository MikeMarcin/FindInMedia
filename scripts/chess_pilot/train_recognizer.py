"""Train a compact, open-licensed local CNN square recognizer and export to ONNX.

Uses only open-licensed SVG piece sets (rasterized to RGBA PNGs outside Git) with
realistic digital-video augmentations (highlights, arrows, coordinate labels,
move-hint dots, review badges, mouse cursors, adjacent-square border bleed, crop
jitter, and JPEG/blur artifacts). Zero creator video pixels are used during training.
"""
import argparse
import concurrent.futures
import hashlib
import json
import pathlib
import random
import time

import cv2
import numpy as np
from PIL import Image, ImageDraw, ImageFont
import torch
import torch.nn as nn
import torch.nn.functional as F

CLASSES = ['.', 'P', 'N', 'B', 'R', 'Q', 'K', 'p', 'n', 'b', 'r', 'q', 'k', '?']
PIECE_FILES = {
    'P': 'wP', 'N': 'wN', 'B': 'wB', 'R': 'wR', 'Q': 'wQ', 'K': 'wK',
    'p': 'bP', 'n': 'bN', 'b': 'bB', 'r': 'bR', 'q': 'bQ', 'k': 'bK',
}

BOARD_THEMES = [
    ((238, 238, 210), (118, 150, 86)),   # Chess.com Green
    ((235, 236, 208), (119, 149, 86)),   # Chess.com Green variant
    ((240, 217, 181), (181, 136, 99)),   # Lichess / Chess.com Brown (Alex Banzea!)
    ((236, 214, 178), (180, 135, 98)),   # Brown variant
    ((222, 227, 230), (140, 162, 173)),  # Lichess Blue
    ((234, 233, 210), (75, 115, 153)),   # Chess.com Blue
    ((240, 241, 240), (132, 118, 186)),  # Purple
    ((232, 235, 239), (125, 135, 150)),  # Slate / Icy
    ((237, 224, 200), (168, 121, 79)),   # Walnut / Wood
    ((216, 217, 216), (136, 138, 136)),  # Newspaper / Gray
    ((245, 245, 220), (96, 132, 92)),    # Tournament Green
]

HIGHLIGHT_COLORS = [
    (246, 246, 105),  # Chess.com light last-move yellow
    (186, 202, 68),   # Chess.com dark last-move yellow-green
    (247, 247, 105),  # Bright yellow highlight
    (205, 210, 106),  # Lichess light yellow
    (170, 162, 58),   # Lichess dark yellow
    (235, 97, 80),    # Right-click red/coral
    (211, 83, 70),    # Right-click dark red
    (247, 150, 34),   # Right-click orange
    (82, 176, 220),   # Right-click blue
    (118, 201, 89),   # Right-click green
]

ARROW_COLORS = [
    (255, 170, 0),    # Chess.com / Lichess orange arrow
    (247, 150, 34),   # Chess.com warm orange arrow
    (82, 176, 220),   # Chess.com cyan / sky-blue arrow
    (21, 120, 27),    # Green arrow
    (118, 201, 89),   # Bright green arrow
    (220, 45, 45),    # Red arrow
    (0, 120, 215),    # Deep blue arrow
    (240, 200, 30),   # Yellow arrow
]

BADGE_COLORS = [
    (129, 182, 76),   # Best / Good
    (27, 172, 166),   # Brilliant
    (92, 139, 176),   # Great
    (247, 198, 49),   # Inaccuracy
    (230, 145, 44),   # Mistake
    (202, 52, 49),    # Blunder
    (168, 136, 101),  # Book
]


class SquareCNN(nn.Module):
    def __init__(self, num_classes=len(CLASSES)):
        super().__init__()
        self.features = nn.Sequential(
            nn.Conv2d(3, 32, kernel_size=3, stride=2, padding=1),
            nn.BatchNorm2d(32),
            nn.ReLU(inplace=True),
            nn.Conv2d(32, 32, kernel_size=3, stride=1, padding=1),
            nn.BatchNorm2d(32),
            nn.ReLU(inplace=True),
            nn.Conv2d(32, 64, kernel_size=3, stride=2, padding=1),
            nn.BatchNorm2d(64),
            nn.ReLU(inplace=True),
            nn.Conv2d(64, 64, kernel_size=3, stride=1, padding=1),
            nn.BatchNorm2d(64),
            nn.ReLU(inplace=True),
            nn.Conv2d(64, 96, kernel_size=3, stride=2, padding=1),
            nn.BatchNorm2d(96),
            nn.ReLU(inplace=True),
            nn.Conv2d(96, 128, kernel_size=3, stride=2, padding=1),
            nn.BatchNorm2d(128),
            nn.ReLU(inplace=True),
        )
        self.classifier = nn.Sequential(
            nn.Flatten(),
            nn.Linear(128 * 3 * 3, 192),
            nn.ReLU(inplace=True),
            nn.Dropout(0.2),
            nn.Linear(192, num_classes),
        )

    def forward(self, x):
        return self.classifier(self.features(x))


def load_piece_assets(png_root: pathlib.Path):
    """Load rasterized 64x64 RGBA piece sprites, verifying clear white-vs-black contrast."""
    assets = {ch: [] for ch in PIECE_FILES}
    loaded_sets = []
    for set_dir in sorted(png_root.iterdir()):
        if not set_dir.is_dir():
            continue
        ok = True
        loaded = {}
        w_means, b_means = [], []
        for ch, fname in PIECE_FILES.items():
            p = set_dir / f'{fname}.png'
            if not p.is_file():
                ok = False
                break
            im = Image.open(p).convert('RGBA')
            if im.size != (64, 64):
                im = im.resize((64, 64), Image.Resampling.LANCZOS)
            arr = np.array(im, dtype=np.uint8)
            opaque = arr[:, :, 3] > 200
            if not opaque.any():
                ok = False
                break
            mean_rgb = float(arr[opaque, :3].mean())
            if ch.isupper():
                w_means.append(mean_rgb)
            else:
                b_means.append(mean_rgb)
            loaded[ch] = arr
        if not ok or min(w_means) < 105.0 or max(b_means) > 125.0 or (np.mean(w_means) - np.mean(b_means)) < 60.0:
            continue
        loaded_sets.append(set_dir.name)
        for ch, arr in loaded.items():
            assets[ch].append(arr)
    for ch, items in assets.items():
        if not items:
            raise RuntimeError(f'No valid assets found for piece {ch} under {png_root}')
    return assets, loaded_sets


def _jitter_color(rgb, rng, delta=14):
    return tuple(int(np.clip(c + rng.randint(-delta, delta), 0, 255)) for c in rgb)


def _blend_rgba(dst_rgb, overlay_rgba):
    alpha = overlay_rgba[:, :, 3:4].astype(np.float32) * (1.0 / 255.0)
    out = dst_rgb.astype(np.float32) * (1.0 - alpha) + overlay_rgba[:, :, :3].astype(np.float32) * alpha
    return np.clip(out, 0, 255).astype(np.uint8)


FONT_CACHE = {}


def _get_font(size: int):
    f = FONT_CACHE.get(size)
    if f is not None:
        return f
    for candidate in (
        '/System/Library/Fonts/Supplemental/Arial Bold.ttf',
        '/System/Library/Fonts/Helvetica.ttc',
    ):
        if pathlib.Path(candidate).is_file():
            try:
                f = ImageFont.truetype(candidate, size)
                FONT_CACHE[size] = f
                return f
            except Exception:
                pass
    f = ImageFont.load_default()
    FONT_CACHE[size] = f
    return f


def _finish_square(img: np.ndarray, rng: random.Random) -> np.ndarray:
    if rng.random() < 0.7:
        pad = rng.randint(0, 3)
        if pad > 0:
            x0 = rng.randint(0, 2 * pad)
            y0 = rng.randint(0, 2 * pad)
            sub = img[y0:64 - (2 * pad - y0), x0:64 - (2 * pad - x0)]
            if sub.shape[0] >= 48 and sub.shape[1] >= 48:
                img = sub

    interp = rng.choice([cv2.INTER_AREA, cv2.INTER_CUBIC, cv2.INTER_LINEAR])
    out = cv2.resize(img, (48, 48), interpolation=interp)

    if rng.random() < 0.25:
        out = cv2.GaussianBlur(out, (3, 3), rng.uniform(0.3, 0.85))
    if rng.random() < 0.50:
        ok, enc = cv2.imencode('.jpg', cv2.cvtColor(out, cv2.COLOR_RGB2BGR),
                               [int(cv2.IMWRITE_JPEG_QUALITY), rng.randint(40, 92)])
        if ok:
            dec = cv2.imdecode(enc, cv2.IMREAD_COLOR)
            if dec is not None:
                out = cv2.cvtColor(dec, cv2.COLOR_BGR2RGB)
    if rng.random() < 0.30:
        sigma = rng.uniform(1.0, 4.0)
        noise = np.random.default_rng(rng.randint(0, 2**31 - 1)).normal(0, sigma, out.shape)
        out = np.clip(out.astype(np.float32) + noise, 0, 255).astype(np.uint8)
    return out


def synthesize_square(cls_idx: int, assets: dict, rng: random.Random) -> np.ndarray:
    ch = CLASSES[cls_idx]
    light, dark = rng.choice(BOARD_THEMES)
    is_light = rng.random() < 0.5
    base_col = _jitter_color(light if is_light else dark, rng, delta=16)
    opp_col = _jitter_color(dark if is_light else light, rng, delta=16)

    img = np.empty((64, 64, 3), dtype=np.uint8)
    img[:, :] = base_col

    if rng.random() < 0.18:
        grad = np.linspace(-8, 8, 64, dtype=np.float32)
        if rng.random() < 0.5:
            img = np.clip(img.astype(np.float32) + grad[:, None, None], 0, 255).astype(np.uint8)
        else:
            img = np.clip(img.astype(np.float32) + grad[None, :, None], 0, 255).astype(np.uint8)

    if ch == '?':
        mode = rng.choice(['drag', 'opaque_cover', 'non_board', 'double_piece'])
        if mode == 'non_board':
            sub = rng.choice(['solid_text', 'noise', 'gradient_ui', 'dark_sidebar'])
            if sub == 'noise':
                arr = np.random.default_rng(rng.randint(0, 2**31 - 1)).integers(0, 256, (64, 64, 3), dtype=np.uint8)
                img = cv2.GaussianBlur(arr, (rng.choice([3, 5, 7]),) * 2, 0)
            elif sub == 'gradient_ui':
                c1 = np.array([rng.randint(0, 255) for _ in range(3)], dtype=np.float32)
                c2 = np.array([rng.randint(0, 255) for _ in range(3)], dtype=np.float32)
                t = np.linspace(0, 1, 64, dtype=np.float32)[:, None, None]
                img = np.clip(c1 * (1 - t) + c2 * t, 0, 255).astype(np.uint8)
                im = Image.fromarray(img)
                d = ImageDraw.Draw(im)
                for _ in range(rng.randint(1, 3)):
                    x0, y0 = rng.randint(0, 40), rng.randint(0, 40)
                    d.rectangle([x0, y0, x0 + rng.randint(12, 48), y0 + rng.randint(8, 30)],
                                fill=tuple(rng.randint(0, 255) for _ in range(3)))
                img = np.array(im, dtype=np.uint8)
            else:
                # Clearly non-board dark UI chrome / dense multi-line panel
                bg = tuple(rng.randint(12, 52) for _ in range(3))
                im = Image.new('RGB', (64, 64), bg)
                d = ImageDraw.Draw(im)
                fg = tuple(rng.randint(180, 255) for _ in range(3))
                fnt = _get_font(rng.randint(12, 16))
                d.text((6, 8), rng.choice(['12:34', '9:47', 'Nf3 d5', '+1.4', 'Alex']), fill=fg, font=fnt)
                d.text((6, 34), rng.choice(['0-0', 'e4 c6', 'Moves', '2382', 'Info']), fill=fg, font=fnt)
                img = np.array(im, dtype=np.uint8)
        elif mode == 'drag':
            piece = rng.choice(list(PIECE_FILES.keys()))
            sprite = rng.choice(assets[piece])
            dx = rng.choice([-1, 1]) * rng.randint(22, 36)
            dy = rng.randint(-28, 28)
            if rng.random() < 0.5:
                dx, dy = dy, dx
            M = np.float32([[1, 0, dx], [0, 1, dy]])
            shifted = cv2.warpAffine(sprite, M, (64, 64), borderMode=cv2.BORDER_CONSTANT, borderValue=(0, 0, 0, 0))
            img = _blend_rgba(img, shifted)
        elif mode == 'double_piece':
            p1, p2 = rng.sample(list(PIECE_FILES.keys()), 2)
            s1 = rng.choice(assets[p1])
            s2 = rng.choice(assets[p2])
            M = np.float32([[1, 0, rng.randint(-14, 14)], [0, 1, rng.randint(-14, 14)]])
            s2 = cv2.warpAffine(s2, M, (64, 64), borderMode=cv2.BORDER_CONSTANT, borderValue=(0, 0, 0, 0))
            img = _blend_rgba(_blend_rgba(img, s1), s2)
        elif mode == 'opaque_cover':
            # High-contrast UI modal / popup with border + text (never a plain flat square
            # that would overlap with an empty board square).
            if rng.random() < 0.7:
                piece = rng.choice(list(PIECE_FILES.keys()))
                img = _blend_rgba(img, rng.choice(assets[piece]))
            im = Image.fromarray(img)
            d = ImageDraw.Draw(im)
            w_box = rng.randint(38, 60)
            h_box = rng.randint(30, 56)
            x0 = rng.randint(2, 64 - w_box)
            y0 = rng.randint(2, 64 - h_box)
            dark_modal = rng.random() < 0.5
            fill = tuple(rng.randint(20, 55) for _ in range(3)) if dark_modal else tuple(rng.randint(225, 250) for _ in range(3))
            fg = (235, 235, 235) if dark_modal else (25, 25, 25)
            d.rectangle([x0, y0, x0 + w_box, y0 + h_box], fill=fill, outline=fg, width=2)
            d.text((x0 + 4, y0 + 6), rng.choice(['WIN', 'RESIGN', '+2.3', 'MATE', 'DRAW', 'NEW']), fill=fg, font=_get_font(12))
            img = np.array(im, dtype=np.uint8)
        return _finish_square(img, rng)

    # Highlight background (applies to BOTH empty AND occupied squares)
    if rng.random() < 0.42:
        hcol = _jitter_color(rng.choice(HIGHLIGHT_COLORS), rng, delta=12)
        alpha = rng.uniform(0.45, 0.92)
        img = np.clip(img.astype(np.float32) * (1.0 - alpha) + np.array(hcol, dtype=np.float32) * alpha, 0, 255).astype(np.uint8)

    # Red check glow behind a king
    if ch in ('K', 'k') and rng.random() < 0.20:
        yy, xx = np.mgrid[0:64, 0:64]
        dist = np.sqrt((xx - 32.0) ** 2 + (yy - 32.0) ** 2) / 32.0
        glow = np.clip(1.0 - dist, 0.0, 1.0)[:, :, None] * rng.uniform(0.55, 0.90)
        red = np.array([235, 30, 30], dtype=np.float32)
        img = np.clip(img.astype(np.float32) * (1.0 - glow) + red * glow, 0, 255).astype(np.uint8)

    # Edge coordinate label (varied sizes 10-20px matching Chess.com / Lichess / ChessBase)
    coord_prob = 0.40 if ch == '.' else 0.25
    if rng.random() < coord_prob:
        im = Image.fromarray(img)
        d = ImageDraw.Draw(im)
        fsize = rng.randint(10, 20)
        fnt = _get_font(fsize)
        if rng.random() < 0.65:
            d.text((rng.randint(2, 6), rng.randint(1, 5)), rng.choice('12345678'), fill=opp_col, font=fnt)
        if rng.random() < 0.55:
            d.text((rng.randint(46, 54) - max(0, fsize - 12) // 2,
                    rng.randint(44, 51) - max(0, fsize - 12) // 2),
                   rng.choice('abcdefgh'), fill=opp_col, font=fnt)
        img = np.array(im, dtype=np.uint8)

    # Adjacent-square OR dark UI outer-board-frame border bleed (1-3 px on edges)
    if rng.random() < 0.72:
        bleed = rng.uniform(0.30, 0.90)
        bw = rng.choice([1, 2, 3])
        # ~35% of edge bleeds simulate the dark UI chrome bordering ranks 1/8 or files a/h
        if rng.random() < 0.35:
            adj = np.array([rng.randint(25, 65)] * 3, dtype=np.float32)
        else:
            adj = np.array(opp_col, dtype=np.float32)
        for edge in range(4):
            if rng.random() < 0.55:
                if edge == 0:
                    img[:bw, :] = np.clip(img[:bw, :] * (1 - bleed) + adj * bleed, 0, 255).astype(np.uint8)
                elif edge == 1:
                    img[-bw:, :] = np.clip(img[-bw:, :] * (1 - bleed) + adj * bleed, 0, 255).astype(np.uint8)
                elif edge == 2:
                    img[:, :bw] = np.clip(img[:, :bw] * (1 - bleed) + adj * bleed, 0, 255).astype(np.uint8)
                else:
                    img[:, -bw:] = np.clip(img[:, -bw:] * (1 - bleed) + adj * bleed, 0, 255).astype(np.uint8)

    # Legal move hint dot on empty square
    if ch == '.' and rng.random() < 0.16:
        ov = Image.new('RGBA', (64, 64), (0, 0, 0, 0))
        d = ImageDraw.Draw(ov)
        r = rng.randint(7, 11)
        d.ellipse([32 - r, 32 - r, 32 + r, 32 + r], fill=(0, 0, 0, rng.randint(30, 65)))
        img = _blend_rgba(img, np.array(ov, dtype=np.uint8))

    # Composite piece sprite if occupied
    if ch != '.':
        sprite = rng.choice(assets[ch]).copy()
        scale = rng.uniform(0.84, 1.04)
        dx = rng.uniform(-3.0, 3.0)
        dy = rng.uniform(-3.0, 3.0)
        M = np.float32([
            [scale, 0, (1.0 - scale) * 32.0 + dx],
            [0, scale, (1.0 - scale) * 32.0 + dy],
        ])
        sprite = cv2.warpAffine(sprite, M, (64, 64), flags=cv2.INTER_LINEAR,
                                borderMode=cv2.BORDER_CONSTANT, borderValue=(0, 0, 0, 0))
        if rng.random() < 0.5:
            gain = rng.uniform(0.88, 1.12)
            bias = rng.uniform(-12, 12)
            sprite[:, :, :3] = np.clip(sprite[:, :, :3].astype(np.float32) * gain + bias, 0, 255).astype(np.uint8)
        img = _blend_rgba(img, sprite)

        if rng.random() < 0.08:
            ov = Image.new('RGBA', (64, 64), (0, 0, 0, 0))
            d = ImageDraw.Draw(ov)
            d.ellipse([3, 3, 60, 60], outline=(0, 0, 0, rng.randint(35, 70)), width=5)
            img = _blend_rgba(img, np.array(ov, dtype=np.uint8))

        if rng.random() < 0.12:
            ov = Image.new('RGBA', (64, 64), (0, 0, 0, 0))
            d = ImageDraw.Draw(ov)
            bcol = rng.choice(BADGE_COLORS)
            d.ellipse([43, 2, 62, 21], fill=(*bcol, 240))
            img = _blend_rgba(img, np.array(ov, dtype=np.uint8))

    # Realistic Chess.com / Lichess analysis arrows (1 or 2 arrows: shafts, L-bends, arrowheads)
    if rng.random() < 0.34:
        n_arrows = 2 if rng.random() < 0.25 else 1
        ov = Image.new('RGBA', (64, 64), (0, 0, 0, 0))
        d = ImageDraw.Draw(ov)
        for _ in range(n_arrows):
            acol = rng.choice(ARROW_COLORS)
            alpha = rng.randint(120, 230)
            kind = rng.choice(['shaft', 'arrowhead', 'corner'])
            if kind == 'shaft':
                orient = rng.choice(['v', 'h', 'd'])
                w_line = rng.randint(10, 17)
                if orient == 'v':
                    cx = rng.randint(20, 44)
                    d.line([(cx, -4), (cx, 68)], fill=(*acol, alpha), width=w_line)
                elif orient == 'h':
                    cy = rng.randint(20, 44)
                    d.line([(-4, cy), (68, cy)], fill=(*acol, alpha), width=w_line)
                else:
                    x0, y0 = rng.randint(-8, 72), rng.randint(-8, 72)
                    x1, y1 = rng.randint(-8, 72), rng.randint(-8, 72)
                    d.line([(x0, y0), (x1, y1)], fill=(*acol, alpha), width=w_line)
            elif kind == 'arrowhead':
                ang = rng.choice([0, 45, 90, 135, 180, 225, 270, 315]) * np.pi / 180.0
                ca, sa = float(np.cos(ang)), float(np.sin(ang))
                cx, cy = 32 + rng.randint(-8, 8), 32 + rng.randint(-8, 8)
                sx, sy = cx - ca * 44, cy - sa * 44
                tx, ty = cx + ca * 15, cy + sa * 15
                bx, by = cx - ca * 8, cy - sa * 8
                px, py = -sa * 17, ca * 17
                d.line([(sx, sy), (bx, by)], fill=(*acol, alpha), width=rng.randint(10, 16))
                d.polygon([(tx, ty), (bx + px, by + py), (bx - px, by - py)], fill=(*acol, alpha))
            else:
                cx, cy = rng.randint(24, 40), rng.randint(24, 40)
                w_line = rng.randint(10, 16)
                dx = rng.choice([-1, 1]) * 40
                dy = rng.choice([-1, 1]) * 40
                d.line([(cx, cy + dy), (cx, cy), (cx + dx, cy)], fill=(*acol, alpha), width=w_line)
        img = _blend_rgba(img, np.array(ov, dtype=np.uint8))

    # Realistic scaled mouse cursor (12-26px arrow pointer or pointing hand) hovering on square
    cursor_prob = 0.36 if ch == '.' else 0.24
    if rng.random() < cursor_prob:
        ov = Image.new('RGBA', (64, 64), (0, 0, 0, 0))
        d = ImageDraw.Draw(ov)
        scale = rng.uniform(0.9, 1.85)
        cx, cy = rng.randint(0, 46), rng.randint(0, 42)
        if rng.random() < 0.72:
            base_poly = [(0, 0), (0, 14), (4, 11), (7, 16), (9, 15), (6, 10), (11, 10)]
            shadow = [(cx + int(round(px * scale)) + 1, cy + int(round(py * scale)) + 1) for px, py in base_poly]
            poly = [(cx + int(round(px * scale)), cy + int(round(py * scale))) for px, py in base_poly]
            d.polygon(shadow, fill=(0, 0, 0, 90))
            d.polygon(poly, fill=(252, 252, 252, 255), outline=(25, 25, 25, 255))
        else:
            rw = int(round(12 * scale))
            rh = int(round(10 * scale))
            d.rounded_rectangle([cx, cy + int(3 * scale), cx + rw, cy + int(3 * scale) + rh],
                                radius=3, fill=(252, 252, 252, 255), outline=(30, 30, 30, 255))
            d.rectangle([cx + int(3 * scale), cy, cx + int(6 * scale), cy + int(6 * scale)],
                        fill=(252, 252, 252, 255), outline=(30, 30, 30, 255))
        img = _blend_rgba(img, np.array(ov, dtype=np.uint8))

    return _finish_square(img, rng)


def _generate_chunk(task):
    png_root, cls_idx, count, seed = task
    assets, _ = load_piece_assets(png_root)
    rng = random.Random(seed)
    X = np.empty((count, 48, 48, 3), dtype=np.uint8)
    for i in range(count):
        X[i] = synthesize_square(cls_idx, assets, rng)
    y = np.full(count, cls_idx, dtype=np.int64)
    return X, y


def build_dataset_parallel(png_root: pathlib.Path, per_class: int, base_seed: int, workers: int = 8):
    tasks = [(png_root, c, per_class, base_seed + c * 99991) for c in range(len(CLASSES))]
    with concurrent.futures.ProcessPoolExecutor(max_workers=workers) as ex:
        results = list(ex.map(_generate_chunk, tasks))
    X = np.concatenate([r[0] for r in results], axis=0)
    y = np.concatenate([r[1] for r in results], axis=0)
    return X, y


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--piece-pngs', required=True, type=pathlib.Path)
    parser.add_argument('--output-onnx', required=True, type=pathlib.Path)
    parser.add_argument('--samples-per-class', type=int, default=4000)
    parser.add_argument('--val-per-class', type=int, default=400)
    parser.add_argument('--epochs', type=int, default=18)
    parser.add_argument('--batch-size', type=int, default=256)
    parser.add_argument('--seed', type=int, default=20261207)
    parser.add_argument('--preview', type=pathlib.Path, default=None)
    args = parser.parse_args()

    torch.manual_seed(args.seed)
    np.random.seed(args.seed)
    device = torch.device('mps' if torch.backends.mps.is_available() else 'cpu')
    assets, loaded_sets = load_piece_assets(args.piece_pngs)
    print(f'Loaded {len(loaded_sets)} valid piece sets: {loaded_sets}', flush=True)

    if args.preview:
        sheet = np.zeros((14 * 48, 6 * 48, 3), dtype=np.uint8)
        rng = random.Random(args.seed)
        for c in range(14):
            for j in range(6):
                sheet[c * 48:(c + 1) * 48, j * 48:(j + 1) * 48] = synthesize_square(c, assets, rng)
        args.preview.parent.mkdir(parents=True, exist_ok=True)
        Image.fromarray(sheet).save(args.preview)
        print(f'Saved preview grid to {args.preview}', flush=True)

    t0 = time.perf_counter()
    print(f'Synthesizing {args.samples_per_class * 14} train + {args.val_per_class * 14} val squares across 8 workers...', flush=True)
    X_train, y_train = build_dataset_parallel(args.piece_pngs, args.samples_per_class, args.seed)
    X_val, y_val = build_dataset_parallel(args.piece_pngs, args.val_per_class, args.seed + 5000000)
    print(f'Synthesized dataset in {time.perf_counter() - t0:.1f}s. Training on {device}...', flush=True)

    # Convert to NCHW uint8 tensors; normalize to float32 on device per batch
    X_tr_t = torch.from_numpy(X_train).permute(0, 3, 1, 2).contiguous()
    y_tr_t = torch.from_numpy(y_train)
    X_va_t = torch.from_numpy(X_val).permute(0, 3, 1, 2).contiguous()
    y_va_t = torch.from_numpy(y_val)

    model = SquareCNN(len(CLASSES)).to(device)
    optimizer = torch.optim.AdamW(model.parameters(), lr=2e-3, weight_decay=1e-4)
    scheduler = torch.optim.lr_scheduler.CosineAnnealingLR(optimizer, T_max=args.epochs)

    t_train = time.perf_counter()
    best_val_acc = 0.0
    best_state = None
    n_train = len(y_tr_t)
    n_val = len(y_va_t)

    for epoch in range(1, args.epochs + 1):
        model.train()
        perm = torch.randperm(n_train)
        total_loss = 0.0
        correct = 0
        for start in range(0, n_train, args.batch_size):
            idx = perm[start:start + args.batch_size]
            xb = X_tr_t[idx].to(device, dtype=torch.float32) * (1.0 / 255.0)
            yb = y_tr_t[idx].to(device)
            # Light on-device brightness/contrast jitter per batch
            if epoch <= args.epochs - 3:
                gain = 1.0 + (torch.rand((xb.size(0), 1, 1, 1), device=device) - 0.5) * 0.14
                bias = (torch.rand((xb.size(0), 1, 1, 1), device=device) - 0.5) * 0.06
                xb = torch.clamp(xb * gain + bias, 0.0, 1.0)
            optimizer.zero_grad(set_to_none=True)
            logits = model(xb)
            loss = F.cross_entropy(logits, yb)
            loss.backward()
            optimizer.step()
            total_loss += float(loss.item()) * len(yb)
            correct += int((logits.argmax(dim=1) == yb).sum().item())
        scheduler.step()

        model.eval()
        val_correct = 0
        with torch.no_grad():
            for start in range(0, n_val, 512):
                xb = X_va_t[start:start + 512].to(device, dtype=torch.float32) * (1.0 / 255.0)
                yb = y_va_t[start:start + 512].to(device)
                val_correct += int((model(xb).argmax(dim=1) == yb).sum().item())
        val_acc = val_correct / n_val
        if val_acc >= best_val_acc:
            best_val_acc = val_acc
            best_state = {k: v.detach().cpu().clone() for k, v in model.state_dict().items()}
        print(f'Epoch {epoch:2d}/{args.epochs} | train_loss={total_loss/n_train:.4f} train_acc={correct/n_train:.4f} | val_acc={val_acc:.4f} | elapsed={time.perf_counter()-t_train:.1f}s', flush=True)

    model.load_state_dict(best_state)
    model.to('cpu').eval()

    args.output_onnx.parent.mkdir(parents=True, exist_ok=True)
    dummy = torch.zeros((64, 3, 48, 48), dtype=torch.float32)
    torch.onnx.export(
        model,
        dummy,
        str(args.output_onnx),
        input_names=['squares'],
        output_names=['logits'],
        opset_version=13,
        do_constant_folding=True,
        dynamo=False,
    )

    cv2.setNumThreads(0)
    cv2.ocl.setUseOpenCL(False)
    net = cv2.dnn.readNetFromONNX(str(args.output_onnx))
    net.setPreferableBackend(cv2.dnn.DNN_BACKEND_OPENCV)
    net.setPreferableTarget(cv2.dnn.DNN_TARGET_CPU)
    test_np = np.random.default_rng(0).random((64, 3, 48, 48), dtype=np.float32)
    with torch.no_grad():
        pt_out = model(torch.from_numpy(test_np)).numpy()
    t0 = time.perf_counter()
    net.setInput(test_np)
    cv_out = net.forward()
    infer_ms = (time.perf_counter() - t0) * 1000
    max_diff = float(np.max(np.abs(pt_out - cv_out)))
    assert max_diff < 1e-3, f'ONNX/OpenCV mismatch: {max_diff}'

    sha256 = hashlib.sha256(args.output_onnx.read_bytes()).hexdigest()
    meta = {
        'schema': 'findinmedia.chess-onnx-model.v1',
        'classes': CLASSES,
        'piece_sets': loaded_sets,
        'input_shape': [64, 3, 48, 48],
        'sha256': sha256,
        'bytes': args.output_onnx.stat().st_size,
        'best_val_acc': round(best_val_acc, 5),
        'opencv_verify_max_diff': max_diff,
        'opencv_64sq_cpu_ms': round(infer_ms, 2),
        'training_source': f'synthetic open-licensed Lichess SVG piece sets ({len(loaded_sets)} sets); zero creator video pixels',
    }
    args.output_onnx.with_suffix('.json').write_text(json.dumps(meta, indent=2) + '\n')
    print(f'Exported {args.output_onnx} ({meta["bytes"]} bytes, sha256={sha256[:12]}...)')
    print(f'OpenCV DNN 64-square batch inference (1 thread CPU): {infer_ms:.2f} ms, max_diff={max_diff:.2e}')


if __name__ == '__main__':
    main()
