use crate::ids::{CollectionId, CueId, MediaId, SegmentId, TrackId};
use crate::timecode::TimeMs;
use serde::{Deserialize, Serialize};

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct CueDraft {
    pub start_ms: TimeMs,
    pub end_ms: TimeMs,
    pub text: String,
    pub raw_text: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct PersistedCue {
    pub id: CueId,
    pub track_id: TrackId,
    pub position: i64,
    pub start_ms: TimeMs,
    pub end_ms: TimeMs,
    pub text: String,
    pub raw_text: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct SegmentDraft {
    pub position: i64,
    pub start_ms: TimeMs,
    pub end_ms: TimeMs,
    pub text: String,
    pub normalized_text: String,
    pub cue_start_id: CueId,
    pub cue_end_id: CueId,
    pub segmenter_version: String,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct SearchResult {
    pub segment_id: SegmentId,
    pub media_id: MediaId,
    pub track_id: TrackId,
    pub title: String,
    pub author: Option<String>,
    pub start_ms: TimeMs,
    pub end_ms: TimeMs,
    pub context_start_ms: TimeMs,
    pub timestamp: String,
    pub snippet: String,
    pub score: f64,
    pub source_url: Option<String>,
    pub open_url: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub chapter_title: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub chapter_start_ms: Option<TimeMs>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub chapter_open_url: Option<String>,
    pub collection_titles: Vec<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub scores: Option<SearchScoreBreakdown>,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub matched_terms: Vec<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub semantic_profile: Option<String>,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub collapsed_segment_ids: Vec<SegmentId>,
}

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

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct MediaSummary {
    pub id: MediaId,
    pub source_kind: String,
    pub source_url: Option<String>,
    pub title: String,
    pub author: Option<String>,
    pub duration_ms: Option<TimeMs>,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct TextTrackSummary {
    pub id: TrackId,
    pub media_id: MediaId,
    pub kind: String,
    pub language: Option<String>,
    pub format: String,
    pub source_path: Option<String>,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct TranscriptDocument {
    pub media: MediaSummary,
    pub track: TextTrackSummary,
    pub cues: Vec<PersistedCue>,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct ImportSummary {
    pub media_id: MediaId,
    pub track_id: TrackId,
    pub cue_count: usize,
    pub segment_count: usize,
    pub indexed: bool,
    pub artifact_path: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct CollectionSummary {
    pub id: CollectionId,
    pub kind: String,
    pub title: String,
}
