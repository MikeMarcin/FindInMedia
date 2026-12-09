"""Local OpenCV-DNN ONNX neural square recognizer adapter.

Implements the same bounded `.inspect(...)` contract as `adapter.Adapter` while
using a compact local ONNX CNN (trained strictly on open-licensed synthetic
SVG piece sets) plus optional automatic board localization and orientation
inference via `locator.py`.

Zero remote requests, zero PyTorch/ONNXRuntime dependency at inference time:
runs single-threaded CPU inference directly through OpenCV's built-in DNN module.
"""
import math
import numpy as np

from .adapter import Layout
from .locator import detect_boards, infer_orientation_from_grid, _ring_parity_stats
from .rules import placement as format_placement

CLASSES = ['.', 'P', 'N', 'B', 'R', 'Q', 'K', 'p', 'n', 'b', 'r', 'q', 'k', '?']
UNKNOWN_IDX = len(CLASSES) - 1


def _softmax(logits: np.ndarray) -> np.ndarray:
    shifted = logits - np.max(logits, axis=1, keepdims=True)
    exps = np.exp(shifted)
    return exps / np.sum(exps, axis=1, keepdims=True)


def _orthodox_board_plausible(canonical_squares: list[str]) -> bool:
    """Fast visual-only orthodox sanity check: exactly one king per side, no pawns on ranks 1/8."""
    wk = canonical_squares.count('K')
    bk = canonical_squares.count('k')
    if wk != 1 or bk != 1:
        return False
    # Canonical index: rank 0 (rank 1) is 0..7, rank 7 (rank 8) is 56..63
    for idx in (*range(0, 8), *range(56, 64)):
        if canonical_squares[idx] in ('P', 'p'):
            return False
    # At most 16 pieces per side (conservative orthodox cap)
    w_count = sum(1 for c in canonical_squares if c.isupper())
    b_count = sum(1 for c in canonical_squares if c.islower())
    return w_count <= 16 and b_count <= 16


class OnnxAdapter:
    def __init__(
        self,
        cv,
        model_path: str,
        model_id: str = 'square-cnn-v1',
        min_prob: float = 0.85,
        min_margin: float = 0.40,
        max_unknown_prob: float = 0.95,
        motion_threshold: float = 6.0,
        auto_locate: bool = False,
    ):
        if not 0.0 < min_prob <= 1.0 or not 0.0 <= min_margin <= 1.0:
            raise ValueError('invalid calibration')
        self.cv = cv
        self.model_path = str(model_path)
        self.model_id = str(model_id)
        self.min_prob = float(min_prob)
        self.min_margin = float(min_margin)
        self.max_unknown_prob = float(max_unknown_prob)
        self.motion_threshold = float(motion_threshold)
        self.auto_locate = bool(auto_locate)

        cv.setNumThreads(0)
        cv.ocl.setUseOpenCL(False)
        if cv.getNumThreads() != 1:
            raise RuntimeError('unsupported thread envelope')

        self.net = cv.dnn.readNetFromONNX(self.model_path)
        self.net.setPreferableBackend(cv.dnn.DNN_BACKEND_OPENCV)
        self.net.setPreferableTarget(cv.dnn.DNN_TARGET_CPU)

        # Cached dynamic board box, sticky orientation, and static-frame CNN skip cache
        self._last_box = None
        self._last_orientation = None
        self._last_gray = None
        self._last_static_payload = None
        self._static_reuse_streak = 0
        self._cnn_runs = 0
        self._cnn_skips = 0

    def _resolve_crop(self, image, layout):
        """Return (x, y, size) or None if no valid chessboard is present."""
        height, width = image.shape[:2]
        if not self.auto_locate:
            x, y, w, h = layout.crop
            if x < 0 or y < 0 or w != h or x + w > width or y + h > height or w < 256:
                return None
            return (x, y, w)

        # Fast path: check cached box (or layout hint) with lightweight border-ring parity check
        candidates = []
        if self._last_box is not None:
            candidates.append(self._last_box)
        x, y, w, h = layout.crop
        if w == h and w >= 256 and x >= 0 and y >= 0 and x + w <= width and y + h <= height:
            if (x, y, w) not in candidates:
                candidates.append((x, y, w))

        for bx, by, bs in candidates:
            stats = _ring_parity_stats(image, bx, by, bs)
            if stats is not None:
                agree, min_row, min_col, _ = stats
                if agree >= 0.78 and min_row >= 0.50 and min_col >= 0.50:
                    self._last_box = (bx, by, bs)
                    return self._last_box

        # Slow path: full automatic board search when scene changes or board first appears
        boards = detect_boards(image, min_size=256, max_boards=2)
        if not boards:
            return None
        chosen = boards[0]
        self._last_box = (chosen.x, chosen.y, chosen.size)
        return self._last_box

    def inspect(self, image, pts, time_base, layouts, selected_track=None, previous=None):
        def failure(kind):
            return {
                'status': kind,
                'source_pts': pts,
                'time_base': time_base,
                'placement': None,
                'auto_publish': False,
            }

        if (
            type(pts) is not int
            or pts < 0
            or pts > 2**63 - 1
            or not isinstance(time_base, (tuple, list))
            or len(time_base) != 2
            or any(type(v) is not int or v <= 0 or v > 2**31 - 1 for v in time_base)
        ):
            return failure('invalid_clock')
        if not isinstance(image, np.ndarray) or image.dtype != np.uint8 or image.ndim != 3 or image.shape[2] != 3:
            return failure('decoder_failure')
        height, width = image.shape[:2]
        if width > 3840 or height > 2160:
            return failure('budget_exceeded')
        if not isinstance(layouts, (tuple, list)):
            return failure('unsupported_layout')
        if not layouts or len(layouts) > 2:
            return failure('ambiguous_track_selection' if len(layouts) > 2 else 'no_board')
        if any(not isinstance(v, Layout) for v in layouts):
            return failure('unsupported_layout')
        if selected_track is None and len(layouts) > 1:
            return failure('ambiguous_track_selection')
        found = [v for v in layouts if selected_track is None or v.track == selected_track]
        if len(found) != 1:
            return failure('ambiguous_track_selection')
        layout = found[0]
        if not layout.version or not layout.track or layout.perspective:
            return failure('unsupported_layout')
        if layout.orientation not in (None, 'auto', 'white_bottom', 'black_bottom'):
            return failure('ambiguous_orientation')

        box = self._resolve_crop(image, layout)
        if box is None:
            self._last_gray = None
            self._last_static_payload = None
            self._static_reuse_streak = 0
            return failure('no_board')
        x, y, size = box
        roi = image[y:y + size, x:x + size]

        # Verify actual chessboard parity on the cropped ROI so intro/webcam/sponsor frames
        # cleanly return 'no_board' instead of hallucinating pieces.
        stats = _ring_parity_stats(image, x, y, size)
        if stats is None or stats[0] < 0.72 or stats[1] < 0.50 or stats[2] < 0.50:
            self._last_gray = None
            self._last_static_payload = None
            self._static_reuse_streak = 0
            return failure('no_board')
        parity_agree, _, _, grid_contrast = stats

        motion = False
        if previous is not None:
            if not isinstance(previous, np.ndarray) or previous.dtype != np.uint8:
                return failure('decoder_failure')
            if previous.shape == roi.shape:
                motion = float(np.mean(np.abs(roi.astype(np.int16) - previous.astype(np.int16)))) > self.motion_threshold
            elif not self.auto_locate:
                return failure('moving_layout')

        # Static-board per-square change gate: skip 64-square ONNX CNN when every
        # individual square on the 8x8 board is visually unchanged (< 2.5/255 MAD).
        thumb = self.cv.resize(roi, (64, 64), interpolation=self.cv.INTER_AREA)
        gray64 = self.cv.cvtColor(thumb, self.cv.COLOR_RGB2GRAY)
        if (
            (not motion)
            and self._last_static_payload is not None
            and self._last_gray is not None
            and self._last_static_payload['box'] == box
            and self._static_reuse_streak < 20
        ):
            diff = np.abs(gray64.astype(np.int16) - self._last_gray.astype(np.int16))
            max_sq_mad = float(diff.reshape(8, 8, 8, 8).mean(axis=(1, 3)).max())
            if max_sq_mad < 2.5:
                self._static_reuse_streak += 1
                self._cnn_skips += 1
                cached = self._last_static_payload
                return {
                    'status': cached['status'],
                    'source_pts': pts,
                    'time_base': time_base,
                    'resolution': [width, height],
                    'layout_version': layout.version,
                    'board_track': layout.track,
                    'crop': [x, y, size, size],
                    'orientation': cached['orientation'],
                    'orientation_candidates': cached['orientation_candidates'],
                    'squares': cached['squares'],
                    'placement': cached['placement'],
                    'board_confidence': None,
                    'quality': {
                        'animation': False,
                        'overlay': cached['any_overlay'],
                        'occlusion': cached['any_occlusion'],
                        'grid_contrast': round(grid_contrast, 3),
                        'parity_agreement': round(parity_agree, 4),
                    },
                    'score_semantics': '1 minus local SquareCNN softmax probability (synthetic open-SVG model)',
                    'calibration': {
                        'model_id': self.model_id,
                        'min_prob': self.min_prob,
                        'min_margin': self.min_margin,
                        'max_unknown_prob': self.max_unknown_prob,
                        'auto_locate': self.auto_locate,
                    },
                    'auto_publish': False,
                    'hidden_state': dict.fromkeys(['side_to_move', 'castling', 'en_passant', 'halfmove_clock', 'fullmove_number']),
                }

        self._cnn_runs += 1
        self._static_reuse_streak = 0

        # Build (64, 3, 48, 48) float32 batch in one pass
        batch = np.empty((64, 3, 48, 48), dtype=np.float32)
        overlay_flags = [False] * 64
        for row in range(8):
            y0 = round(row * size / 8)
            y1 = round((row + 1) * size / 8)
            for col in range(8):
                x0 = round(col * size / 8)
                x1 = round((col + 1) * size / 8)
                patch = roi[y0:y1, x0:x1]
                sample = self.cv.resize(patch, (48, 48), interpolation=self.cv.INTER_AREA)
                chroma = np.max(sample, axis=2).astype(np.int16) - np.min(sample, axis=2)
                overlay_flags[row * 8 + col] = bool(float(np.mean(chroma > 90)) > 0.015)
                batch[row * 8 + col] = np.transpose(sample, (2, 0, 1)) * (1.0 / 255.0)

        self.net.setInput(batch)
        logits = self.net.forward().astype(np.float64)
        # Separate 13-class chess probability (used for sharp piece-vs-empty discrimination
        # and margin gating) from the 14th synthetic '?' occlusion detector.
        probs14 = _softmax(logits)
        probs13 = _softmax(logits[:, :UNKNOWN_IDX])

        # First pass: resolve each display square
        display_resolved = [None] * 64
        square_meta = []
        any_occlusion = False
        any_overlay = False
        for i in range(64):
            p13 = probs13[i]
            order = np.argsort(p13)[::-1]
            top_i, second_i = int(order[0]), int(order[1])
            p_top, p_second = float(p13[top_i]), float(p13[second_i])
            p_unk = float(probs14[i, UNKNOWN_IDX])
            top_ch = CLASSES[top_i]
            second_ch = CLASSES[second_i]

            is_occluded = p_unk > self.max_unknown_prob
            any_occlusion |= is_occluded
            any_overlay |= overlay_flags[i]

            known = (
                (not motion)
                and (not is_occluded)
                and math.isfinite(p_top)
                and p_top >= self.min_prob
                and (p_top - p_second) >= self.min_margin
            )
            if known:
                display_resolved[i] = top_ch
            # Report distance-like score (1 - p) for compatibility with candidate score fields,
            # while clearly labeling score_semantics as softmax probability complement.
            cands = [
                {'piece': top_ch, 'raw_distance': round(1.0 - p_top, 6)},
                {'piece': second_ch, 'raw_distance': round(1.0 - p_second, 6)},
                {'piece': 'unknown', 'raw_distance': None},
            ]
            reasons = []
            if p_top < self.min_prob:
                reasons.append('low_confidence')
            if p_top - p_second < self.min_margin:
                reasons.append('margin')
            if is_occluded:
                reasons.append('occlusion')
            if motion:
                reasons.append('motion')
            square_meta.append((known, top_ch, cands, reasons, is_occluded))

        # Resolve orientation (fixed from layout or automatically inferred from pieces)
        orientation = layout.orientation
        if orientation in (None, 'auto'):
            inferred = infer_orientation_from_grid(display_resolved)
            if inferred is not None:
                orientation = inferred
                self._last_orientation = inferred
            else:
                orientation = self._last_orientation

        resolved_canonical = ['.'] * 64
        complete = (orientation in ('white_bottom', 'black_bottom')) and (not motion)
        squares_out = []
        for i in range(64):
            row, col = divmod(i, 8)
            known, top_ch, cands, reasons, is_occluded = square_meta[i]
            index = (7 - row) * 8 + col if orientation != 'black_bottom' else row * 8 + (7 - col)
            canonical_name = ('abcdefgh'[index % 8] + str(index // 8 + 1)) if orientation else None
            squares_out.append({
                'canonical_square': canonical_name,
                'display_square': [row, col],
                'candidates': cands,
                'resolved': top_ch if known else None,
                'overlay': overlay_flags[i],
                'occlusion': is_occluded,
                'rejection_reasons': reasons,
            })
            complete &= known
            if known and orientation:
                resolved_canonical[index] = top_ch

        placement_str = None
        if complete:
            if _orthodox_board_plausible(resolved_canonical):
                placement_str = format_placement(resolved_canonical)
            else:
                complete = False

        status = (
            'board'
            if complete
            else ('ambiguous_orientation' if orientation is None else ('animation' if motion else 'ambiguous'))
        )
        ori_cands = [orientation] if orientation else ['white_bottom', 'black_bottom']
        if not motion:
            self._last_gray = gray64
            self._last_static_payload = {
                'box': box,
                'status': status,
                'orientation': orientation,
                'orientation_candidates': ori_cands,
                'squares': squares_out,
                'placement': placement_str,
                'any_overlay': any_overlay,
                'any_occlusion': any_occlusion,
            }
        else:
            self._last_gray = None
            self._last_static_payload = None
        return {
            'status': status,
            'source_pts': pts,
            'time_base': time_base,
            'resolution': [width, height],
            'layout_version': layout.version,
            'board_track': layout.track,
            'crop': [x, y, size, size],
            'orientation': orientation,
            'orientation_candidates': ori_cands,
            'squares': squares_out,
            'placement': placement_str,
            'board_confidence': None,
            'quality': {
                'animation': motion,
                'overlay': any_overlay,
                'occlusion': any_occlusion,
                'grid_contrast': round(grid_contrast, 3),
                'parity_agreement': round(parity_agree, 4),
            },
            'score_semantics': '1 minus local SquareCNN softmax probability (synthetic open-SVG model)',
            'calibration': {
                'model_id': self.model_id,
                'min_prob': self.min_prob,
                'min_margin': self.min_margin,
                'max_unknown_prob': self.max_unknown_prob,
                'auto_locate': self.auto_locate,
            },
            'auto_publish': False,
            'hidden_state': dict.fromkeys(['side_to_move', 'castling', 'en_passant', 'halfmove_clock', 'fullmove_number']),
        }
