"""Original orthodox edge fixtures for the isolated rules prototype."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from scripts.chess_pilot.rules import parse_fen,legal_moves,placement,corroborate,InvalidPosition

START='rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1'

def perft(pos,depth):
    return 1 if depth==0 else sum(perft(p,depth-1) for _,p in legal_moves(pos))

class Rules(unittest.TestCase):
    def test_initial_move_tree(self):
        pos=parse_fen(START)
        self.assertEqual(len(list(legal_moves(pos))),20)
        self.assertEqual(perft(pos,2),400)
        self.assertEqual(perft(pos,3),8902)

    def test_literal_ep_and_unique_transition(self):
        moves=dict(legal_moves(parse_fen(START)))
        self.assertEqual(moves['e2e4'].ep,'e3')
        self.assertEqual(parse_fen(moves['e2e4'].fen()).ep,'e3')
        found=corroborate(START,placement(moves['e2e4'].board))
        self.assertEqual(found['move'],'e2e4');self.assertIn(' b KQkq e3 0 1',found['fen'])
        self.assertEqual(dict(legal_moves(moves['e2e4']))['g8f6'].fullmove,2)

    def test_castling_and_rook_rights(self):
        pos=parse_fen('r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1');moves=dict(legal_moves(pos))
        self.assertIn('e1g1',moves);self.assertIn('e1c1',moves)
        self.assertEqual(moves['e1g1'].castling,'kq');self.assertEqual(moves['a1a8'].castling,'Kk')
        self.assertEqual(moves['e1g1'].board[5],'R')

    def test_castling_through_check_forbidden(self):
        pos=parse_fen('4kr2/8/8/8/8/8/8/4K2R w K - 0 1')
        self.assertNotIn('e1g1',dict(legal_moves(pos)))

    def test_en_passant_pin(self):
        pos=parse_fen('4k3/8/8/4KPpr/8/8/8/8 w - g6 0 1')
        self.assertNotIn('f5g6',dict(legal_moves(pos)))
        safe=parse_fen('4k3/8/8/5Pp1/8/8/8/4K3 w - g6 0 1')
        self.assertEqual(dict(legal_moves(safe))['f5g6'].board[38],'.')

    def test_all_promotions(self):
        pos=parse_fen('4k3/P7/8/8/8/8/8/4K3 w - - 0 1')
        self.assertEqual({m for m,_ in legal_moves(pos) if m.startswith('a7a8')},{'a7a8q','a7a8r','a7a8b','a7a8n'})

    def test_reset_revisit_unknown_and_no_multipy_search(self):
        pos=parse_fen(START);after=dict(legal_moves(pos))['e2e4'];after2=dict(legal_moves(after))['e7e5']
        for reason in ('reset','frame_loss','correction_conflict','branch_jump'):
            self.assertIsNone(corroborate(START,placement(after.board),reason)['fen'])
        self.assertIsNone(corroborate(None,placement(after.board))['fen'])
        self.assertEqual(corroborate(START,placement(pos.board))['status'],'revisit')
        self.assertIsNone(corroborate(START,placement(after2.board))['fen'])

    def test_malformed_and_conflicting_anchors(self):
        bad=[START.replace(' w ',' x '),START.replace('KQkq','KK'),START.replace(' - 0 1',' e3 0 1'),
             '8/8/8/8/8/8/8/8 w - - 0 1','4k3/8/8/8/8/8/8/4K3 w K - 0 1',
             START.replace(' 0 1',' -1 1'),START.replace(' 0 1',' 0 0'),START.split()[0],
             '4k3/8/8/8/8/8/4k3/4K3 w - - 0 1']
        for value in bad:
            with self.subTest(value=value),self.assertRaises(InvalidPosition):parse_fen(value)
        with self.assertRaisesRegex(InvalidPosition,'unsupported_variant'):parse_fen(START,'chess960')

    def test_counter_overflow_abstains(self):
        anchor='4k3/8/8/8/8/8/8/4K3 b - - 0 2147483647'
        outcome=corroborate(anchor,'8/4k3/8/8/8/8/8/4K3')
        self.assertEqual(outcome['reason'],'counter_overflow')
        self.assertIsNone(outcome['fen'])

if __name__=='__main__':unittest.main()
