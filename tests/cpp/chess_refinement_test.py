"""Original temporal contracts; no footage, OpenCV or external assets."""
from copy import deepcopy
from pathlib import Path
import sys
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from scripts.chess_pilot.refinement import Candidate,Segment,plan,retain
from scripts.chess_pilot.rules import parse_placement

START='rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR'
OTHER='rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR'


def board(pts,value=START):
    pieces=parse_placement(value)
    return {'source_pts':pts,'time_base':[1,1000],'status':'board','board_track':'main','layout_version':'original-v1','placement':value,'orientation_candidates':['white_bottom'],'quality':{'animation':False,'occlusion':False},'squares':[{'canonical_square':'abcdefgh'[i%8]+str(i//8+1),'resolved':p} for i,p in enumerate(pieces)],'calibration':{'template_bank_id':'original','square_threshold':.02,'runner_margin':.002},'auto_publish':False}


class RefinementTests(unittest.TestCase):
    def setUp(self):
        self.segment=Segment(0,6000,(1,1000))
        self.candidate=Candidate(2000,3000,START)
        self.request=plan([self.candidate],self.segment)
        self.records=[{'source_pts':p,'result':board(p)} for p in self.request['requested_pts']]

    def run_gate(self,records=None,candidates=None,**kwargs):
        return retain(candidates or [self.candidate],self.segment,self.records if records is None else records,**kwargs)

    def test_complete_dense_occurrence(self):
        r=self.run_gate();self.assertEqual(r['status'],'retained_review')
        self.assertEqual(r['retained_occurrences'][0]['support_pts'],list(range(2000,3001,100)))
        self.assertFalse(r['auto_publish']);self.assertTrue(all(v is None for v in r['retained_occurrences'][0]['hidden_state'].values()))

    def test_merge_unique_pts_and_segment_clamp(self):
        p=plan([Candidate(0,1000,START),Candidate(1000,2000,START)],self.segment)
        self.assertEqual(p['windows'],[(0,4500)]);self.assertEqual(len(p['requested_pts']),len(set(p['requested_pts'])))

    def test_unknown_contrary_motion_and_incomplete_break_alias(self):
        for kind in ('unknown','contrary','motion','incomplete','orientation'):
            records=deepcopy(self.records);r=next(v['result'] for v in records if v['source_pts']==2700)
            if kind=='unknown':r.update(status='ambiguous',placement=None)
            elif kind=='contrary':r.update(board(2700,OTHER))
            elif kind=='motion':r['quality']['animation']=True
            elif kind=='incomplete':r['squares'][0]['resolved']=None
            else:r['orientation_candidates']=['white_bottom','black_bottom']
            result=self.run_gate(records);self.assertEqual(result['retained_occurrences'],[],kind)
            self.assertEqual(result['rejected_candidates'][0]['reason'],'no_contiguous_supported_1000ms')

    def test_missing_dense_sample_refuses_atomically(self):
        records=[r for r in self.records if r['source_pts']!=2700]
        r=self.run_gate(records);self.assertEqual(r['status'],'coverage_unknown');self.assertEqual(r['missing_pts'],[2700]);self.assertEqual(r['retained_occurrences'],[])

    def test_matching_duplicates_dedupe_conflicts_refuse(self):
        records=deepcopy(self.records)+[deepcopy(self.records[0])]
        self.assertEqual(self.run_gate(records)['processed_unique_samples'],len(self.records))
        records[-1]['result']=board(records[-1]['source_pts'],OTHER)
        self.assertEqual(self.run_gate(records)['status'],'conflicting_duplicate_pts')

    def test_cancel_before_and_during_work_has_no_partial_occurrences(self):
        self.assertEqual(self.run_gate(cancel_check=lambda:True)['status'],'cancelled')
        checks=[0]
        def cancelled():
            checks[0]+=1;return checks[0]>10
        r=self.run_gate(cancel_check=cancelled);self.assertEqual(r['status'],'cancelled');self.assertEqual(r['retained_occurrences'],[])

    def test_sample_and_occurrence_budget(self):
        self.assertEqual(self.run_gate(max_samples=5)['status'],'budget_exceeded')
        self.assertEqual(self.run_gate(max_samples=20001)['status'],'budget_exceeded')
        self.assertEqual(self.run_gate(max_occurrences=0)['status'],'budget_exceeded')
        self.assertEqual(plan([self.candidate],self.segment,max_candidates=0)['status'],'budget_exceeded')

    def test_invalid_actual_clock_and_outside_requests(self):
        records=deepcopy(self.records);records[0]['result']['source_pts']+=1
        self.assertEqual(self.run_gate(records)['status'],'invalid_clock')
        self.assertEqual(plan([self.candidate],Segment(0,6000,(1,1001)))['status'],'invalid_clock')
        self.assertEqual(plan([Candidate(2001,3000,START)],self.segment)['status'],'invalid_clock')
        records=deepcopy(self.records)+[{'source_pts':5900,'result':board(5900)}]
        self.assertEqual(self.run_gate(records)['status'],'outside_refinement_window')

    def test_configuration_drift_refuses(self):
        records=deepcopy(self.records);records[3]['result']['calibration']['square_threshold']=.04
        self.assertEqual(self.run_gate(records)['status'],'config_changed')

    def test_contiguous_same_episode_collapses(self):
        candidates=[Candidate(2000,3000,START),Candidate(3000,4000,START)]
        p=plan(candidates,self.segment);records=[{'source_pts':t,'result':board(t)} for t in p['requested_pts']]
        r=self.run_gate(records,candidates);self.assertEqual(len(r['retained_occurrences']),1);self.assertEqual(r['retained_occurrences'][0]['last_support_pts'],4000)

    def test_unknown_gap_and_episode_return_stay_separate(self):
        candidate=Candidate(1000,4000,START);p=plan([candidate],self.segment);records=[{'source_pts':t,'result':board(t)} for t in p['requested_pts']]
        next(r['result'] for r in records if r['source_pts']==2500).update(status='ambiguous',placement=None)
        r=self.run_gate(records,[candidate]);self.assertEqual(len(r['retained_occurrences']),2)
        candidates=[Candidate(1000,2000,START,episode='a'),Candidate(3000,4000,START,episode='b')]
        p=plan(candidates,self.segment);records=[{'source_pts':t,'result':board(t)} for t in p['requested_pts']]
        self.assertEqual(len(self.run_gate(records,candidates)['retained_occurrences']),2)

    def test_not_matching_placement_or_malformed_candidate(self):
        records=[{'source_pts':p,'result':board(p,OTHER)} for p in self.request['requested_pts']]
        self.assertEqual(self.run_gate(records)['status'],'no_supported_occurrence')
        self.assertEqual(plan([Candidate(2000,3000,'bad')],self.segment)['status'],'invalid_candidate')

    def test_malformed_board_support_is_unknown(self):
        for kind in ('quality','square','calibration'):
            records=deepcopy(self.records);r=next(v['result'] for v in records if v['source_pts']==2700)
            if kind=='quality':r['quality']=None
            elif kind=='square':r['squares'][0]=None
            else:del r['calibration']
            self.assertEqual(self.run_gate(records)['status'],'no_supported_occurrence',kind)


if __name__=='__main__':unittest.main()
