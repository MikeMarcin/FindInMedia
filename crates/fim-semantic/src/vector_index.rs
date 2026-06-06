use fim_core::SegmentId;

pub trait VectorIndex {
    fn backend_key(&self) -> &str;

    fn ensure_profile_index(&self, profile_id: i64) -> anyhow::Result<()>;

    fn upsert(&self, profile_id: i64, segment_id: SegmentId, vector: &[f32]) -> anyhow::Result<()>;

    fn search(
        &self,
        profile_id: i64,
        query_vector: &[f32],
        limit: usize,
    ) -> anyhow::Result<Vec<VectorHit>>;

    fn rebuild_from_segment_embedding(&self, profile_id: i64) -> anyhow::Result<()>;
}

#[derive(Debug, Clone, PartialEq)]
pub struct VectorHit {
    pub segment_id: SegmentId,
    pub rank: usize,
    pub distance: f32,
    pub similarity: Option<f32>,
}
