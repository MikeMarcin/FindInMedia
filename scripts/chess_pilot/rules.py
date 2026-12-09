"""Original orthodox single-ply rules prototype; no engines, models or I/O.

Qualification scope is deliberately separate from the active C++ core. Hidden
fields require a complete explicit anchor; images and resets cannot supply one.
"""
from dataclasses import dataclass
import re

FILES = 'abcdefgh'
KING = ((1,0),(-1,0),(0,1),(0,-1),(1,1),(1,-1),(-1,1),(-1,-1))
KNIGHT = ((1,2),(2,1),(-1,2),(-2,1),(1,-2),(2,-1),(-1,-2),(-2,-1))

class InvalidPosition(ValueError):
    pass

def square(name):
    if not re.fullmatch('[a-h][1-8]',name): raise InvalidPosition('invalid_position')
    return FILES.index(name[0])+8*(int(name[1])-1)

def name(index):
    return FILES[index%8]+str(index//8+1)

def color(piece):
    return 'w' if piece.isupper() else 'b'

def placement(board):
    result=[]
    for rank in range(7,-1,-1):
        line=''; empty=0
        for file in range(8):
            p=board[rank*8+file]
            if p=='.': empty+=1
            else:
                if empty:line+=str(empty)
                empty=0;line+=p
        if empty:line+=str(empty)
        result.append(line)
    return '/'.join(result)

def parse_placement(value):
    if not isinstance(value,str) or len(value)>80: raise InvalidPosition('invalid_position')
    rows=value.split('/')
    if len(rows)!=8:raise InvalidPosition('invalid_position')
    board=['.']*64
    for rank,row in zip(range(7,-1,-1),rows):
        file=0
        for token in row:
            if token in '12345678':file+=int(token)
            elif token in 'pnbrqkPNBRQK' and file<8:
                board[8*rank+file]=token;file+=1
            else:raise InvalidPosition('invalid_position')
            if file>8:raise InvalidPosition('invalid_position')
        if file!=8:raise InvalidPosition('invalid_position')
    if placement(board)!=value:raise InvalidPosition('noncanonical_placement')
    return tuple(board)

def attacked(board,target,by):
    tx,ty=target%8,target//8
    for i,p in enumerate(board):
        if p=='.' or color(p)!=by:continue
        x,y=i%8,i//8;dx,dy=tx-x,ty-y;k=p.lower()
        if k=='p' and abs(dx)==1 and dy==(1 if by=='w' else -1):return True
        if k=='n' and (dx,dy) in KNIGHT:return True
        if k=='k' and (dx,dy) in KING:return True
        diagonal=abs(dx)==abs(dy) and dx!=0
        straight=(dx==0)!=(dy==0)
        if (k in 'bq' and diagonal) or (k in 'rq' and straight):
            sx=(dx>0)-(dx<0);sy=(dy>0)-(dy<0);cx,cy=x+sx,y+sy
            while (cx,cy)!=(tx,ty):
                if board[8*cy+cx]!='.':break
                cx+=sx;cy+=sy
            else:return True
    return False

@dataclass(frozen=True)
class Position:
    board:tuple
    turn:str
    castling:str
    ep:str
    halfmove:int
    fullmove:int

    def fen(self):
        return f'{placement(self.board)} {self.turn} {self.castling or "-"} {self.ep} {self.halfmove} {self.fullmove}'

def parse_fen(value,variant='orthodox'):
    if variant!='orthodox':raise InvalidPosition('unsupported_variant')
    if not isinstance(value,str) or len(value)>256:raise InvalidPosition('invalid_position')
    fields=value.split()
    if len(fields)!=6:raise InvalidPosition('insufficient_state')
    p,t,rights,ep,h,f=fields;board=parse_placement(p)
    if t not in ('w','b') or not re.fullmatch('(?:-|K?Q?k?q?)',rights) or rights=='':raise InvalidPosition('invalid_position')
    if not h.isascii() or not f.isascii() or not h.isdigit() or not f.isdigit():raise InvalidPosition('invalid_position')
    if not 0<=int(h)<2**31 or not 1<=int(f)<2**31:raise InvalidPosition('invalid_position')
    if board.count('K')!=1 or board.count('k')!=1:raise InvalidPosition('invalid_position')
    if any(board[i] in 'pP' for i in list(range(8))+list(range(56,64))):raise InvalidPosition('invalid_position')
    for side in ('w','b'):
        if sum(p!='.' and color(p)==side for p in board)>16 or board.count('P' if side=='w' else 'p')>8:raise InvalidPosition('invalid_position')
    requirements={'K':('e1','K','h1','R'),'Q':('e1','K','a1','R'),'k':('e8','k','h8','r'),'q':('e8','k','a8','r')}
    for right in rights.replace('-',''):
        a,ap,b,bp=requirements[right]
        if board[square(a)]!=ap or board[square(b)]!=bp:raise InvalidPosition('conflicting_castling')
    if ep!='-':
        i=square(ep)
        if ep[1]!=('6' if t=='w' else '3') or board[i]!='.':raise InvalidPosition('conflicting_ep')
        pawn=i-8 if t=='w' else i+8;origin=i+8 if t=='w' else i-8
        if board[pawn]!=('p' if t=='w' else 'P') or board[origin]!='.' or int(h)!=0:raise InvalidPosition('conflicting_ep')
    enemy='b' if t=='w' else 'w'
    if attacked(board,board.index('k' if enemy=='b' else 'K'),t):raise InvalidPosition('nonmoving_king_in_check')
    return Position(board,t,rights.replace('-',''),ep,int(h),int(f))

def pseudo_moves(pos):
    b=pos.board;side=pos.turn;enemy='b' if side=='w' else 'w'
    for origin,p in enumerate(b):
        if p=='.' or color(p)!=side:continue
        x,y=origin%8,origin//8;k=p.lower();targets=[]
        if k=='p':
            dy=1 if side=='w' else -1;end=origin+8*dy
            if 0<=end<64 and b[end]=='.':
                targets.append(end)
                if y==(1 if side=='w' else 6) and b[end+8*dy]=='.':targets.append(end+8*dy)
            for dx in (-1,1):
                if 0<=x+dx<8 and 0<=y+dy<8:
                    end=8*(y+dy)+x+dx
                    if (b[end]!='.' and color(b[end])==enemy and b[end].lower()!='k') or (pos.ep!='-' and end==square(pos.ep)):
                        targets.append(end)
        elif k in 'nk':
            for dx,dy in KNIGHT if k=='n' else KING:
                if 0<=x+dx<8 and 0<=y+dy<8:targets.append(8*(y+dy)+x+dx)
            if k=='k':
                for right,delta,clear in [('K' if side=='w' else 'k',2,[1,2]),('Q' if side=='w' else 'q',-2,[-1,-2,-3])]:
                    if right in pos.castling and all(b[origin+d]=='.' for d in clear) and not any(attacked(b,origin+d,enemy) for d in (0,delta//2,delta)):
                        targets.append(origin+delta)
        else:
            directions=KING if k=='q' else tuple(d for d in KING if (d[0]!=0 and d[1]!=0)==(k=='b'))
            for dx,dy in directions:
                cx,cy=x+dx,y+dy
                while 0<=cx<8 and 0<=cy<8:
                    end=cy*8+cx;targets.append(end)
                    if b[end]!='.':break
                    cx+=dx;cy+=dy
        for end in targets:
            if b[end]!='.' and (color(b[end])==side or b[end].lower()=='k'):continue
            promotions='qrbn' if k=='p' and end//8 in (0,7) else ['']
            for promotion in promotions:yield name(origin)+name(end)+promotion

def apply(pos,move):
    origin=square(move[:2]);end=square(move[2:4]);b=list(pos.board);p=b[origin];capture=b[end]!='.'
    b[origin]='.';b[end]=move[4:].upper() if p.isupper() and len(move)==5 else move[4:] if len(move)==5 else p
    if p.lower()=='p' and origin%8!=end%8 and not capture:
        b[end-8 if pos.turn=='w' else end+8]='.';capture=True
    if p.lower()=='k' and abs(end-origin)==2:
        rook_origin=origin+3 if end>origin else origin-4;rook_end=origin+1 if end>origin else origin-1
        b[rook_end]=b[rook_origin];b[rook_origin]='.'
    rights=pos.castling
    if p=='K':rights=rights.replace('K','').replace('Q','')
    if p=='k':rights=rights.replace('k','').replace('q','')
    for location,right in [(0,'Q'),(7,'K'),(56,'q'),(63,'k')]:
        if location in (origin,end):rights=rights.replace(right,'')
    ep=name((origin+end)//2) if p.lower()=='p' and abs(end-origin)==16 else '-'
    halfmove=0 if p.lower()=='p' or capture else pos.halfmove+1
    fullmove=pos.fullmove+(pos.turn=='b')
    if halfmove>=2**31 or fullmove>=2**31:raise InvalidPosition('counter_overflow')
    return Position(tuple(b),'b' if pos.turn=='w' else 'w',rights,ep,halfmove,fullmove)

def legal_moves(pos):
    enemy='b' if pos.turn=='w' else 'w';king='K' if pos.turn=='w' else 'k'
    for move in pseudo_moves(pos):
        next_pos=apply(pos,move)
        if not attacked(next_pos.board,next_pos.board.index(king),enemy):yield move,next_pos

def corroborate(anchor,observed_placement,discontinuity=None):
    parse_placement(observed_placement)
    if anchor is None or discontinuity:
        return {'status':'unknown_state','reason':discontinuity or 'missing_explicit_anchor','fen':None}
    pos=parse_fen(anchor)
    if placement(pos.board)==observed_placement:
        return {'status':'revisit','fen':None,'reason':'same placement does not establish unchanged hidden state'}
    try:matches=[(move,p) for move,p in legal_moves(pos) if placement(p.board)==observed_placement]
    except InvalidPosition as error:
        return {'status':'unknown_state','fen':None,'reason':str(error)}
    if len(matches)!=1:return {'status':'unknown_state','fen':None,'reason':'no unique compatible single legal ply'}
    move,p=matches[0]
    return {'status':'single_ply_corroborated','move':move,'fen':p.fen(),'basis':'explicit full anchor plus independently observed complete placement'}
