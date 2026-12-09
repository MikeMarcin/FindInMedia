"""Deterministic bounded refinement gate for private review occurrences.

Inputs are actual-PTS adapter results. No decoder, clock, file store, publisher,
rules propagation or application index is composed here.
"""
from dataclasses import dataclass
import json
from .rules import parse_placement


@dataclass(frozen=True)
class Segment:
    start_pts: int
    end_pts: int  # Exclusive admitted source boundary.
    time_base: tuple


@dataclass(frozen=True)
class Candidate:
    start_pts: int
    end_pts: int  # Last agreeing 2 Hz sample, inclusive.
    placement: str
    track: str = 'main'
    episode: str = 'unknown'


def _failure(status, **details):
    return {'status': status, 'retained_occurrences': [], 'auto_publish': False, **details}


def _clock(segment):
    if not isinstance(segment, Segment):return None
    tb=segment.time_base
    if not isinstance(tb, (tuple,list)) or len(tb)!=2 or any(type(v) is not int or not 0<v<=2**31-1 for v in tb):return None
    if type(segment.start_pts) is not int or type(segment.end_pts) is not int or not 0<=segment.start_pts<segment.end_pts<=2**63-1:return None
    num,den=tb
    # Request exact representable PTS. Actual decoder PTS must still match; a
    # nominal FPS or synthesized timestamp cannot satisfy coverage.
    if den % (10*num):return None
    return den//(10*num)


def plan(candidates, segment, max_samples=20000, max_candidates=50000):
    tick=_clock(segment)
    if tick is None:return {'status':'invalid_clock','windows':[],'requested_pts':[]}
    if type(max_samples) is not int or not 0<max_samples<=20000 or type(max_candidates) is not int or not 0<max_candidates<=50000:return {'status':'budget_exceeded','windows':[],'requested_pts':[]}
    if not isinstance(candidates,(tuple,list)) or len(candidates)>max_candidates:return {'status':'budget_exceeded','windows':[],'requested_pts':[]}
    intervals=[]
    for candidate in candidates:
        if not isinstance(candidate,Candidate) or type(candidate.start_pts) is not int or type(candidate.end_pts) is not int or not segment.start_pts<=candidate.start_pts<=candidate.end_pts<segment.end_pts:return {'status':'invalid_candidate','windows':[],'requested_pts':[]}
        if any(not isinstance(v,str) or not v or len(v)>128 for v in (candidate.track,candidate.episode,candidate.placement)):return {'status':'invalid_candidate','windows':[],'requested_pts':[]}
        if candidate.start_pts % tick or candidate.end_pts % tick:return {'status':'invalid_clock','windows':[],'requested_pts':[]}
        try:parse_placement(candidate.placement)
        except (ValueError,TypeError):return {'status':'invalid_candidate','windows':[],'requested_pts':[]}
        # First support and first subsequent coarse contrary/unknown sample are
        # change events. Refine +/-2s, including the entire candidate interior
        # so identical endpoints cannot bridge an unseen drag/reset.
        end_event=min(candidate.end_pts+5*tick,segment.end_pts-1)
        lo=max(segment.start_pts,candidate.start_pts-20*tick)
        hi=min(segment.end_pts-1,end_event+20*tick)
        lo=((lo+tick-1)//tick)*tick;hi=(hi//tick)*tick
        if lo>hi:return {'status':'invalid_candidate','windows':[],'requested_pts':[]}
        intervals.append((lo,hi))
    merged=[]
    for lo,hi in sorted(intervals):
        if merged and lo<=merged[-1][1]+tick:merged[-1]=(merged[-1][0],max(hi,merged[-1][1]))
        else:merged.append((lo,hi))
    count=sum((hi-lo)//tick+1 for lo,hi in merged)
    if count>max_samples:return {'status':'budget_exceeded','windows':merged,'requested_pts':[],'required_samples':count}
    return {'status':'planned','windows':merged,'requested_pts':[p for lo,hi in merged for p in range(lo,hi+1,tick)],'dense_step_pts':tick,'time_base':list(segment.time_base),'event_margin_pts':20*tick}


def _known(result, track):
    if result.get('status')!='board' or result.get('board_track')!=track:return None
    quality=result.get('quality',{})
    if not isinstance(quality,dict) or not isinstance(result.get('calibration'),dict):return None
    if quality.get('animation') is not False or quality.get('occlusion') is not False:return None
    if result.get('orientation_candidates') not in (['white_bottom'],['black_bottom']):return None
    squares=result.get('squares')
    if not isinstance(squares,list) or len(squares)!=64:return None
    observed={}
    for square in squares:
        if not isinstance(square,dict):return None
        name=square.get('canonical_square');piece=square.get('resolved')
        if not isinstance(name,str) or len(name)!=2 or name[0] not in 'abcdefgh' or name[1] not in '12345678' or name in observed or not isinstance(piece,str) or len(piece)!=1 or piece not in '.pnbrqkPNBRQK':return None
        observed[name]=piece
    if not isinstance(result.get('placement'),str):return None
    try:pieces=parse_placement(result.get('placement'))
    except (ValueError,TypeError):return None
    if any(observed['abcdefgh'[i%8]+str(i//8+1)]!=piece for i,piece in enumerate(pieces)):return None
    return result['placement']


def retain(candidates, segment, records, max_samples=20000, max_occurrences=50000, cancel_check=None):
    request=plan(candidates,segment,max_samples)
    if request['status']!='planned':return _failure(request['status'],plan=request)
    if type(max_occurrences) is not int or not 0<max_occurrences<=50000:return _failure('budget_exceeded')
    cancelled=cancel_check or (lambda:False)
    if cancelled():return _failure('cancelled',processed_samples=0)
    if not isinstance(records,(tuple,list)) or len(records)>max_samples:return _failure('budget_exceeded')
    by_pts={};identity=None;requested=set(request['requested_pts'])
    for record in records:
        if cancelled():return _failure('cancelled',processed_samples=len(by_pts))
        if not isinstance(record,dict) or type(record.get('source_pts')) is not int or not isinstance(record.get('result'),dict):return _failure('invalid_observation')
        pts=record['source_pts'];result=record['result']
        if result.get('source_pts')!=pts or result.get('time_base') not in (tuple(segment.time_base),list(segment.time_base)):return _failure('invalid_clock')
        if pts in by_pts:
            if by_pts[pts]!=result:return _failure('conflicting_duplicate_pts',source_pts=pts)
            continue
        if pts not in requested:return _failure('outside_refinement_window',source_pts=pts)
        if 'calibration' in result:
            if not isinstance(result['calibration'],dict):return _failure('invalid_observation')
            current=(result.get('layout_version'),result.get('board_track'),json.dumps(result['calibration'],sort_keys=True,separators=(',',':')))
            if identity is None:identity=current
            elif current!=identity:return _failure('config_changed',source_pts=pts)
        by_pts[pts]=result
    missing=[p for p in request['requested_pts'] if p not in by_pts]
    if missing:return _failure('coverage_unknown',missing_pts=missing,plan=request)
    tick=request['dense_step_pts'];minimum_span=10*tick;occurrences=[];rejected=[]
    # Only original focal candidate interiors earn retained support. Context
    # samples supply observed uncertainty bounds, not interpolated support.
    for candidate in sorted(candidates,key=lambda c:(c.start_pts,c.end_pts,c.track,c.episode,c.placement)):
        chain=[];segments=[];breaks=[]
        for pts in range(candidate.start_pts,candidate.end_pts+1,tick):
            if cancelled():return _failure('cancelled',processed_samples=len(by_pts))
            result=by_pts.get(pts)
            if result is None:return _failure('coverage_unknown',missing_pts=[pts],plan=request)
            if _known(result,candidate.track)==candidate.placement:chain.append(pts)
            else:
                if chain:segments.append(chain);chain=[]
                breaks.append({'source_pts':pts,'status':result.get('status'),'reason':'contrary_or_unknown_or_motion'})
        if chain:segments.append(chain)
        eligible=[s for s in segments if len(s)>=3 and s[-1]-s[0]>=minimum_span]
        if not eligible:rejected.append({'candidate_start_pts':candidate.start_pts,'candidate_end_pts':candidate.end_pts,'reason':'no_contiguous_supported_1000ms','breaks':breaks})
        for chain in eligible:
            left,right=chain[0],chain[-1]
            first,last=left,right
            while first-tick in by_pts and _known(by_pts[first-tick],candidate.track)==candidate.placement:
                if cancelled():return _failure('cancelled',processed_samples=len(by_pts))
                first-=tick
            while last+tick in by_pts and _known(by_pts[last+tick],candidate.track)==candidate.placement:
                if cancelled():return _failure('cancelled',processed_samples=len(by_pts))
                last+=tick
            before=first-tick if first-tick in by_pts else None;after=last+tick if last+tick in by_pts else None
            occurrence={'track':candidate.track,'episode':candidate.episode,'placement':candidate.placement,'first_support_pts':left,'last_support_pts':right,'support_pts':chain,'agreeing_samples':len(chain),'time_base':list(segment.time_base),'onset_uncertainty_pts':[before,first],'end_uncertainty_pts':[last,after],'onset_boundary':'segment' if before is None and first==segment.start_pts else 'observed' if before is not None else 'refinement_limit','end_boundary':'segment' if after is None and last+tick>=segment.end_pts else 'observed' if after is not None else 'refinement_limit','hidden_state':dict.fromkeys(['side_to_move','castling','en_passant','halfmove_clock','fullmove_number']),'qualification':'development_review','auto_publish':False}
            # Deduplicate overlapping candidates, but never cross an unknown,
            # contradictory placement, track or episode boundary.
            old=occurrences[-1] if occurrences else None
            if old and (old['track'],old['episode'],old['placement'])==(occurrence['track'],occurrence['episode'],occurrence['placement']) and left<=old['last_support_pts']+tick:
                combined=sorted(set(old['support_pts'])|set(chain))
                if all(b-a==tick for a,b in zip(combined,combined[1:])):
                    old.update(last_support_pts=combined[-1],support_pts=combined,agreeing_samples=len(combined),end_uncertainty_pts=occurrence['end_uncertainty_pts'],end_boundary=occurrence['end_boundary']);continue
            occurrences.append(occurrence)
            if len(occurrences)>max_occurrences:return _failure('budget_exceeded')
    return {'status':'retained_review' if occurrences else 'no_supported_occurrence','retained_occurrences':occurrences,'rejected_candidates':rejected,'processed_unique_samples':len(by_pts),'plan':request,'auto_publish':False}
