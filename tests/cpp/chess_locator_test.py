"""Original-artwork unit tests for automatic chessboard localization and orientation inference."""
import pathlib
import sys
import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from scripts.chess_pilot.locator import detect_boards, infer_orientation_from_grid
from scripts.chess_pilot.templates import render

START = 'rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR'


def test_detect_boards():
    # 1. Tight white-bottom board
    img1 = render(START, 384, 'white_bottom', (0, 0), None)
    b1 = detect_boards(img1)
    assert len(b1) == 1, b1
    assert abs(b1[0].x - 0) <= 2 and abs(b1[0].y - 0) <= 2 and abs(b1[0].size - 384) <= 4, b1[0]

    # 2. Offset black-bottom board on 1280x720 canvas with dark sidebar and highlighted empty/occupied squares
    img2 = render(START, 512, 'black_bottom', (112, 64), (1280, 720))
    # Paint dark UI chrome around board
    img2[:, 700:] = (38, 36, 33)
    # Paint two yellow last-move highlighted squares (one empty, one occupied)
    step = 512 // 8
    img2[64 + 3 * step:64 + 4 * step, 112 + 4 * step:112 + 5 * step] = (246, 246, 105)
    img2[64 + 4 * step:64 + 5 * step, 112 + 4 * step:112 + 5 * step] = (186, 202, 68)
    b2 = detect_boards(img2)
    assert len(b2) == 1, b2
    assert abs(b2[0].x - 112) <= 2 and abs(b2[0].y - 64) <= 2 and abs(b2[0].size - 512) <= 4, b2[0]

    # 3. Non-board frame returns empty list
    blank = np.full((720, 1280, 3), 36, dtype=np.uint8)
    blank[100:400, 100:500] = (180, 180, 180)
    assert detect_boards(blank) == []


def test_orientation():
    # Standard starting position: white at bottom (rows 6-7), black at top (rows 0-1)
    wb = list('rnbqkbnr' + 'pppppppp' + '.' * 32 + 'PPPPPPPP' + 'RNBQKBNR')
    bb = list('RNBQKBNR' + 'PPPPPPPP' + '.' * 32 + 'pppppppp' + 'rnbqkbnr')
    assert infer_orientation_from_grid(wb) == 'white_bottom'
    assert infer_orientation_from_grid(bb) == 'black_bottom'
    # Symmetric endgame on middle ranks -> ambiguous (None)
    amb = ['.'] * 64
    amb[3 * 8 + 3] = 'K'
    amb[4 * 8 + 4] = 'k'
    assert infer_orientation_from_grid(amb) is None


if __name__ == '__main__':
    test_detect_boards()
    test_orientation()
    print('chess_locator_test PASSED')
