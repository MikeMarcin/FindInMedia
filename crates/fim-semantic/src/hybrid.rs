use std::collections::HashMap;

use fim_core::SegmentId;

pub fn reciprocal_rank(rank: usize, k: f32) -> f32 {
    1.0 / (k + rank as f32)
}

#[derive(Debug, Clone, Default, PartialEq)]
pub struct CandidateRanks {
    pub fts_phrase_rank: Option<usize>,
    pub fts_terms_rank: Option<usize>,
    pub fts_focus_rank: Option<usize>,
    pub fts_context_rank: Option<usize>,
    pub retrieval_doc_fts_rank: Option<usize>,
    pub retrieval_doc_focus_rank: Option<usize>,
    pub retrieval_doc_context_rank: Option<usize>,
    pub vector_rank: Option<usize>,
    pub matched_probe: Option<&'static str>,
}

pub fn merge_candidate_rank(
    candidates: &mut HashMap<SegmentId, CandidateRanks>,
    segment_id: SegmentId,
    update: impl FnOnce(&mut CandidateRanks),
) {
    let entry = candidates.entry(segment_id).or_default();
    update(entry);
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reciprocal_rank_decreases_with_rank() {
        assert!(reciprocal_rank(1, 60.0) > reciprocal_rank(10, 60.0));
    }

    #[test]
    fn merges_candidate_ranks_by_segment_id() {
        let mut candidates = HashMap::new();
        merge_candidate_rank(&mut candidates, SegmentId(7), |ranks| {
            ranks.fts_terms_rank = Some(3);
        });
        merge_candidate_rank(&mut candidates, SegmentId(7), |ranks| {
            ranks.vector_rank = Some(1);
        });

        let ranks = candidates.get(&SegmentId(7)).unwrap();
        assert_eq!(ranks.fts_terms_rank, Some(3));
        assert_eq!(ranks.vector_rank, Some(1));
        assert_eq!(ranks.fts_focus_rank, None);
        assert_eq!(ranks.matched_probe, None);
    }
}
