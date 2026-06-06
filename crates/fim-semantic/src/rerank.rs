use fim_core::SegmentId;

pub trait RerankerProvider {
    fn model_key(&self) -> &str;

    fn rerank(
        &mut self,
        query: &str,
        candidates: &[RerankCandidate],
    ) -> anyhow::Result<Vec<RerankHit>>;
}

#[derive(Debug, Clone, PartialEq)]
pub struct RerankCandidate {
    pub segment_id: SegmentId,
    pub text: String,
    pub initial_rank: usize,
    pub initial_score: f32,
}

#[derive(Debug, Clone, PartialEq)]
pub struct RerankHit {
    pub segment_id: SegmentId,
    pub score: f32,
    pub rank: usize,
}
