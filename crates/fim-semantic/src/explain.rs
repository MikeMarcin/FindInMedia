use serde::{Deserialize, Serialize};

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct SearchScoreBreakdown {
    pub fts_phrase_rank: Option<usize>,
    pub fts_terms_rank: Option<usize>,
    pub retrieval_doc_fts_rank: Option<usize>,
    pub vector_rank: Option<usize>,
    pub fusion_score: Option<f32>,
    pub reranker_score: Option<f32>,
    pub final_score: f32,
    pub semantic_profile: Option<String>,
    pub warnings: Vec<String>,
}
