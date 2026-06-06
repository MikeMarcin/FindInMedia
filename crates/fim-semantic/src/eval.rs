use serde::{Deserialize, Serialize};

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum EvalCaseKind {
    Exact,
    Paraphrase,
    Concept,
    Entity,
    Acronym,
    FuzzyMemory,
    Title,
    Author,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct EvalMetrics {
    pub recall_at_5: f32,
    pub recall_at_10: f32,
    pub mrr_at_10: f32,
    pub ndcg_at_10: f32,
    pub precision_at_5: f32,
    pub median_latency_ms: f32,
    pub p95_latency_ms: f32,
}
