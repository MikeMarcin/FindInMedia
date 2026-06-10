use crate::ids::{CollectionId, CueId, MediaId, SegmentId, SpeakerId, SpeakerTurnId, TrackId};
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

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct SpeakerSummary {
    pub id: SpeakerId,
    pub display_name: String,
    pub canonical_name: Option<String>,
    pub aliases: Vec<String>,
    pub metadata_json: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct NewSpeaker {
    pub display_name: String,
    pub canonical_name: Option<String>,
    pub metadata_json: String,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct NewSpeakerAlias {
    pub speaker_id: SpeakerId,
    pub alias: String,
    pub scope_kind: String,
    pub scope_id: Option<String>,
    pub confidence: f32,
    pub source: String,
    pub metadata_json: String,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct NewMediaSpeakerHint {
    pub media_id: MediaId,
    pub speaker_id: SpeakerId,
    pub role: String,
    pub confidence: f32,
    pub source: String,
    pub metadata_json: String,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct NewCollectionSpeakerHint {
    pub collection_id: CollectionId,
    pub speaker_id: SpeakerId,
    pub role: String,
    pub confidence: f32,
    pub source: String,
    pub metadata_json: String,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct SpeakerTurnDraft {
    pub media_id: MediaId,
    pub track_id: Option<TrackId>,
    pub start_ms: TimeMs,
    pub end_ms: TimeMs,
    pub local_speaker_label: String,
    pub speaker_id: Option<SpeakerId>,
    pub confidence: f32,
    pub source: String,
    pub model_key: Option<String>,
    pub metadata_json: String,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct SpeakerTurnSummary {
    pub id: SpeakerTurnId,
    pub media_id: MediaId,
    pub track_id: Option<TrackId>,
    pub start_ms: TimeMs,
    pub end_ms: TimeMs,
    pub local_speaker_label: String,
    pub speaker_id: Option<SpeakerId>,
    pub speaker_display_name: Option<String>,
    pub confidence: f32,
    pub source: String,
    pub model_key: Option<String>,
    pub metadata_json: String,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct SegmentSpeakerSummary {
    pub segment_id: SegmentId,
    pub primary_speaker_id: Option<SpeakerId>,
    pub primary_local_speaker_label: Option<String>,
    pub speaker_count: i64,
    pub confidence: f32,
    pub metadata_json: String,
}

#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct SpeakerRebuildSummary {
    pub media_seen: usize,
    pub turns_deleted: usize,
    pub turns_written: usize,
    pub cue_assignments_deleted: usize,
    pub cue_assignments_written: usize,
    pub segment_summaries_deleted: usize,
    pub segment_summaries_written: usize,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct ResolvedSpeakerConstraint {
    pub speaker_id: SpeakerId,
    pub matched_alias: String,
    pub confidence: f32,
    pub source: String,
    pub scope_kind: String,
    pub scope_id: Option<String>,
}

#[derive(Debug, Clone, PartialEq, Serialize, Deserialize)]
pub struct SpeakerSourceMatch {
    pub matched: bool,
    pub speaker_id: Option<SpeakerId>,
    pub matched_label: String,
    pub confidence: f32,
    pub source: String,
    pub scope: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct SpeakerDiagnostics {
    pub speaker_count: i64,
    pub speaker_alias_count: i64,
    pub speaker_turn_count: i64,
    pub media_speaker_hint_count: i64,
    pub collection_speaker_hint_count: i64,
    pub segment_speaker_summary_count: i64,
    pub vtt_voice_tag_cue_count: i64,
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
