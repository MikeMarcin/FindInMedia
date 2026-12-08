"""Original geometric chess fixture artwork, drawn without fonts/source crops.

These simplified symbols are authored for FindInMedia qualification. They are
not claimed to reproduce or license any creator, Chess.com or Lichess piece set.
"""
from PIL import Image, ImageDraw
import numpy as np
from .rules import parse_placement

LIGHT=(238,218,181)
DARK=(177,137,101)
CLASSES='.pnbrqkPNBRQK'

def tile(piece,background,size=48):
    image=Image.new('RGB',(96,96),background);d=ImageDraw.Draw(image)
    if piece!='.':
        fill=(245,245,245) if piece.isupper() else (36,36,36)
        edge=(30,30,30) if piece.isupper() else (220,220,220)
        def polygon(points):d.polygon(points,fill=fill,outline=edge,width=3)
        kind=piece.lower()
        polygon([(23,76),(73,76),(69,85),(27,85)])
        if kind=='p':
            d.ellipse((34,17,62,45),fill=fill,outline=edge,width=3)
            polygon([(39,43),(57,43),(65,73),(31,73)])
        elif kind=='n':
            polygon([(30,73),(66,73),(62,50),(69,34),(53,14),(31,28),(23,46),(43,44),(44,58)])
            d.ellipse((42,29,47,34),fill=edge)
        elif kind=='b':
            polygon([(48,12),(65,34),(52,49),(64,73),(32,73),(43,49),(31,34)])
            d.line((46,23,54,36),fill=edge,width=4)
        elif kind=='r':
            polygon([(26,16),(38,16),(38,27),(44,27),(44,16),(53,16),(53,27),(59,27),(59,16),(71,16),(68,39),(60,45),(64,73),(32,73),(36,45),(28,39)])
        elif kind=='q':
            polygon([(25,24),(39,39),(48,18),(57,39),(71,24),(62,68),(34,68)])
            for x,y in [(24,20),(48,13),(72,20)]:d.ellipse((x-5,y-5,x+5,y+5),fill=fill,outline=edge,width=2)
        else:
            polygon([(34,42),(62,42),(66,73),(30,73)])
            d.rectangle((42,15,54,42),fill=fill,outline=edge,width=3)
            d.rectangle((31,23,65,34),fill=fill,outline=edge,width=3)
    return np.asarray(image.resize((size,size),Image.Resampling.LANCZOS))

def bank():
    return {(tone,piece):tile(piece,LIGHT if tone==0 else DARK) for tone in (0,1) for piece in CLASSES}

def render(value,size=384,orientation='white_bottom',offset=(0,0),canvas=None):
    if size%8:raise ValueError('fixture size must have integral squares')
    board=parse_placement(value);step=size//8
    width,height=canvas or (size+offset[0],size+offset[1]);image=np.zeros((height,width,3),np.uint8)+80
    for row in range(8):
        for col in range(8):
            index=(7-row)*8+col if orientation=='white_bottom' else row*8+(7-col)
            patch=tile(board[index],LIGHT if (row+col)%2==0 else DARK,step)
            x,y=offset[0]+col*step,offset[1]+row*step;image[y:y+step,x:x+step]=patch
    return image
