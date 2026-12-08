"""Bounded manual-grid OpenCV template qualification prototype.

No publisher, decoder, caption database or rules propagation is composed here.
The caller supplies authorized pixels, original PTS/time base and layout data.
"""
from dataclasses import dataclass
import math
import numpy as np
from .templates import bank
from .rules import placement

@dataclass(frozen=True)
class Layout:
    version:str
    track:str
    crop:tuple
    orientation:str|None
    perspective:bool=False
    coordinate_label_regions:tuple=()

class Adapter:
    def __init__(self,cv,threshold=0.02,margin=0.002,template_bank=None,bank_id='original-v1',template_support=None,support_id=None):
        if not 0<=threshold<=1 or not 0<=margin<=1:raise ValueError('invalid calibration')
        self.cv=cv;self.threshold=threshold;self.margin=margin
        cv.setNumThreads(0);cv.ocl.setUseOpenCL(False)
        if cv.getNumThreads()!=1:raise RuntimeError('unsupported thread envelope')
        supplied=bank() if template_bank is None else template_bank
        if not isinstance(supplied,dict) or not supplied or len(supplied)>26:raise ValueError('invalid template bank')
        for key,value in supplied.items():
            if not isinstance(key,tuple) or len(key)!=2 or type(key[0]) is not int or key[0] not in (0,1) or not isinstance(key[1],str) or len(key[1])!=1 or key[1] not in '.pnbrqkPNBRQK':raise ValueError('invalid template class')
            if not isinstance(value,np.ndarray) or value.dtype!=np.uint8 or value.shape!=(48,48,3):raise ValueError('invalid template pixels')
        if {key[1] for key in supplied}!=set('.pnbrqkPNBRQK') or any((tone,'.') not in supplied for tone in (0,1)):raise ValueError('missing template classes')
        if not isinstance(bank_id,str) or not bank_id or len(bank_id)>128:raise ValueError('invalid template bank identity')
        self.bank_id=bank_id if template_bank is None or bank_id!='original-v1' else 'supplied-unqualified'
        if template_support is not None:
            if not isinstance(template_support,dict) or set(template_support)!=set(supplied):raise ValueError('incomplete template support')
            if not isinstance(support_id,str) or not support_id or len(support_id)>128:raise ValueError('invalid support identity')
            for key,value in template_support.items():
                if not isinstance(value,np.ndarray) or value.dtype!=np.bool_ or value.shape!=(48,48):raise ValueError('invalid template support')
                if key[1]=='.' and np.any(value):raise ValueError('empty template has foreground support')
                if key[1]!='.' and not 0.05<=float(np.mean(value))<=0.85:raise ValueError('invalid glyph support area')
        elif support_id is not None:raise ValueError('support identity without support')
        self.support_id=support_id
        self.template_pixels={key:value.copy() for key,value in supplied.items()}
        self.templates={key:cv.cvtColor(value,cv.COLOR_RGB2GRAY) for key,value in self.template_pixels.items()}
        self.border=np.ones((48,48),dtype=bool);self.border[2:-2,2:-2]=False
        self.inset_border=np.zeros((48,48),dtype=bool);self.inset_border[3:-3,3:-3]=True;self.inset_border[7:-7,7:-7]=False
        self.interior=np.zeros((48,48),dtype=bool);self.interior[3:-3,3:-3]=True
        self.backgrounds={}
        for key,pixels in self.template_pixels.items():
            if template_support is not None:
                # Explicit source-qualified spatial support protects the glyph,
                # antialias fringe and any visible coordinate lettering. RGB
                # equality never reclassifies these protected pixels.
                self.backgrounds[key]=~template_support[key].copy()
                continue
            color=self._border_color(pixels)
            if color is None:continue
            mask=np.all(pixels==color,axis=2)
            if float(np.mean(mask))>=0.5:self.backgrounds[key]=mask
        self.foregrounds={}
        for key,mask in self.backgrounds.items():
            pixels=self.template_pixels[key]
            if not np.any(mask):continue
            background=np.median(pixels[mask],axis=0)
            # The protected antialias fringe is compared in the full-square
            # distance. Only directly supported, neutral glyph cores establish
            # a colored foreground conflict; a tint naturally changes mixtures
            # at the glyph/background boundary.
            contrast=np.max(np.abs(pixels.astype(float)-background),axis=2)>32
            neutral=np.ptp(pixels.astype(np.int16),axis=2)<=20
            core=(~mask & contrast & neutral & self.interior).astype(np.uint8)
            self.foregrounds[key]=cv.erode(core,np.ones((3,3),np.uint8)).astype(bool)

    def _border_color(self,pixels):
        values=pixels[self.border]
        color=np.median(values,axis=0).round().astype(np.uint8)
        agrees=np.max(np.abs(values.astype(np.int16)-color.astype(np.int16)),axis=1)<=3
        return color if float(np.mean(agrees))>=0.75 else None

    def _inset_color(self,pixels):
        # Avoid the adjacent-square pixels blended into the outer border.
        # Twelve RGB levels admit decoded background noise, not glyph support.
        values=pixels[self.inset_border]
        color=np.median(values,axis=0).round().astype(np.uint8)
        agrees=np.max(np.abs(values.astype(np.int16)-color.astype(np.int16)),axis=1)<=12
        return color if float(np.mean(agrees))>=0.75 else None

    def _empty_conflict(self,residual,coordinate_labels=None):
        # Full-square average distance can hide a small, clearly visible glyph.
        # A connected interior residual rejects empty; it never supplies a piece
        # identity or replaces pixels covered by a cursor/annotation.
        unexplained=((residual>12) & self.interior).astype(np.uint8)
        if coordinate_labels is not None:unexplained[coordinate_labels]=0
        _,_,stats,_=self.cv.connectedComponentsWithStats(unexplained,8)
        return any(int(area)>=36 for area in stats[1:,self.cv.CC_STAT_AREA])

    def _match(self,gray,color,key):
        template=self.templates[key];pixels=self.template_pixels[key]
        score=float(self.cv.matchTemplate(gray,template,self.cv.TM_SQDIFF_NORMED)[0,0])
        mask=self.backgrounds.get(key)
        if color is None or mask is None:return score,template,pixels,False
        # A uniform observed border supports one explicit background-color
        # nuisance variant. Only template background pixels change; every
        # observed pixel and every template foreground pixel is compared.
        variant=pixels.copy();variant[mask]=color
        variant_gray=self.cv.cvtColor(variant,self.cv.COLOR_RGB2GRAY)
        variant_score=float(self.cv.matchTemplate(gray,variant_gray,self.cv.TM_SQDIFF_NORMED)[0,0])
        return (variant_score,variant_gray,variant,True) if variant_score<score else (score,template,pixels,False)

    def inspect(self,image,pts,time_base,layouts,selected_track=None,previous=None):
        def failure(kind):return {'status':kind,'source_pts':pts,'time_base':time_base,'placement':None,'auto_publish':False}
        if type(pts) is not int or pts<0 or pts>2**63-1 or not isinstance(time_base,(tuple,list)) or len(time_base)!=2 or any(type(v) is not int or v<=0 or v>2**31-1 for v in time_base):return failure('invalid_clock')
        if not isinstance(image,np.ndarray) or image.dtype!=np.uint8 or image.ndim!=3 or image.shape[2]!=3:return failure('decoder_failure')
        height,width=image.shape[:2]
        if width>3840 or height>2160:return failure('budget_exceeded')
        if not isinstance(layouts,(tuple,list)):return failure('unsupported_layout')
        if not layouts or len(layouts)>2:return failure('ambiguous_track_selection' if len(layouts)>2 else 'no_board')
        if any(not isinstance(v,Layout) for v in layouts):return failure('unsupported_layout')
        if selected_track is None and len(layouts)>1:return failure('ambiguous_track_selection')
        found=[v for v in layouts if selected_track is None or v.track==selected_track]
        if len(found)!=1:return failure('ambiguous_track_selection')
        layout=found[0]
        if not layout.version or not layout.track or layout.perspective:return failure('unsupported_layout')
        if not isinstance(layout.crop,(tuple,list)) or len(layout.crop)!=4 or any(type(v) is not int for v in layout.crop):return failure('unsupported_layout')
        x,y,w,h=layout.crop
        if x<0 or y<0 or w!=h or x+w>width or y+h>height:return failure('unsupported_layout')
        if w<256 or w/8<32:return failure('insufficient_resolution')
        if layout.orientation not in (None,'white_bottom','black_bottom'):return failure('ambiguous_orientation')
        labels={}
        if not isinstance(layout.coordinate_label_regions,(tuple,list)) or len(layout.coordinate_label_regions)>32:return failure('unsupported_layout')
        for region in layout.coordinate_label_regions:
            if not isinstance(region,(tuple,list)) or len(region)!=6 or any(type(v) is not int for v in region):return failure('unsupported_layout')
            row,col,lx,ly,lw,lh=region
            if not (0<=row<8 and 0<=col<8 and 0<=lx<48 and 0<=ly<48 and 0<lw<=18 and 0<lh<=18 and lx+lw<=48 and ly+lh<=48 and lw*lh<=192):return failure('unsupported_layout')
            mask=labels.setdefault((row,col),np.zeros((48,48),bool));mask[ly:ly+lh,lx:lx+lw]=True
            if int(mask.sum())>256:return failure('unsupported_layout')
        roi=image[y:y+h,x:x+w]
        # A uniform or textureless region cannot establish an eight-square grid.
        means=np.array([[roi[round(r*h/8):round((r+1)*h/8),round(c*w/8):round((c+1)*w/8)].mean() for c in range(8)] for r in range(8)])
        parity=np.indices((8,8)).sum(axis=0)%2
        grid_contrast=abs(float(means[parity==0].mean()-means[parity==1].mean()))
        if grid_contrast<8:return failure('no_board')
        motion=False
        if previous is not None:
            if not isinstance(previous,np.ndarray) or previous.dtype!=np.uint8:return failure('decoder_failure')
            if previous.shape!=roi.shape:return failure('moving_layout')
            motion=float(np.mean(np.abs(roi.astype(np.int16)-previous.astype(np.int16))))>8
        result={'status':'board','source_pts':pts,'time_base':time_base,'resolution':[width,height],
                'layout_version':layout.version,'board_track':layout.track,'crop':list(layout.crop),
                'orientation_candidates':[layout.orientation] if layout.orientation else ['white_bottom','black_bottom'],
                'squares':[],'placement':None,'board_confidence':None,
                'quality':{'animation':motion,'overlay':False,'occlusion':False,'grid_contrast':grid_contrast},
                'score_semantics':'raw normalized template squared distance, not probability',
                'calibration':{'square_threshold':self.threshold,'runner_margin':self.margin,'whole_board_publication':'disabled','template_bank_id':self.bank_id,'foreground_support_id':self.support_id,'empty_connected_residual':{'gray_delta_exclusive':12,'minimum_pixels':36}},
                'unavailable_class_backgrounds':{str(tone):[p for p in '.pnbrqkPNBRQK' if (tone,p) not in self.templates] for tone in (0,1)},
                'auto_publish':False,'hidden_state':dict.fromkeys(['side_to_move','castling','en_passant','halfmove_clock','fullmove_number'])}
        resolved=['.']*64;complete=layout.orientation is not None and not motion
        for row in range(8):
            for col in range(8):
                patch=roi[round(row*h/8):round((row+1)*h/8),round(col*w/8):round((col+1)*w/8)]
                sample=self.cv.resize(patch,(48,48),interpolation=self.cv.INTER_AREA)
                chroma=np.max(sample,axis=2).astype(np.int16)-np.min(sample,axis=2)
                colored=chroma>90
                overlay=float(np.mean(colored))>0.015
                result['quality']['overlay'] |= overlay
                gray=self.cv.cvtColor(sample,self.cv.COLOR_RGB2GRAY)
                tint=(self._inset_color(sample) if self.support_id else self._border_color(sample)) if overlay else None
                if tint is not None and int(np.ptp(tint))<=90:tint=None
                scores=[];matches={}
                for piece in '.pnbrqkPNBRQK':
                    template=self.templates.get(((row+col)%2,piece))
                    if template is None:continue
                    match=self._match(gray,tint,((row+col)%2,piece));matches[piece]=match
                    score=match[0]
                    scores.append((score,piece))
                if len(scores)<2:return failure('unsupported_layout')
                scores.sort(key=lambda v:(v[0],v[1]));best,runner=scores[:2]
                # Color alone cannot establish destructive occlusion. Compare
                # unchanged observed pixels with the selected best template;
                # do not mask, inpaint or reconstruct any hidden glyph pixels.
                _,best_gray,best_pixels,tinted=matches[best[1]]
                residual=np.abs(gray.astype(np.int16)-best_gray.astype(np.int16))
                destructive_color=overlay and self.support_id is None and float(np.mean(colored & (residual>12)))>0.015
                key=((row+col)%2,best[1]);mask=self.foregrounds.get(key)
                foreground_cover=False
                if overlay and mask is not None:
                    rgb_residual=np.max(np.abs(sample.astype(np.int16)-best_pixels.astype(np.int16)),axis=2)
                    foreground_cover=float(np.mean(colored & mask & (rgb_residual>12)))>0.015
                # A flat colored cover and an empty full-square tint can be
                # indistinguishable. Neither establishes an underlying piece.
                flat_cover=float(np.mean(colored))>=0.98 and int(np.ptp(gray))<=4
                # Recolored empty templates have no visible glyph to distinguish
                # an empty highlight from an opaque cover hiding a whole piece.
                unobserved_glyph=tinted and best[1]=='.'
                occlusion=destructive_color or foreground_cover or flat_cover or unobserved_glyph
                result['quality']['occlusion'] |= occlusion
                # Explicit layout coordinate-label regions affect this auxiliary
                # gate only. All observed pixels still enter template distance.
                label_mask=labels.get((row,col))
                empty_conflict=best[1]=='.' and self._empty_conflict(residual,label_mask)
                known=math.isfinite(best[0]) and best[0]<=self.threshold and runner[0]-best[0]>=self.margin and not occlusion and not motion and not empty_conflict
                candidates=[{'piece':piece,'raw_distance':score} for score,piece in scores[:2]]+[{'piece':'unknown','raw_distance':None}]
                index=(7-row)*8+col if layout.orientation!='black_bottom' else row*8+(7-col)
                result['squares'].append({'canonical_square':('abcdefgh'[index%8]+str(index//8+1)) if layout.orientation else None,
                                          'display_square':[row,col],'candidates':candidates,'resolved':best[1] if known else None,
                                          'overlay':overlay,'occlusion':occlusion,'background_tint_variant':tint.tolist() if tinted else None,
                                          'empty_foreground_conflict':empty_conflict,
                                          'coordinate_label_pixels_excluded_from_empty_guard':0 if label_mask is None else int(label_mask.sum()),
                                          'rejection_reasons':([reason for reason,active in [('distance',best[0]>self.threshold),('margin',runner[0]-best[0]<self.margin),('occlusion',occlusion),('motion',motion),('empty_foreground_conflict',empty_conflict)] if active])})
                complete &= known
                if known:resolved[index]=best[1]
        if complete:result['placement']=placement(resolved)
        else:result['status']='ambiguous_orientation' if layout.orientation is None else 'animation' if motion else 'ambiguous'
        return result
