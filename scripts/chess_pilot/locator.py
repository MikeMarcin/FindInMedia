"""Automatic digital chessboard rectangle and orientation detector.

Pure OpenCV + NumPy detector that locates axis-aligned square chessboards in
video frames using periodic internal grid gradients, integer-square shift
alignment, and strict per-row/per-column 8x8 border-ring checkerboard parity
verification. Designed for digital chess boards (Chess.com, Lichess, ChessBase,
OBS scenes) with overlays, arrows, highlights, and sidebars.
"""
from dataclasses import dataclass
import numpy as np


@dataclass(frozen=True)
class DetectedBoard:
    x: int
    y: int
    size: int
    score: float
    contrast: float
    parity_agreement: float
    grid_ratio: float


def _local_peaks(profile, min_distance=16, top_k=40):
    n = len(profile)
    if n < 3:
        return []
    smoothed = 0.25 * profile[:-2] + 0.5 * profile[1:-1] + 0.25 * profile[2:]
    is_peak = (smoothed[1:-1] >= smoothed[:-2]) & (smoothed[1:-1] >= smoothed[2:])
    idxs = np.nonzero(is_peak)[0] + 2
    if len(idxs) == 0:
        return []
    order = idxs[np.argsort(profile[idxs])[::-1]]
    chosen = []
    for idx in order:
        if all(abs(int(idx) - c) >= min_distance for c in chosen):
            chosen.append(int(idx))
            if len(chosen) >= top_k:
                break
    return sorted(chosen)


def _comb_best(profile, step, n_lines=7):
    """Slide a 7-line interior comb (positions x0 + k*step, k=1..7) over 1D profile."""
    length = len(profile)
    size = int(round(8.0 * step))
    max_start = length - size
    if max_start < 0:
        return -1, 0.0
    offsets = np.round(np.arange(1, n_lines + 1) * step).astype(np.int32)
    starts = np.arange(0, max_start + 1, dtype=np.int32)
    idx = starts[:, None] + offsets[None, :]
    vals = profile[idx]
    vals = np.maximum(vals, profile[np.clip(idx - 1, 0, length - 1)])
    vals = np.maximum(vals, profile[np.clip(idx + 1, 0, length - 1)])
    scores = np.sort(vals, axis=1)[:, 1:].mean(axis=1)
    best_i = int(np.argmax(scores))
    return int(starts[best_i]), float(scores[best_i])


def _ring_parity_stats(rgb, x, y, size):
    """Fast vectorized 8x8 inset border-ring checkerboard parity check."""
    h, w = rgb.shape[:2]
    if x < 0 or y < 0 or size < 256 or x + size > w or y + size > h:
        return None
    roi = rgb[y:y + size, x:x + size]
    step = size / 8.0
    pad_lo = max(2, int(round(step * 0.07)))
    pad_hi = max(pad_lo + 2, int(round(step * 0.16)))

    ring_colors = np.empty((8, 8, 3), dtype=np.float32)
    for r in range(8):
        y0 = int(round(r * step))
        y1 = int(round((r + 1) * step))
        for c in range(8):
            x0 = int(round(c * step))
            x1 = int(round((c + 1) * step))
            sq = roi[y0:y1, x0:x1]
            sh, sw = sq.shape[:2]
            if sh <= 2 * pad_hi or sw <= 2 * pad_hi:
                ring_colors[r, c] = np.median(sq.reshape(-1, 3), axis=0)
            else:
                # Sample thin horizontal + vertical border strips (pieces sit in the center)
                top = sq[pad_lo:pad_hi, pad_lo:sw - pad_lo].reshape(-1, 3)
                bot = sq[sh - pad_hi:sh - pad_lo, pad_lo:sw - pad_lo].reshape(-1, 3)
                ring = np.concatenate([top, bot], axis=0)
                ring_colors[r, c] = np.median(ring, axis=0)

    parity = (np.indices((8, 8)).sum(axis=0) % 2)
    c0 = ring_colors[parity == 0]
    c1 = ring_colors[parity == 1]
    m0 = np.median(c0, axis=0)
    m1 = np.median(c1, axis=0)
    contrast = float(np.linalg.norm(m0 - m1))
    if contrast < 18.0:
        return None

    tol = max(18.0, contrast * 0.35)
    expected = np.where(parity[:, :, None] == 0, m0[None, None, :], m1[None, None, :])
    dists = np.linalg.norm(ring_colors - expected, axis=2)
    matches = dists <= tol

    agree_total = float(matches.mean())
    min_row = float(matches.mean(axis=1).min())
    min_col = float(matches.mean(axis=0).min())
    return agree_total, min_row, min_col, contrast


def _evaluate_candidate(rgb, gx, gy, x, y, size):
    """Verify strict 8x8 checkerboard parity across ALL rows & columns plus interior grid ratio."""
    stats = _ring_parity_stats(rgb, x, y, size)
    if stats is None:
        return None
    parity_agreement, min_row, min_col, contrast = stats

    # Strict per-row and per-column check eliminates off-by-1-square shifts where
    # an entire outer column or row lies outside the board (0/8 matches).
    if parity_agreement < 0.78 or min_row < 0.50 or min_col < 0.50:
        return None

    step = size / 8.0
    v_pos = [x + int(round(k * step)) for k in range(1, 8)]
    h_pos = [y + int(round(k * step)) for k in range(1, 8)]
    v_mid = [x + int(round((k + 0.5) * step)) for k in range(8)]
    h_mid = [y + int(round((k + 0.5) * step)) for k in range(8)]

    def band_mean_v(positions):
        vals = []
        for px in positions:
            lo = max(0, px - 2)
            hi = min(gx.shape[1], px + 2)
            if hi > lo:
                vals.append(float(gx[y:y + size, lo:hi].max(axis=1).mean()))
        return float(np.mean(vals)) if vals else 0.0

    def band_mean_h(positions):
        vals = []
        for py in positions:
            lo = max(0, py - 2)
            hi = min(gy.shape[0], py + 2)
            if hi > lo:
                vals.append(float(gy[lo:hi, x:x + size].max(axis=0).mean()))
        return float(np.mean(vals)) if vals else 0.0

    on_grid = 0.5 * (band_mean_v(v_pos) + band_mean_h(h_pos))
    off_grid = 0.5 * (band_mean_v(v_mid) + band_mean_h(h_mid)) + 1.0
    grid_ratio = on_grid / off_grid
    if on_grid < 4.5 or grid_ratio < 1.15:
        return None

    # Heavily reward high full-board parity agreement & strong min row/col agreement
    score = (parity_agreement ** 2) * (0.5 + 0.5 * min(min_row, min_col)) * min(grid_ratio, 4.0) * min(contrast / 40.0, 2.5) * (on_grid / 10.0)
    return DetectedBoard(x=x, y=y, size=size, score=score, contrast=contrast,
                         parity_agreement=parity_agreement, grid_ratio=grid_ratio)


def _snap_integer_squares(rgb, x, y, size):
    """Test +-2 integer-square shifts so outer board edges never pull the comb off by 1 file/rank."""
    step = size / 8.0
    best = (x, y)
    best_key = (-1.0, -1.0)
    for kx in (-2, -1, 0, 1, 2):
        cx = int(round(x + kx * step))
        for ky in (-2, -1, 0, 1, 2):
            cy = int(round(y + ky * step))
            stats = _ring_parity_stats(rgb, cx, cy, size)
            if stats is None:
                continue
            agree, min_row, min_col, contrast = stats
            # Prioritize having ALL 8 rows and ALL 8 columns valid, then total agreement
            key = (min(min_row, min_col) >= 0.50, round(agree, 4), min(min_row, min_col), contrast)
            if key > best_key:
                best_key = key
                best = (cx, cy)
    return best[0], best[1]


def _refine_box_fast(gx, gy, x, y, size, width, height):
    """Fast separable 1px grid-line alignment around an already square-aligned board box."""
    def exact_line_score(cx, cy, cs):
        if cx < 0 or cy < 0 or cs < 256 or cx + cs > width or cy + cs > height:
            return -1.0
        step = cs / 8.0
        v_idx = [min(gx.shape[1] - 1, max(0, cx + int(round(k * step)) - 1)) for k in range(1, 8)]
        h_idx = [min(gy.shape[0] - 1, max(0, cy + int(round(k * step)) - 1)) for k in range(1, 8)]
        vs = sum(float(np.maximum(gx[cy:cy + cs, i], gx[cy:cy + cs, min(gx.shape[1] - 1, i + 1)]).mean()) for i in v_idx)
        hs = sum(float(np.maximum(gy[i, cx:cx + cs], gy[min(gy.shape[0] - 1, i + 1), cx:cx + cs]).mean()) for i in h_idx)
        return (vs + hs) / 14.0

    bx, by, bs = x, y, size
    bval = exact_line_score(bx, by, bs)
    for _ in range(2):
        # Refine x
        for dx in range(-4, 5):
            v = exact_line_score(bx + dx, by, bs)
            if v > bval:
                bval, bx = v, bx + dx
        # Refine y
        for dy in range(-4, 5):
            v = exact_line_score(bx, by + dy, bs)
            if v > bval:
                bval, by = v, by + dy
        # Refine size (adjusting center slightly for odd/even step changes)
        for ds in range(-8, 9):
            cs = bs + ds
            for shift in (0, -ds // 2):
                v = exact_line_score(bx + shift, by + shift, cs)
                if v > bval:
                    bval, bx, by, bs = v, bx + shift, by + shift, cs
    return bx, by, bs


def detect_boards(rgb, min_size=256, max_boards=2):
    """Detect up to `max_boards` non-overlapping square chessboards in an RGB uint8 frame.

    Returns a list of `DetectedBoard` sorted by descending score (empty if no board found).
    """
    if not isinstance(rgb, np.ndarray) or rgb.ndim != 3 or rgb.shape[2] != 3:
        return []
    height, width = rgb.shape[:2]
    max_size = min(width, height)
    if max_size < min_size:
        return []

    f = rgb.astype(np.int16)
    gx = np.minimum(np.max(np.abs(f[:, 1:, :] - f[:, :-1, :]), axis=2), 45).astype(np.float32)
    gy = np.minimum(np.max(np.abs(f[1:, :, :] - f[:-1, :, :]), axis=2), 45).astype(np.float32)

    col_profiles = [gx.mean(axis=0)]
    row_profiles = [gy.mean(axis=1)]
    if height >= 480:
        col_profiles.append(gx[:height * 2 // 3, :].mean(axis=0))
        col_profiles.append(gx[height // 3:, :].mean(axis=0))
    if width >= 640:
        row_profiles.append(gy[:, :width * 2 // 3].mean(axis=1))
        row_profiles.append(gy[:, width // 3:].mean(axis=1))

    candidate_steps = set()
    for prof in col_profiles + row_profiles:
        peaks = _local_peaks(prof, min_distance=24, top_k=32)
        for i in range(len(peaks)):
            for j in range(i + 1, len(peaks)):
                dist = peaks[j] - peaks[i]
                for k in range(1, 8):
                    step = dist / k
                    if min_size / 8.0 <= step <= max_size / 8.0:
                        candidate_steps.add(round(step * 2.0) / 2.0)

    for s in range(min_size, max_size + 1, 16):
        candidate_steps.add(round((s / 8.0) * 2.0) / 2.0)

    raw_proposals = []
    for step in sorted(candidate_steps):
        size = int(round(8.0 * step))
        if size < min_size or size > max_size:
            continue
        best_x, best_xs = -1, -1.0
        for cp in col_profiles:
            cx, cs = _comb_best(cp, step)
            if cs > best_xs:
                best_x, best_xs = cx, cs
        best_y, best_ys = -1, -1.0
        for rp in row_profiles:
            cy, cs = _comb_best(rp, step)
            if cs > best_ys:
                best_y, best_ys = cy, cs
        if best_x >= 0 and best_y >= 0 and best_xs >= 2.5 and best_ys >= 2.5:
            raw_proposals.append((best_xs + best_ys, best_x, best_y, size))

    raw_proposals.sort(key=lambda item: item[0], reverse=True)

    unique_proposals = []
    for _, x, y, size in raw_proposals:
        if all(abs(x - ux) > 20 or abs(y - uy) > 20 or abs(size - us) > 20
               for ux, uy, us in unique_proposals):
            unique_proposals.append((x, y, size))
            if len(unique_proposals) >= 10:
                break

    verified = []
    seen_snapped = set()
    for x, y, size in unique_proposals:
        sx, sy = _snap_integer_squares(rgb, x, y, size)
        bucket = (sx // 16, sy // 16, size // 16)
        if bucket in seen_snapped:
            continue
        seen_snapped.add(bucket)
        rx, ry, rs = _refine_box_fast(gx, gy, sx, sy, size, width, height)
        board = _evaluate_candidate(rgb, gx, gy, rx, ry, rs)
        if board is not None:
            verified.append(board)

    verified.sort(key=lambda b: b.score, reverse=True)

    selected = []
    for b in verified:
        overlaps = False
        for s in selected:
            ix0 = max(b.x, s.x)
            iy0 = max(b.y, s.y)
            ix1 = min(b.x + b.size, s.x + s.size)
            iy1 = min(b.y + b.size, s.y + s.size)
            if ix1 > ix0 and iy1 > iy0:
                inter = (ix1 - ix0) * (iy1 - iy0)
                smaller = min(b.size * b.size, s.size * s.size)
                if inter / smaller > 0.25:
                    overlaps = True
                    break
        if not overlaps:
            selected.append(b)
            if len(selected) >= max_boards:
                break
    return selected


def infer_orientation_from_grid(grid_8x8):
    """Infer 'white_bottom' or 'black_bottom' (or None if ambiguous) from an 8x8 display grid.

    `grid_8x8` is a list of 64 piece chars in display order (row 0 = top, row 7 = bottom),
    where uppercase = White ('PNBRQK'), lowercase = Black ('pnbrqk'), '.' = empty, None/'?' = unknown.
    """
    white_rows = []
    black_rows = []
    white_king_row = None
    black_king_row = None
    for idx, ch in enumerate(grid_8x8):
        if not ch or ch in ('.', '?'):
            continue
        r = idx // 8
        if ch.isupper():
            white_rows.append(r)
            if ch == 'K':
                white_king_row = r
        elif ch.islower():
            black_rows.append(r)
            if ch == 'k':
                black_king_row = r

    if not white_rows or not black_rows:
        return None

    diff = float(np.mean(white_rows)) - float(np.mean(black_rows))
    if diff >= 1.5:
        return 'white_bottom'
    if diff <= -1.5:
        return 'black_bottom'

    if white_king_row is not None and black_king_row is not None:
        kdiff = white_king_row - black_king_row
        if kdiff >= 4:
            return 'white_bottom'
        if kdiff <= -4:
            return 'black_bottom'

    return None
