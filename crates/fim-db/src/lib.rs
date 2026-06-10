use anyhow::{bail, Context, Result};
use fim_caption::vtt_voice_tag_speaker;
use fim_core::SearchScoreBreakdown;
use fim_core::{
    CollectionId, CollectionSummary, CueDraft, MediaId, MediaSummary, NewCollectionSpeakerHint,
    NewMediaSpeakerHint, NewSpeaker, NewSpeakerAlias, PersistedCue, ResolvedSpeakerConstraint,
    SearchResult, SegmentDraft, SegmentId, SegmentSpeakerSummary, SpeakerDiagnostics, SpeakerId,
    SpeakerRebuildSummary, SpeakerSourceMatch, SpeakerSummary, SpeakerTurnDraft, SpeakerTurnId,
    SpeakerTurnSummary, TextTrackSummary, TimeMs, TrackId, TranscriptDocument,
};
use fim_query::{
    build_match_query, collapse_overlapping_results, plan_query, QueryMode, QueryPlan,
    QueryPlannerOptions, SearchOptions,
};
#[cfg(feature = "semantic")]
use fim_semantic::{
    cosine_similarity, decode_vector, encode_vector,
    hybrid::{merge_candidate_rank, reciprocal_rank, CandidateRanks},
    AnswerCitation, AnswerEvidence, AnswerSection, AnswerSynthesisInput, AnswerSynthesizerProvider,
    DefaultRetrievalDocBuilder, DistanceMetric, EmbeddingProvider,
    EvidenceOnlyAnswerSynthesizerProvider, FakeEmbeddingProvider, FakeRerankerProvider,
    FastEmbedEmbeddingProvider, FastEmbedModelLayout, FastEmbedRerankerProvider, RerankCandidate,
    RerankerProvider, RetrievalDocBuildOptions, RetrievalDocBuilder, RetrievalDocHashContext,
    SegmentWithContext,
};
use rusqlite::types::Value;
use rusqlite::{params, params_from_iter, Connection, OptionalExtension};
use serde_json::Value as JsonValue;
#[cfg(feature = "semantic")]
use sha2::{Digest, Sha256};
use std::collections::HashMap;
use std::path::Path;

const MIGRATION_V1: &str = include_str!("migrations/v1.sql");
const RELAXED_FOCUS_BACKFILL: bool = false;

pub struct Database {
    conn: Connection,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct OpenTarget {
    pub media_id: MediaId,
    pub segment_id: Option<SegmentId>,
    pub target: String,
    pub timestamp: TimeMs,
    pub is_url: bool,
}

#[derive(Debug, Clone)]
pub struct NewMediaItem {
    pub source_kind: String,
    pub source_id: Option<String>,
    pub source_url: Option<String>,
    pub canonical_url: Option<String>,
    pub local_path: Option<String>,
    pub content_hash: Option<String>,
    pub title: String,
    pub author: Option<String>,
    pub duration_ms: Option<TimeMs>,
    pub thumbnail_url: Option<String>,
    pub metadata_json: String,
}

#[derive(Debug, Clone)]
pub struct NewTextTrack {
    pub media_id: MediaId,
    pub kind: String,
    pub language: Option<String>,
    pub format: String,
    pub source_path: Option<String>,
    pub is_preferred: bool,
    pub metadata_json: String,
}

#[derive(Debug, Clone)]
pub struct NewCollection {
    pub kind: String,
    pub source_id: Option<String>,
    pub source_url: Option<String>,
    pub title: String,
    pub author: Option<String>,
    pub metadata_json: String,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct NewMediaChapter {
    pub position: i64,
    pub start_ms: TimeMs,
    pub end_ms: Option<TimeMs>,
    pub title: String,
    pub metadata_json: String,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct SearchEvalCaseCreate {
    pub query: String,
    pub kind: String,
    pub expected_media_id: Option<MediaId>,
    pub expected_segment_id: Option<SegmentId>,
    pub expected_start_ms: Option<TimeMs>,
    pub tolerance_ms: i64,
    pub notes: Option<String>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct SearchFeedback {
    pub query: String,
    pub segment_id: Option<SegmentId>,
    pub media_id: Option<MediaId>,
    pub action: String,
    pub source: String,
    pub metadata_json: String,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct LibraryAskRequest {
    pub question: String,
    pub profile: Option<String>,
    pub media_id: Option<MediaId>,
    pub collection_id: Option<i64>,
    pub limit: usize,
    pub offline: bool,
    pub allow_degraded: bool,
    pub use_local_llm: bool,
    pub context_before_ms: i64,
    pub context_after_ms: i64,
    pub evidence_limit: usize,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone, PartialEq, Eq, serde::Serialize)]
pub struct LibraryAskResponse {
    pub answer: String,
    pub answer_sections: Vec<AnswerSection>,
    pub model_key: String,
    pub weak_evidence: bool,
    pub citations: Vec<LibraryAskCitation>,
    pub evidence: Vec<AnswerEvidence>,
    pub citation_summary: String,
    pub search_warnings: Vec<String>,
    pub degraded: bool,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone, PartialEq, Eq, serde::Serialize)]
pub struct LibraryAskCitation {
    pub evidence_id: String,
    pub segment_id: SegmentId,
    pub media_id: MediaId,
    pub title: String,
    pub timestamp: String,
    pub start_ms: i64,
    pub end_ms: i64,
    pub context_start_ms: i64,
    pub open_url: Option<String>,
}

#[derive(Debug, Clone, PartialEq, Eq, serde::Serialize)]
pub struct SearchEvalCaseSummary {
    pub id: i64,
    pub query: String,
    pub kind: String,
    pub expected_media_id: Option<MediaId>,
    pub expected_segment_id: Option<SegmentId>,
    pub expected_start_ms: Option<TimeMs>,
    pub tolerance_ms: i64,
    pub notes: Option<String>,
}

#[derive(Debug, Clone, PartialEq, serde::Serialize)]
pub struct SearchEvalMetrics {
    pub case_count: usize,
    pub recall_at_5: f32,
    pub recall_at_10: f32,
    pub mrr_at_10: f32,
    pub precision_at_5: f32,
}

#[derive(Debug, Clone, PartialEq, serde::Serialize)]
pub struct SearchEvalRunSummary {
    pub run_id: i64,
    pub search_mode: String,
    pub profile_key: Option<String>,
    pub metrics: SearchEvalMetrics,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone, PartialEq, Eq, serde::Serialize)]
pub struct SemanticClearSummary {
    pub profile_id: i64,
    pub profile_key: String,
    pub retrieval_docs_deleted: usize,
    pub embeddings_deleted: usize,
    pub vector_rows_deleted: usize,
    pub index_states_deleted: usize,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone, PartialEq, Eq, serde::Serialize)]
pub struct SemanticProfileSummary {
    pub id: i64,
    pub profile_key: String,
    pub embedding_model_key: String,
    pub embedding_provider: String,
    pub dims: i64,
    pub distance_metric: String,
    pub reranker_model_key: Option<String>,
    pub reranker_provider: Option<String>,
    pub vector_backend: String,
    pub retrieval_doc_version: String,
    pub is_default: bool,
    pub retrieval_doc_count: i64,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone, PartialEq, Eq, serde::Serialize)]
pub struct SemanticIndexStatus {
    pub default_profile_exists: bool,
    pub profile_key: Option<String>,
    pub embedding_model_key: Option<String>,
    pub embedding_provider: Option<String>,
    pub retrieval_doc_count: i64,
    pub embedding_count: i64,
    pub vector_index_count: i64,
    pub index_state_count: i64,
    pub stale: Option<bool>,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct SemanticProfileCreateOptions {
    pub profile_key: String,
    pub embedding_model_key: String,
    pub embedding_provider: String,
    pub dims: i64,
    pub distance_metric: String,
    pub reranker_model_key: Option<String>,
    pub vector_backend: String,
    pub retrieval_doc_version: String,
    pub document_instruction: Option<String>,
    pub query_instruction: Option<String>,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone, PartialEq, Eq, serde::Serialize)]
pub struct SemanticModelSummary {
    pub id: i64,
    pub model_key: String,
    pub provider: String,
    pub dims: i64,
    pub distance_metric: String,
    pub model_path: Option<String>,
    pub model_sha256: Option<String>,
    pub license: Option<String>,
    pub quantization: Option<String>,
    pub metadata_json: String,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct SemanticModelImportOptions {
    pub model_key: String,
    pub provider: String,
    pub dims: i64,
    pub distance_metric: String,
    pub model_path: String,
    pub model_sha256: Option<String>,
    pub license: Option<String>,
    pub quantization: Option<String>,
    pub document_instruction: Option<String>,
    pub query_instruction: Option<String>,
    pub metadata_json: Option<String>,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone, PartialEq, Eq, serde::Serialize)]
pub struct SemanticRerankerModelSummary {
    pub id: i64,
    pub model_key: String,
    pub provider: String,
    pub model_path: Option<String>,
    pub model_sha256: Option<String>,
    pub license: Option<String>,
    pub quantization: Option<String>,
    pub metadata_json: String,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct SemanticRerankerModelImportOptions {
    pub model_key: String,
    pub provider: String,
    pub model_path: String,
    pub model_sha256: Option<String>,
    pub license: Option<String>,
    pub quantization: Option<String>,
    pub metadata_json: Option<String>,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone, PartialEq, Eq, serde::Serialize)]
pub struct SemanticIndexBuildSummary {
    pub profile_id: i64,
    pub profile_key: String,
    pub segments_seen: usize,
    pub docs_written: usize,
    pub docs_skipped: usize,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone, PartialEq, Eq, serde::Serialize)]
pub struct SemanticEmbeddingIndexSummary {
    pub profile_id: i64,
    pub profile_key: String,
    pub docs_seen: usize,
    pub embeddings_written: usize,
    pub embeddings_skipped: usize,
    pub embeddings_failed: usize,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone, PartialEq, Eq, serde::Serialize)]
pub struct SemanticEmbeddingIndexProgress {
    pub docs_seen: usize,
    pub docs_processed: usize,
    pub embeddings_written: usize,
    pub embeddings_skipped: usize,
    pub embeddings_failed: usize,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone, PartialEq, Eq, serde::Serialize)]
pub struct SemanticVectorRebuildSummary {
    pub profile_id: i64,
    pub profile_key: String,
    pub embeddings_seen: usize,
    pub vector_rows_indexed: usize,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone, PartialEq, Eq, serde::Serialize)]
pub struct SemanticVectorIndexProgress {
    pub embeddings_seen: usize,
    pub embeddings_processed: usize,
    pub vector_rows_indexed: usize,
    pub vector_rows_skipped: usize,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct SemanticGeneratedFieldsUpdate {
    pub segment_id: SegmentId,
    pub generated_keywords: Option<String>,
    pub generated_summary: Option<String>,
    pub generator_model_key: String,
    pub generator_prompt_version: String,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone, PartialEq, Eq, serde::Serialize)]
pub struct SemanticGeneratedFieldsSummary {
    pub profile_id: i64,
    pub profile_key: String,
    pub docs_seen: usize,
    pub docs_updated: usize,
}

#[derive(Debug, Clone)]
struct SpeakerAliasResolution {
    speaker_id: SpeakerId,
    matched_alias: String,
    confidence: f32,
    source: String,
    scope_kind: String,
    scope_id: Option<String>,
}

#[derive(Debug, Clone)]
struct CueForSpeakerRebuild {
    cue_id: fim_core::CueId,
    media_id: MediaId,
    track_id: TrackId,
    start_ms: TimeMs,
    end_ms: TimeMs,
    local_speaker_label: String,
}

#[derive(Debug, Clone)]
struct SpeakerTurnForAssignment {
    id: SpeakerTurnId,
    track_id: Option<TrackId>,
    start_ms: TimeMs,
    end_ms: TimeMs,
    speaker_id: Option<SpeakerId>,
    confidence: f32,
}

#[derive(Debug, Clone)]
struct SpeakerAssignmentRow {
    speaker_id: Option<SpeakerId>,
    local_speaker_label: String,
    overlap_ms: i64,
    confidence: f32,
}

#[derive(Debug, Clone)]
struct SpeakerAggregate {
    speaker_id: Option<SpeakerId>,
    local_speaker_label: String,
    overlap_ms: i64,
    weighted_confidence: f32,
}

#[derive(Debug, serde::Deserialize)]
struct DiarizationImportJson {
    model_key: Option<String>,
    turns: Vec<DiarizationTurnJson>,
}

#[derive(Debug, serde::Deserialize)]
struct DiarizationTurnJson {
    start_ms: Option<i64>,
    end_ms: Option<i64>,
    start: Option<f64>,
    end: Option<f64>,
    speaker: String,
    confidence: Option<f32>,
}

impl DiarizationTurnJson {
    fn time_range_ms(&self) -> Result<(i64, i64)> {
        let start_ms = self
            .start_ms
            .or_else(|| self.start.map(|value| (value * 1000.0).round() as i64))
            .context("speaker turn missing start_ms or start")?;
        let end_ms = self
            .end_ms
            .or_else(|| self.end.map(|value| (value * 1000.0).round() as i64))
            .context("speaker turn missing end_ms or end")?;
        if end_ms <= start_ms {
            bail!("speaker turn end must be after start");
        }
        Ok((start_ms, end_ms))
    }
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone)]
struct SemanticProfileForBuild {
    id: i64,
    profile_key: String,
    embedding_model_key: String,
    embedding_provider: String,
    embedding_model_path: Option<String>,
    embedding_model_metadata_json: String,
    dims: i64,
    distance_metric: String,
    reranker_model_key: Option<String>,
    reranker_provider: Option<String>,
    reranker_model_path: Option<String>,
    reranker_model_metadata_json: Option<String>,
    vector_backend: String,
    document_instruction: Option<String>,
    retrieval_doc_version: String,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone)]
struct RetrievalDocForEmbedding {
    segment_id: SegmentId,
    retrieval_text: String,
    retrieval_text_sha256: String,
    embedding_status: Option<String>,
    existing_embedding_count: i64,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone)]
struct SemanticVectorForIndex {
    segment_id: SegmentId,
    dims: i64,
    vector: Vec<u8>,
    retrieval_text_sha256: String,
    vector_status: Option<String>,
    existing_current_vector_count: i64,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone)]
struct SemanticVectorCandidate {
    segment_id: SegmentId,
    media_id: MediaId,
    track_id: TrackId,
    title: String,
    author: Option<String>,
    start_ms: TimeMs,
    end_ms: TimeMs,
    segment_text: String,
    source_kind: String,
    source_id: Option<String>,
    source_url: Option<String>,
    collection_titles: Vec<String>,
    vector: Vec<u8>,
    similarity: f32,
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone)]
struct HybridSearchCandidate {
    result: SearchResult,
    ranks: CandidateRanks,
    vector_similarity: Option<f32>,
    fusion_score: f32,
}

#[derive(Debug, Clone)]
struct ChapterMatch {
    title: String,
    start_ms: TimeMs,
    open_url: Option<String>,
}

#[derive(Debug, Clone)]
struct PlannedLexicalProbe {
    fts_query: String,
    refine_terms: Vec<String>,
    source: PlannedLexicalProbeSource,
    label: &'static str,
}

#[derive(Debug, Clone, Copy)]
enum PlannedLexicalProbeSource {
    Phrase,
    Terms,
}

#[cfg(feature = "semantic")]
type SegmentContextEvidenceRow = (
    MediaId,
    String,
    TimeMs,
    TimeMs,
    String,
    Option<String>,
    Option<String>,
    Vec<String>,
);

impl Database {
    pub fn open(path: &Path) -> Result<Self> {
        if let Some(parent) = path.parent() {
            std::fs::create_dir_all(parent)
                .with_context(|| format!("creating database directory {}", parent.display()))?;
        }

        let conn = Connection::open(path)
            .with_context(|| format!("opening SQLite database {}", path.display()))?;
        configure_connection(&conn)?;
        let database = Self { conn };
        database.migrate()?;
        Ok(database)
    }

    pub fn open_in_memory() -> Result<Self> {
        let conn = Connection::open_in_memory().context("opening in-memory SQLite database")?;
        configure_connection(&conn)?;
        let database = Self { conn };
        database.migrate()?;
        Ok(database)
    }

    pub fn migrate(&self) -> Result<()> {
        self.conn
            .execute_batch(MIGRATION_V1)
            .context("applying database schema")?;
        Ok(())
    }

    pub fn upsert_media(&self, input: &NewMediaItem) -> Result<MediaId> {
        if let Some(source_id) = &input.source_id {
            if let Some(id) = self.find_media_by_source(&input.source_kind, source_id)? {
                self.conn.execute(
                    "UPDATE media_item
                     SET source_url = ?2,
                         canonical_url = ?3,
                         local_path = ?4,
                         content_hash = ?5,
                         title = ?6,
                         author = ?7,
                         duration_ms = ?8,
                         thumbnail_url = ?9,
                         metadata_json = ?10,
                         updated_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now')
                     WHERE id = ?1",
                    params![
                        id.0,
                        input.source_url,
                        input.canonical_url,
                        input.local_path,
                        input.content_hash,
                        input.title,
                        input.author,
                        input.duration_ms.map(|value| value.0),
                        input.thumbnail_url,
                        input.metadata_json,
                    ],
                )?;
                self.replace_media_chapters_from_metadata(id, &input.metadata_json)?;
                return Ok(id);
            }
        }

        self.conn.execute(
            "INSERT INTO media_item
             (source_kind, source_id, source_url, canonical_url, local_path, content_hash,
              title, author, duration_ms, thumbnail_url, metadata_json)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11)",
            params![
                input.source_kind,
                input.source_id,
                input.source_url,
                input.canonical_url,
                input.local_path,
                input.content_hash,
                input.title,
                input.author,
                input.duration_ms.map(|value| value.0),
                input.thumbnail_url,
                input.metadata_json,
            ],
        )?;

        let media_id = MediaId(self.conn.last_insert_rowid());
        self.replace_media_chapters_from_metadata(media_id, &input.metadata_json)?;
        Ok(media_id)
    }

    pub fn find_media_by_source(
        &self,
        source_kind: &str,
        source_id: &str,
    ) -> Result<Option<MediaId>> {
        self.conn
            .query_row(
                "SELECT id FROM media_item WHERE source_kind = ?1 AND source_id = ?2",
                params![source_kind, source_id],
                |row| row.get::<_, i64>(0).map(MediaId),
            )
            .optional()
            .context("looking up media by source")
    }

    pub fn record_search_feedback(&self, feedback: &SearchFeedback) -> Result<i64> {
        if feedback.query.trim().is_empty() {
            bail!("search feedback query cannot be empty");
        }
        if feedback.metadata_json.trim().is_empty() {
            bail!("search feedback metadata_json cannot be empty");
        }
        self.conn.execute(
            "INSERT INTO search_feedback
             (query, segment_id, media_id, action, source, metadata_json)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6)",
            params![
                feedback.query.trim(),
                feedback.segment_id.map(|id| id.0),
                feedback.media_id.map(|id| id.0),
                feedback.action,
                feedback.source,
                feedback.metadata_json,
            ],
        )?;
        Ok(self.conn.last_insert_rowid())
    }

    pub fn upsert_speaker(&self, input: &NewSpeaker) -> Result<SpeakerId> {
        let display_name = input.display_name.trim();
        if display_name.is_empty() {
            bail!("speaker display_name cannot be empty");
        }
        if input.metadata_json.trim().is_empty() {
            bail!("speaker metadata_json cannot be empty");
        }

        let existing_id = if let Some(canonical_name) = input
            .canonical_name
            .as_deref()
            .map(str::trim)
            .filter(|value| !value.is_empty())
        {
            self.conn
                .query_row(
                    "SELECT id
                     FROM speaker
                     WHERE lower(COALESCE(canonical_name, display_name)) = lower(?1)
                     ORDER BY id
                     LIMIT 1",
                    params![canonical_name],
                    |row| row.get::<_, i64>(0).map(SpeakerId),
                )
                .optional()?
        } else {
            self.conn
                .query_row(
                    "SELECT id
                     FROM speaker
                     WHERE lower(display_name) = lower(?1)
                     ORDER BY id
                     LIMIT 1",
                    params![display_name],
                    |row| row.get::<_, i64>(0).map(SpeakerId),
                )
                .optional()?
        };

        if let Some(id) = existing_id {
            self.conn.execute(
                "UPDATE speaker
                 SET display_name = ?2,
                     canonical_name = ?3,
                     metadata_json = ?4,
                     updated_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now')
                 WHERE id = ?1",
                params![
                    id.0,
                    display_name,
                    input.canonical_name.as_deref().map(str::trim),
                    input.metadata_json,
                ],
            )?;
            return Ok(id);
        }

        self.conn.execute(
            "INSERT INTO speaker (display_name, canonical_name, metadata_json)
             VALUES (?1, ?2, ?3)",
            params![
                display_name,
                input.canonical_name.as_deref().map(str::trim),
                input.metadata_json,
            ],
        )?;
        Ok(SpeakerId(self.conn.last_insert_rowid()))
    }

    pub fn list_speakers(&self) -> Result<Vec<SpeakerSummary>> {
        let mut statement = self.conn.prepare(
            "SELECT id, display_name, canonical_name, metadata_json
             FROM speaker
             ORDER BY lower(display_name), id",
        )?;
        let rows = statement.query_map([], |row| {
            Ok(SpeakerSummary {
                id: SpeakerId(row.get(0)?),
                display_name: row.get(1)?,
                canonical_name: row.get(2)?,
                aliases: Vec::new(),
                metadata_json: row.get(3)?,
            })
        })?;
        let mut speakers = rows
            .collect::<rusqlite::Result<Vec<_>>>()
            .context("listing speakers")?;

        for speaker in &mut speakers {
            speaker.aliases = self.aliases_for_speaker(speaker.id)?;
        }
        Ok(speakers)
    }

    pub fn upsert_speaker_alias(&self, input: &NewSpeakerAlias) -> Result<i64> {
        validate_scope_kind(&input.scope_kind)?;
        validate_alias_source(&input.source)?;
        validate_confidence(input.confidence)?;
        let alias = input.alias.trim();
        if alias.is_empty() {
            bail!("speaker alias cannot be empty");
        }
        if input.metadata_json.trim().is_empty() {
            bail!("speaker alias metadata_json cannot be empty");
        }
        let normalized_alias = normalize_speaker_alias(alias);
        if normalized_alias.is_empty() {
            bail!("speaker alias must contain searchable text");
        }
        let scope_id = normalized_scope_id(&input.scope_kind, input.scope_id.as_deref());
        let scope_key = scope_id.as_deref().unwrap_or("");
        let existing_id = self
            .conn
            .query_row(
                "SELECT id
                 FROM speaker_alias
                 WHERE normalized_alias = ?1
                   AND scope_kind = ?2
                   AND COALESCE(scope_id, '') = ?3
                 LIMIT 1",
                params![normalized_alias, input.scope_kind, scope_key],
                |row| row.get::<_, i64>(0),
            )
            .optional()?;

        if let Some(id) = existing_id {
            self.conn.execute(
                "UPDATE speaker_alias
                 SET speaker_id = ?2,
                     alias = ?3,
                     confidence = ?4,
                     source = ?5,
                     metadata_json = ?6
                 WHERE id = ?1",
                params![
                    id,
                    input.speaker_id.0,
                    alias,
                    input.confidence,
                    input.source,
                    input.metadata_json,
                ],
            )?;
            return Ok(id);
        }

        self.conn.execute(
            "INSERT INTO speaker_alias
             (speaker_id, alias, normalized_alias, scope_kind, scope_id, confidence, source, metadata_json)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8)",
            params![
                input.speaker_id.0,
                alias,
                normalized_alias,
                input.scope_kind,
                scope_id,
                input.confidence,
                input.source,
                input.metadata_json,
            ],
        )?;
        Ok(self.conn.last_insert_rowid())
    }

    pub fn add_media_speaker_hint(&self, input: &NewMediaSpeakerHint) -> Result<i64> {
        validate_hint_role(&input.role)?;
        validate_alias_source(&input.source)?;
        validate_confidence(input.confidence)?;
        if input.metadata_json.trim().is_empty() {
            bail!("media speaker hint metadata_json cannot be empty");
        }
        self.conn.execute(
            "INSERT INTO media_speaker_hint
             (media_id, speaker_id, role, confidence, source, metadata_json)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6)
             ON CONFLICT(media_id, speaker_id, role, source) DO UPDATE SET
               confidence = excluded.confidence,
               metadata_json = excluded.metadata_json",
            params![
                input.media_id.0,
                input.speaker_id.0,
                input.role,
                input.confidence,
                input.source,
                input.metadata_json,
            ],
        )?;
        self.conn
            .query_row(
                "SELECT id
             FROM media_speaker_hint
             WHERE media_id = ?1 AND speaker_id = ?2 AND role = ?3 AND source = ?4",
                params![
                    input.media_id.0,
                    input.speaker_id.0,
                    input.role,
                    input.source,
                ],
                |row| row.get(0),
            )
            .context("loading media speaker hint id")
    }

    pub fn add_collection_speaker_hint(&self, input: &NewCollectionSpeakerHint) -> Result<i64> {
        validate_hint_role(&input.role)?;
        validate_alias_source(&input.source)?;
        validate_confidence(input.confidence)?;
        if input.metadata_json.trim().is_empty() {
            bail!("collection speaker hint metadata_json cannot be empty");
        }
        self.conn.execute(
            "INSERT INTO collection_speaker_hint
             (collection_id, speaker_id, role, confidence, source, metadata_json)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6)
             ON CONFLICT(collection_id, speaker_id, role, source) DO UPDATE SET
               confidence = excluded.confidence,
               metadata_json = excluded.metadata_json",
            params![
                input.collection_id.0,
                input.speaker_id.0,
                input.role,
                input.confidence,
                input.source,
                input.metadata_json,
            ],
        )?;
        self.conn
            .query_row(
                "SELECT id
             FROM collection_speaker_hint
             WHERE collection_id = ?1 AND speaker_id = ?2 AND role = ?3 AND source = ?4",
                params![
                    input.collection_id.0,
                    input.speaker_id.0,
                    input.role,
                    input.source,
                ],
                |row| row.get(0),
            )
            .context("loading collection speaker hint id")
    }

    pub fn speaker_diagnostics(&self) -> Result<SpeakerDiagnostics> {
        Ok(SpeakerDiagnostics {
            speaker_count: self.table_count("speaker")?,
            speaker_alias_count: self.table_count("speaker_alias")?,
            speaker_turn_count: self.table_count("speaker_turn")?,
            media_speaker_hint_count: self.table_count("media_speaker_hint")?,
            collection_speaker_hint_count: self.table_count("collection_speaker_hint")?,
            segment_speaker_summary_count: self.table_count("segment_speaker_summary")?,
            vtt_voice_tag_cue_count: self.vtt_voice_tag_cue_count()?,
        })
    }

    pub fn resolve_speaker_constraint(
        &self,
        constraints: &[String],
        media_id: Option<MediaId>,
        collection_id: Option<CollectionId>,
    ) -> Result<Vec<ResolvedSpeakerConstraint>> {
        Ok(self
            .resolve_speaker_constraint_candidates(constraints, media_id, collection_id)?
            .into_iter()
            .map(|resolved| ResolvedSpeakerConstraint {
                speaker_id: resolved.speaker_id,
                matched_alias: resolved.matched_alias,
                confidence: resolved.confidence,
                source: resolved.source,
                scope_kind: resolved.scope_kind,
                scope_id: resolved.scope_id,
            })
            .collect())
    }

    pub fn segment_speaker_match(
        &self,
        segment_id: SegmentId,
        constraints: &[String],
    ) -> Result<Option<SpeakerSourceMatch>> {
        if constraints.is_empty() {
            return Ok(None);
        }
        let (media_id, track_id, start_ms, end_ms): (MediaId, TrackId, TimeMs, TimeMs) =
            self.conn.query_row(
                "SELECT media_id, track_id, start_ms, end_ms
                 FROM segment
                 WHERE id = ?1",
                params![segment_id.0],
                |row| {
                    Ok((
                        MediaId(row.get(0)?),
                        TrackId(row.get(1)?),
                        TimeMs(row.get(2)?),
                        TimeMs(row.get(3)?),
                    ))
                },
            )?;

        if let Some(summary_match) = self.segment_summary_match(segment_id, constraints)? {
            return Ok(Some(summary_match));
        }
        if let Some(turn_match) =
            self.overlapping_speaker_turn_match(media_id, track_id, start_ms, end_ms, constraints)?
        {
            return Ok(Some(turn_match));
        }
        if let Some(raw_vtt_match) = self.segment_raw_vtt_match(segment_id, constraints)? {
            return Ok(Some(raw_vtt_match));
        }
        Ok(None)
    }

    pub fn media_source_match(
        &self,
        media_id: MediaId,
        constraints: &[String],
    ) -> Result<Option<SpeakerSourceMatch>> {
        if constraints.is_empty() {
            return Ok(None);
        }
        if let Some(hint_match) = self.media_hint_match(media_id, constraints)? {
            return Ok(Some(hint_match));
        }
        if let Some(hint_match) = self.collection_hint_match_for_media(media_id, constraints)? {
            return Ok(Some(hint_match));
        }
        if self.media_matches_speaker_constraint(media_id, constraints)? {
            return Ok(Some(SpeakerSourceMatch {
                matched: true,
                speaker_id: None,
                matched_label: constraints.join(", "),
                confidence: 0.25,
                source: "title_author_collection".to_string(),
                scope: "media".to_string(),
            }));
        }
        Ok(None)
    }

    pub fn speaker_turns_for_media(&self, media_id: MediaId) -> Result<Vec<SpeakerTurnSummary>> {
        let mut statement = self.conn.prepare(
            "SELECT
               speaker_turn.id,
               speaker_turn.media_id,
               speaker_turn.track_id,
               speaker_turn.start_ms,
               speaker_turn.end_ms,
               speaker_turn.local_speaker_label,
               speaker_turn.speaker_id,
               speaker.display_name,
               speaker_turn.confidence,
               speaker_turn.source,
               speaker_turn.model_key,
               speaker_turn.metadata_json
             FROM speaker_turn
             LEFT JOIN speaker ON speaker.id = speaker_turn.speaker_id
             WHERE speaker_turn.media_id = ?1
             ORDER BY speaker_turn.start_ms, speaker_turn.end_ms, speaker_turn.id",
        )?;
        let rows = statement.query_map(params![media_id.0], speaker_turn_summary_from_row)?;
        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("loading speaker turns for media")
    }

    pub fn speaker_turns_for_segment(
        &self,
        segment_id: SegmentId,
    ) -> Result<Vec<SpeakerTurnSummary>> {
        let mut statement = self.conn.prepare(
            "SELECT DISTINCT
               speaker_turn.id,
               speaker_turn.media_id,
               speaker_turn.track_id,
               speaker_turn.start_ms,
               speaker_turn.end_ms,
               speaker_turn.local_speaker_label,
               speaker_turn.speaker_id,
               speaker.display_name,
               speaker_turn.confidence,
               speaker_turn.source,
               speaker_turn.model_key,
               speaker_turn.metadata_json
             FROM segment
             JOIN speaker_turn
               ON speaker_turn.media_id = segment.media_id
              AND (speaker_turn.track_id IS NULL OR speaker_turn.track_id = segment.track_id)
              AND speaker_turn.end_ms > segment.start_ms
              AND speaker_turn.start_ms < segment.end_ms
             LEFT JOIN speaker ON speaker.id = speaker_turn.speaker_id
             WHERE segment.id = ?1
             ORDER BY speaker_turn.start_ms, speaker_turn.end_ms, speaker_turn.id",
        )?;
        let rows = statement.query_map(params![segment_id.0], speaker_turn_summary_from_row)?;
        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("loading speaker turns for segment")
    }

    pub fn segment_speaker_summary(
        &self,
        segment_id: SegmentId,
    ) -> Result<Option<SegmentSpeakerSummary>> {
        self.conn
            .query_row(
                "SELECT
                   segment_id,
                   primary_speaker_id,
                   primary_local_speaker_label,
                   speaker_count,
                   confidence,
                   metadata_json
                 FROM segment_speaker_summary
                 WHERE segment_id = ?1",
                params![segment_id.0],
                |row| {
                    Ok(SegmentSpeakerSummary {
                        segment_id: SegmentId(row.get(0)?),
                        primary_speaker_id: row.get::<_, Option<i64>>(1)?.map(SpeakerId),
                        primary_local_speaker_label: row.get(2)?,
                        speaker_count: row.get(3)?,
                        confidence: row.get::<_, f64>(4)? as f32,
                        metadata_json: row.get(5)?,
                    })
                },
            )
            .optional()
            .context("loading segment speaker summary")
    }

    pub fn upsert_metadata_source_identity_for_media(
        &self,
        media_id: MediaId,
        label: &str,
        scope_kind: &str,
        scope_id: Option<&str>,
        confidence: f32,
        metadata_json: String,
    ) -> Result<Option<SpeakerId>> {
        let label = label.trim();
        if label.is_empty() {
            return Ok(None);
        }
        let speaker_id = self.upsert_speaker(&NewSpeaker {
            display_name: label.to_string(),
            canonical_name: Some(label.to_string()),
            metadata_json: metadata_json.clone(),
        })?;
        self.upsert_speaker_alias(&NewSpeakerAlias {
            speaker_id,
            alias: label.to_string(),
            scope_kind: scope_kind.to_string(),
            scope_id: scope_id.map(str::to_string),
            confidence,
            source: "metadata".to_string(),
            metadata_json: metadata_json.clone(),
        })?;
        self.add_media_speaker_hint(&NewMediaSpeakerHint {
            media_id,
            speaker_id,
            role: "source".to_string(),
            confidence,
            source: "metadata".to_string(),
            metadata_json,
        })?;
        Ok(Some(speaker_id))
    }

    pub fn upsert_metadata_source_identity_for_collection(
        &self,
        collection_id: CollectionId,
        label: &str,
        scope_kind: &str,
        scope_id: Option<&str>,
        confidence: f32,
        metadata_json: String,
    ) -> Result<Option<SpeakerId>> {
        let label = label.trim();
        if label.is_empty() {
            return Ok(None);
        }
        let speaker_id = self.upsert_speaker(&NewSpeaker {
            display_name: label.to_string(),
            canonical_name: Some(label.to_string()),
            metadata_json: metadata_json.clone(),
        })?;
        self.upsert_speaker_alias(&NewSpeakerAlias {
            speaker_id,
            alias: label.to_string(),
            scope_kind: scope_kind.to_string(),
            scope_id: scope_id.map(str::to_string),
            confidence,
            source: "metadata".to_string(),
            metadata_json: metadata_json.clone(),
        })?;
        self.add_collection_speaker_hint(&NewCollectionSpeakerHint {
            collection_id,
            speaker_id,
            role: "source".to_string(),
            confidence,
            source: "metadata".to_string(),
            metadata_json,
        })?;
        Ok(Some(speaker_id))
    }

    pub fn rebuild_vtt_speaker_turns(
        &mut self,
        media_id: Option<MediaId>,
    ) -> Result<SpeakerRebuildSummary> {
        let media_ids = self.media_ids_for_optional_scope(media_id)?;
        let mut summary = SpeakerRebuildSummary {
            media_seen: media_ids.len(),
            ..SpeakerRebuildSummary::default()
        };

        for media_id in media_ids {
            summary.cue_assignments_deleted += self
                .count_cue_assignments_for_media_and_turn_source(media_id, "vtt_voice_tag", None)?;
            let turns_deleted = self.conn.execute(
                "DELETE FROM speaker_turn
                 WHERE media_id = ?1 AND source = 'vtt_voice_tag'",
                params![media_id.0],
            )?;
            summary.turns_deleted += turns_deleted;

            let cues = self.vtt_speaker_cues_for_media(media_id)?;
            let merged_turns = self.merged_vtt_turns(cues)?;
            for turn in merged_turns {
                self.insert_speaker_turn(&turn)?;
                summary.turns_written += 1;
            }
            let assignment_summary = self.rebuild_cue_speaker_assignments(media_id)?;
            summary.cue_assignments_deleted += assignment_summary.cue_assignments_deleted;
            summary.cue_assignments_written += assignment_summary.cue_assignments_written;
            let segment_summary = self.rebuild_segment_speaker_summaries(media_id)?;
            summary.segment_summaries_deleted += segment_summary.segment_summaries_deleted;
            summary.segment_summaries_written += segment_summary.segment_summaries_written;
        }

        Ok(summary)
    }

    pub fn import_speaker_turns_json(
        &mut self,
        media_id: MediaId,
        json_text: &str,
        source: &str,
        model_key: Option<&str>,
    ) -> Result<SpeakerRebuildSummary> {
        let input: DiarizationImportJson =
            serde_json::from_str(json_text).context("parsing speaker turns JSON")?;
        let model_key = model_key
            .map(str::to_string)
            .or(input.model_key)
            .filter(|value| !value.trim().is_empty());
        let mut turns = Vec::with_capacity(input.turns.len());
        for turn in input.turns {
            let (start_ms, end_ms) = turn.time_range_ms()?;
            let label = turn.speaker.trim();
            if label.is_empty() {
                bail!("speaker turn speaker label cannot be empty");
            }
            turns.push(SpeakerTurnDraft {
                media_id,
                track_id: None,
                start_ms: TimeMs(start_ms),
                end_ms: TimeMs(end_ms),
                local_speaker_label: label.to_string(),
                speaker_id: None,
                confidence: turn.confidence.unwrap_or(0.75),
                source: source.to_string(),
                model_key: model_key.clone(),
                metadata_json: "{}".to_string(),
            });
        }
        self.import_speaker_turns(media_id, source, model_key.as_deref(), &turns)
    }

    pub fn import_speaker_turns(
        &mut self,
        media_id: MediaId,
        source: &str,
        model_key: Option<&str>,
        turns: &[SpeakerTurnDraft],
    ) -> Result<SpeakerRebuildSummary> {
        validate_speaker_turn_source(source)?;
        let mut summary = SpeakerRebuildSummary {
            media_seen: 1,
            ..SpeakerRebuildSummary::default()
        };
        summary.cue_assignments_deleted +=
            self.count_cue_assignments_for_media_and_turn_source(media_id, source, model_key)?;
        let turns_deleted = if let Some(model_key) = model_key {
            self.conn.execute(
                "DELETE FROM speaker_turn
                 WHERE media_id = ?1 AND source = ?2 AND model_key = ?3",
                params![media_id.0, source, model_key],
            )?
        } else {
            self.conn.execute(
                "DELETE FROM speaker_turn
                 WHERE media_id = ?1 AND source = ?2 AND model_key IS NULL",
                params![media_id.0, source],
            )?
        };
        summary.turns_deleted += turns_deleted;

        for turn in turns {
            if turn.media_id != media_id {
                bail!("speaker turn media_id does not match import media");
            }
            let mut turn = turn.clone();
            turn.source = source.to_string();
            turn.model_key = model_key.map(str::to_string);
            if turn.speaker_id.is_none() {
                turn.speaker_id =
                    self.resolve_best_speaker_id(&turn.local_speaker_label, Some(media_id), None)?;
            }
            self.insert_speaker_turn(&turn)?;
            summary.turns_written += 1;
        }
        let assignment_summary = self.rebuild_cue_speaker_assignments(media_id)?;
        summary.cue_assignments_deleted += assignment_summary.cue_assignments_deleted;
        summary.cue_assignments_written += assignment_summary.cue_assignments_written;
        let segment_summary = self.rebuild_segment_speaker_summaries(media_id)?;
        summary.segment_summaries_deleted += segment_summary.segment_summaries_deleted;
        summary.segment_summaries_written += segment_summary.segment_summaries_written;
        Ok(summary)
    }

    pub fn rebuild_cue_speaker_assignments(
        &mut self,
        media_id: MediaId,
    ) -> Result<SpeakerRebuildSummary> {
        let cue_assignments_deleted = self.conn.execute(
            "DELETE FROM cue_speaker_assignment
             WHERE cue_id IN (
               SELECT cue.id
               FROM cue
               JOIN text_track ON text_track.id = cue.track_id
               WHERE text_track.media_id = ?1
             )",
            params![media_id.0],
        )?;
        let cues = self.cues_for_media(media_id)?;
        let turns = self.assignment_turns_for_media(media_id)?;
        let mut cue_assignments_written = 0usize;

        for cue in cues {
            let cue_duration = (cue.end_ms.0 - cue.start_ms.0).max(1) as f32;
            for turn in &turns {
                if let Some(turn_track_id) = turn.track_id {
                    if turn_track_id != cue.track_id {
                        continue;
                    }
                }
                let overlap_ms = overlap_ms(cue.start_ms, cue.end_ms, turn.start_ms, turn.end_ms);
                if overlap_ms <= 0 {
                    continue;
                }
                let overlap_ratio = (overlap_ms as f32 / cue_duration).clamp(0.0, 1.0);
                if overlap_ms < 250 && overlap_ratio < 0.25 {
                    continue;
                }
                let confidence = (turn.confidence * overlap_ratio).clamp(0.0, 1.0);
                self.conn.execute(
                    "INSERT INTO cue_speaker_assignment
                     (cue_id, speaker_turn_id, speaker_id, overlap_ms, confidence)
                     VALUES (?1, ?2, ?3, ?4, ?5)
                     ON CONFLICT(cue_id, speaker_turn_id) DO UPDATE SET
                       speaker_id = excluded.speaker_id,
                       overlap_ms = excluded.overlap_ms,
                       confidence = excluded.confidence",
                    params![
                        cue.cue_id.0,
                        turn.id.0,
                        turn.speaker_id.map(|id| id.0),
                        overlap_ms,
                        confidence,
                    ],
                )?;
                cue_assignments_written += 1;
            }
        }

        Ok(SpeakerRebuildSummary {
            media_seen: 1,
            cue_assignments_deleted,
            cue_assignments_written,
            ..SpeakerRebuildSummary::default()
        })
    }

    pub fn rebuild_segment_speaker_summaries(
        &mut self,
        media_id: MediaId,
    ) -> Result<SpeakerRebuildSummary> {
        let segment_summaries_deleted = self.conn.execute(
            "DELETE FROM segment_speaker_summary
             WHERE segment_id IN (
               SELECT id FROM segment WHERE media_id = ?1
             )",
            params![media_id.0],
        )?;
        let segment_ids = self.segment_ids_for_media(media_id)?;
        let mut segment_summaries_written = 0usize;
        for segment_id in segment_ids {
            let assignments = self.segment_speaker_assignment_rows(segment_id)?;
            if assignments.is_empty() {
                continue;
            }
            let total_overlap: i64 = assignments
                .iter()
                .map(|assignment| assignment.overlap_ms)
                .sum();
            if total_overlap <= 0 {
                continue;
            }
            let mut aggregates: Vec<SpeakerAggregate> = Vec::new();
            for assignment in assignments {
                if let Some(existing) = aggregates.iter_mut().find(|aggregate| {
                    aggregate.speaker_id == assignment.speaker_id
                        && aggregate.local_speaker_label == assignment.local_speaker_label
                }) {
                    existing.overlap_ms += assignment.overlap_ms;
                    existing.weighted_confidence +=
                        assignment.confidence * assignment.overlap_ms as f32;
                } else {
                    aggregates.push(SpeakerAggregate {
                        speaker_id: assignment.speaker_id,
                        local_speaker_label: assignment.local_speaker_label,
                        overlap_ms: assignment.overlap_ms,
                        weighted_confidence: assignment.confidence * assignment.overlap_ms as f32,
                    });
                }
            }
            aggregates.sort_by(|left, right| {
                right
                    .overlap_ms
                    .cmp(&left.overlap_ms)
                    .then_with(|| left.local_speaker_label.cmp(&right.local_speaker_label))
            });
            let primary = aggregates.first().expect("non-empty aggregates");
            let primary_share = primary.overlap_ms as f32 / total_overlap as f32;
            let average_confidence = if primary.overlap_ms > 0 {
                primary.weighted_confidence / primary.overlap_ms as f32
            } else {
                0.0
            };
            let primary_speaker_id = (primary_share >= 0.60)
                .then_some(primary.speaker_id)
                .flatten();
            let confidence = (primary_share * average_confidence).clamp(0.0, 1.0);
            let metadata_json = serde_json::json!({
                "speakers": aggregates.iter().map(|aggregate| {
                    serde_json::json!({
                        "speaker_id": aggregate.speaker_id.map(|id| id.0),
                        "local_speaker_label": aggregate.local_speaker_label,
                        "overlap_ms": aggregate.overlap_ms,
                        "share": aggregate.overlap_ms as f32 / total_overlap as f32
                    })
                }).collect::<Vec<_>>()
            })
            .to_string();
            self.conn.execute(
                "INSERT INTO segment_speaker_summary
                 (segment_id, primary_speaker_id, primary_local_speaker_label,
                  speaker_count, confidence, metadata_json)
                 VALUES (?1, ?2, ?3, ?4, ?5, ?6)",
                params![
                    segment_id.0,
                    primary_speaker_id.map(|id| id.0),
                    primary.local_speaker_label,
                    aggregates.len() as i64,
                    confidence,
                    metadata_json,
                ],
            )?;
            segment_summaries_written += 1;
        }

        Ok(SpeakerRebuildSummary {
            media_seen: 1,
            segment_summaries_deleted,
            segment_summaries_written,
            ..SpeakerRebuildSummary::default()
        })
    }

    fn aliases_for_speaker(&self, speaker_id: SpeakerId) -> Result<Vec<String>> {
        let mut statement = self.conn.prepare(
            "SELECT alias
             FROM speaker_alias
             WHERE speaker_id = ?1
             ORDER BY scope_kind, alias",
        )?;
        let rows = statement.query_map(params![speaker_id.0], |row| row.get::<_, String>(0))?;
        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("loading speaker aliases")
    }

    fn resolve_speaker_constraint_candidates(
        &self,
        constraints: &[String],
        media_id: Option<MediaId>,
        collection_id: Option<CollectionId>,
    ) -> Result<Vec<SpeakerAliasResolution>> {
        let mut resolved = Vec::new();
        for constraint in constraints {
            let normalized = normalize_speaker_alias(constraint);
            if normalized.is_empty() {
                continue;
            }
            if let Some(media_id) = media_id {
                self.push_alias_resolutions_for_scope(
                    &mut resolved,
                    &normalized,
                    "media",
                    Some(&media_id.0.to_string()),
                )?;
            }

            let mut collection_ids = Vec::new();
            if let Some(collection_id) = collection_id {
                collection_ids.push(collection_id);
            }
            if let Some(media_id) = media_id {
                for id in self.collection_ids_for_media(media_id)? {
                    if !collection_ids.contains(&id) {
                        collection_ids.push(id);
                    }
                }
            }
            for collection_id in collection_ids {
                self.push_alias_resolutions_for_scope(
                    &mut resolved,
                    &normalized,
                    "collection",
                    Some(&collection_id.0.to_string()),
                )?;
            }

            if let Some(media_id) = media_id {
                for channel_scope_id in self.media_channel_scope_ids(media_id)? {
                    self.push_alias_resolutions_for_scope(
                        &mut resolved,
                        &normalized,
                        "channel",
                        Some(&channel_scope_id),
                    )?;
                }
            }

            self.push_alias_resolutions_for_scope(&mut resolved, &normalized, "global", None)?;
        }
        dedupe_alias_resolutions(&mut resolved);
        Ok(resolved)
    }

    fn push_alias_resolutions_for_scope(
        &self,
        resolved: &mut Vec<SpeakerAliasResolution>,
        normalized_alias: &str,
        scope_kind: &str,
        scope_id: Option<&str>,
    ) -> Result<()> {
        let mut statement = self.conn.prepare(
            "SELECT speaker_id, alias, confidence, source, scope_kind, scope_id
             FROM speaker_alias
             WHERE normalized_alias = ?1
               AND scope_kind = ?2
               AND COALESCE(scope_id, '') = ?3
             ORDER BY confidence DESC, id",
        )?;
        let scope_key = scope_id.unwrap_or("");
        let rows =
            statement.query_map(params![normalized_alias, scope_kind, scope_key], |row| {
                Ok(SpeakerAliasResolution {
                    speaker_id: SpeakerId(row.get(0)?),
                    matched_alias: row.get(1)?,
                    confidence: row.get::<_, f64>(2)? as f32,
                    source: row.get(3)?,
                    scope_kind: row.get(4)?,
                    scope_id: row.get(5)?,
                })
            })?;
        for row in rows {
            resolved.push(row?);
        }
        Ok(())
    }

    fn resolve_best_speaker_id(
        &self,
        label: &str,
        media_id: Option<MediaId>,
        collection_id: Option<CollectionId>,
    ) -> Result<Option<SpeakerId>> {
        Ok(self
            .resolve_speaker_constraint_candidates(&[label.to_string()], media_id, collection_id)?
            .into_iter()
            .next()
            .map(|resolved| resolved.speaker_id))
    }

    fn segment_summary_match(
        &self,
        segment_id: SegmentId,
        constraints: &[String],
    ) -> Result<Option<SpeakerSourceMatch>> {
        let Some(summary) = self.segment_speaker_summary(segment_id)? else {
            return Ok(None);
        };
        if let Some(speaker_id) = summary.primary_speaker_id {
            if self.speaker_matches_constraints(speaker_id, constraints)? {
                return Ok(Some(SpeakerSourceMatch {
                    matched: true,
                    speaker_id: Some(speaker_id),
                    matched_label: summary
                        .primary_local_speaker_label
                        .unwrap_or_else(|| speaker_id.to_string()),
                    confidence: summary.confidence,
                    source: "segment_speaker_summary".to_string(),
                    scope: "segment".to_string(),
                }));
            }
        }
        if let Some(label) = summary.primary_local_speaker_label {
            if constraints
                .iter()
                .any(|constraint| normalized_contains_term(&label, constraint))
            {
                return Ok(Some(SpeakerSourceMatch {
                    matched: true,
                    speaker_id: None,
                    matched_label: label,
                    confidence: summary.confidence.min(0.75),
                    source: "segment_speaker_summary".to_string(),
                    scope: "segment".to_string(),
                }));
            }
        }
        Ok(None)
    }

    fn overlapping_speaker_turn_match(
        &self,
        media_id: MediaId,
        track_id: TrackId,
        start_ms: TimeMs,
        end_ms: TimeMs,
        constraints: &[String],
    ) -> Result<Option<SpeakerSourceMatch>> {
        let mut statement = self.conn.prepare(
            "SELECT
               id,
               local_speaker_label,
               speaker_id,
               confidence,
               source
             FROM speaker_turn
             WHERE media_id = ?1
               AND (track_id IS NULL OR track_id = ?2)
               AND end_ms > ?3
               AND start_ms < ?4
             ORDER BY confidence DESC, start_ms, id",
        )?;
        let rows = statement.query_map(
            params![media_id.0, track_id.0, start_ms.0, end_ms.0],
            |row| {
                Ok((
                    SpeakerTurnId(row.get(0)?),
                    row.get::<_, String>(1)?,
                    row.get::<_, Option<i64>>(2)?.map(SpeakerId),
                    row.get::<_, f64>(3)? as f32,
                    row.get::<_, String>(4)?,
                ))
            },
        )?;
        for row in rows {
            let (_turn_id, label, speaker_id, confidence, source) = row?;
            if let Some(speaker_id) = speaker_id {
                if self.speaker_matches_constraints(speaker_id, constraints)? {
                    return Ok(Some(SpeakerSourceMatch {
                        matched: true,
                        speaker_id: Some(speaker_id),
                        matched_label: label,
                        confidence,
                        source: if source == "vtt_voice_tag" {
                            "vtt_voice_tag".to_string()
                        } else {
                            "speaker_turn".to_string()
                        },
                        scope: "segment".to_string(),
                    }));
                }
            }
            if constraints
                .iter()
                .any(|constraint| normalized_contains_term(&label, constraint))
            {
                return Ok(Some(SpeakerSourceMatch {
                    matched: true,
                    speaker_id,
                    matched_label: label,
                    confidence: confidence.min(0.75),
                    source: if source == "vtt_voice_tag" {
                        "vtt_voice_tag".to_string()
                    } else {
                        "speaker_turn".to_string()
                    },
                    scope: "segment".to_string(),
                }));
            }
        }
        Ok(None)
    }

    fn segment_raw_vtt_match(
        &self,
        segment_id: SegmentId,
        constraints: &[String],
    ) -> Result<Option<SpeakerSourceMatch>> {
        let mut statement = self.conn.prepare(
            "SELECT cue.raw_text
             FROM segment
             JOIN cue start_cue ON start_cue.id = segment.cue_start_id
             JOIN cue end_cue ON end_cue.id = segment.cue_end_id
             JOIN cue
               ON cue.track_id = segment.track_id
              AND cue.position BETWEEN start_cue.position AND end_cue.position
             WHERE segment.id = ?1",
        )?;
        let rows = statement.query_map(params![segment_id.0], |row| row.get::<_, String>(0))?;
        for raw_text in rows.collect::<rusqlite::Result<Vec<_>>>()? {
            let Some(label) = vtt_voice_tag_speaker(&raw_text) else {
                continue;
            };
            if constraints
                .iter()
                .any(|constraint| normalized_contains_term(&label, constraint))
            {
                return Ok(Some(SpeakerSourceMatch {
                    matched: true,
                    speaker_id: None,
                    matched_label: label,
                    confidence: 0.60,
                    source: "raw_vtt".to_string(),
                    scope: "segment".to_string(),
                }));
            }
        }
        Ok(None)
    }

    fn media_hint_match(
        &self,
        media_id: MediaId,
        constraints: &[String],
    ) -> Result<Option<SpeakerSourceMatch>> {
        let mut statement = self.conn.prepare(
            "SELECT
               media_speaker_hint.speaker_id,
               speaker.display_name,
               media_speaker_hint.role,
               media_speaker_hint.confidence,
               media_speaker_hint.source
             FROM media_speaker_hint
             JOIN speaker ON speaker.id = media_speaker_hint.speaker_id
             WHERE media_speaker_hint.media_id = ?1
             ORDER BY media_speaker_hint.confidence DESC, media_speaker_hint.id",
        )?;
        let rows = statement.query_map(params![media_id.0], |row| {
            Ok((
                SpeakerId(row.get(0)?),
                row.get::<_, String>(1)?,
                row.get::<_, String>(2)?,
                row.get::<_, f64>(3)? as f32,
                row.get::<_, String>(4)?,
            ))
        })?;
        for row in rows {
            let (speaker_id, display_name, role, confidence, source) = row?;
            if self.speaker_matches_constraints(speaker_id, constraints)? {
                return Ok(Some(SpeakerSourceMatch {
                    matched: true,
                    speaker_id: Some(speaker_id),
                    matched_label: display_name,
                    confidence: speaker_hint_effective_confidence(&role, &source, confidence),
                    source: "media_hint".to_string(),
                    scope: format!("media:{role}:{source}"),
                }));
            }
        }
        Ok(None)
    }

    fn collection_hint_match_for_media(
        &self,
        media_id: MediaId,
        constraints: &[String],
    ) -> Result<Option<SpeakerSourceMatch>> {
        let mut statement = self.conn.prepare(
            "SELECT
               collection_speaker_hint.speaker_id,
               speaker.display_name,
               collection_speaker_hint.role,
               collection_speaker_hint.confidence,
               collection_speaker_hint.source,
               collection_speaker_hint.collection_id
             FROM collection_speaker_hint
             JOIN speaker ON speaker.id = collection_speaker_hint.speaker_id
             JOIN collection_item
               ON collection_item.collection_id = collection_speaker_hint.collection_id
             WHERE collection_item.media_id = ?1
             ORDER BY collection_speaker_hint.confidence DESC, collection_speaker_hint.id",
        )?;
        let rows = statement.query_map(params![media_id.0], |row| {
            Ok((
                SpeakerId(row.get(0)?),
                row.get::<_, String>(1)?,
                row.get::<_, String>(2)?,
                row.get::<_, f64>(3)? as f32,
                row.get::<_, String>(4)?,
                CollectionId(row.get(5)?),
            ))
        })?;
        for row in rows {
            let (speaker_id, display_name, role, confidence, source, collection_id) = row?;
            if self.speaker_matches_constraints(speaker_id, constraints)? {
                return Ok(Some(SpeakerSourceMatch {
                    matched: true,
                    speaker_id: Some(speaker_id),
                    matched_label: display_name,
                    confidence: speaker_hint_effective_confidence(&role, &source, confidence),
                    source: "collection_hint".to_string(),
                    scope: format!("collection:{}:{role}:{source}", collection_id.0),
                }));
            }
        }
        Ok(None)
    }

    fn speaker_matches_constraints(
        &self,
        speaker_id: SpeakerId,
        constraints: &[String],
    ) -> Result<bool> {
        let (display_name, canonical_name): (String, Option<String>) = self.conn.query_row(
            "SELECT display_name, canonical_name FROM speaker WHERE id = ?1",
            params![speaker_id.0],
            |row| Ok((row.get(0)?, row.get(1)?)),
        )?;
        let mut haystacks = vec![display_name];
        if let Some(canonical_name) = canonical_name {
            haystacks.push(canonical_name);
        }
        haystacks.extend(self.aliases_for_speaker(speaker_id)?);
        Ok(constraints.iter().any(|constraint| {
            haystacks
                .iter()
                .any(|haystack| normalized_contains_term(haystack, constraint))
        }))
    }

    fn media_ids_for_optional_scope(&self, media_id: Option<MediaId>) -> Result<Vec<MediaId>> {
        if let Some(media_id) = media_id {
            return Ok(vec![media_id]);
        }
        let mut statement = self.conn.prepare("SELECT id FROM media_item ORDER BY id")?;
        let rows = statement.query_map([], |row| row.get::<_, i64>(0).map(MediaId))?;
        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("loading media ids")
    }

    fn vtt_speaker_cues_for_media(&self, media_id: MediaId) -> Result<Vec<CueForSpeakerRebuild>> {
        let mut statement = self.conn.prepare(
            "SELECT
               cue.id,
               text_track.media_id,
               cue.track_id,
               cue.start_ms,
               cue.end_ms,
               cue.raw_text,
               cue.metadata_json
             FROM cue
             JOIN text_track ON text_track.id = cue.track_id
             WHERE text_track.media_id = ?1
               AND (cue.raw_text LIKE '%<v%' OR cue.metadata_json LIKE '%vtt_voice_tag%')
             ORDER BY text_track.media_id, cue.track_id, cue.position",
        )?;
        let rows = statement.query_map(params![media_id.0], |row| {
            let raw_text: String = row.get(5)?;
            let metadata_json: String = row.get(6)?;
            let label = cue_metadata_speaker(&metadata_json)
                .or_else(|| vtt_voice_tag_speaker(&raw_text))
                .unwrap_or_default();
            Ok((
                fim_core::CueId(row.get(0)?),
                MediaId(row.get(1)?),
                TrackId(row.get(2)?),
                TimeMs(row.get(3)?),
                TimeMs(row.get(4)?),
                label,
            ))
        })?;
        let mut cues = Vec::new();
        for row in rows {
            let (cue_id, media_id, track_id, start_ms, end_ms, local_speaker_label) = row?;
            if local_speaker_label.trim().is_empty() {
                continue;
            }
            cues.push(CueForSpeakerRebuild {
                cue_id,
                media_id,
                track_id,
                start_ms,
                end_ms,
                local_speaker_label,
            });
        }
        Ok(cues)
    }

    fn merged_vtt_turns(&self, cues: Vec<CueForSpeakerRebuild>) -> Result<Vec<SpeakerTurnDraft>> {
        let mut turns: Vec<SpeakerTurnDraft> = Vec::new();
        for cue in cues {
            if let Some(last) = turns.last_mut() {
                if last.media_id == cue.media_id
                    && last.track_id == Some(cue.track_id)
                    && last.local_speaker_label == cue.local_speaker_label
                    && cue.start_ms.0 - last.end_ms.0 <= 1500
                {
                    last.end_ms = cue.end_ms;
                    continue;
                }
            }
            let speaker_id =
                self.resolve_best_speaker_id(&cue.local_speaker_label, Some(cue.media_id), None)?;
            turns.push(SpeakerTurnDraft {
                media_id: cue.media_id,
                track_id: Some(cue.track_id),
                start_ms: cue.start_ms,
                end_ms: cue.end_ms,
                local_speaker_label: cue.local_speaker_label,
                speaker_id,
                confidence: if speaker_id.is_some() { 0.95 } else { 0.75 },
                source: "vtt_voice_tag".to_string(),
                model_key: None,
                metadata_json: "{}".to_string(),
            });
        }
        Ok(turns)
    }

    fn insert_speaker_turn(&self, turn: &SpeakerTurnDraft) -> Result<SpeakerTurnId> {
        validate_speaker_turn_source(&turn.source)?;
        validate_confidence(turn.confidence)?;
        if turn.end_ms <= turn.start_ms {
            bail!("speaker turn end_ms must be after start_ms");
        }
        if turn.local_speaker_label.trim().is_empty() {
            bail!("speaker turn local_speaker_label cannot be empty");
        }
        if turn.metadata_json.trim().is_empty() {
            bail!("speaker turn metadata_json cannot be empty");
        }
        self.conn.execute(
            "INSERT INTO speaker_turn
             (media_id, track_id, start_ms, end_ms, local_speaker_label,
              speaker_id, confidence, source, model_key, metadata_json)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10)",
            params![
                turn.media_id.0,
                turn.track_id.map(|id| id.0),
                turn.start_ms.0,
                turn.end_ms.0,
                turn.local_speaker_label.trim(),
                turn.speaker_id.map(|id| id.0),
                turn.confidence,
                turn.source,
                turn.model_key,
                turn.metadata_json,
            ],
        )?;
        Ok(SpeakerTurnId(self.conn.last_insert_rowid()))
    }

    fn cues_for_media(&self, media_id: MediaId) -> Result<Vec<CueForSpeakerRebuild>> {
        let mut statement = self.conn.prepare(
            "SELECT cue.id, text_track.media_id, cue.track_id, cue.start_ms, cue.end_ms
             FROM cue
             JOIN text_track ON text_track.id = cue.track_id
             WHERE text_track.media_id = ?1
             ORDER BY cue.track_id, cue.position",
        )?;
        let rows = statement.query_map(params![media_id.0], |row| {
            Ok(CueForSpeakerRebuild {
                cue_id: fim_core::CueId(row.get(0)?),
                media_id: MediaId(row.get(1)?),
                track_id: TrackId(row.get(2)?),
                start_ms: TimeMs(row.get(3)?),
                end_ms: TimeMs(row.get(4)?),
                local_speaker_label: String::new(),
            })
        })?;
        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("loading cues for speaker assignment")
    }

    fn assignment_turns_for_media(
        &self,
        media_id: MediaId,
    ) -> Result<Vec<SpeakerTurnForAssignment>> {
        let mut statement = self.conn.prepare(
            "SELECT id, track_id, start_ms, end_ms, speaker_id, confidence
             FROM speaker_turn
             WHERE media_id = ?1
             ORDER BY start_ms, end_ms, id",
        )?;
        let rows = statement.query_map(params![media_id.0], |row| {
            Ok(SpeakerTurnForAssignment {
                id: SpeakerTurnId(row.get(0)?),
                track_id: row.get::<_, Option<i64>>(1)?.map(TrackId),
                start_ms: TimeMs(row.get(2)?),
                end_ms: TimeMs(row.get(3)?),
                speaker_id: row.get::<_, Option<i64>>(4)?.map(SpeakerId),
                confidence: row.get::<_, f64>(5)? as f32,
            })
        })?;
        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("loading speaker turns for cue assignment")
    }

    fn segment_ids_for_media(&self, media_id: MediaId) -> Result<Vec<SegmentId>> {
        let mut statement = self
            .conn
            .prepare("SELECT id FROM segment WHERE media_id = ?1 ORDER BY id")?;
        let rows = statement.query_map(params![media_id.0], |row| {
            row.get::<_, i64>(0).map(SegmentId)
        })?;
        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("loading segment ids for speaker summary")
    }

    fn segment_speaker_assignment_rows(
        &self,
        segment_id: SegmentId,
    ) -> Result<Vec<SpeakerAssignmentRow>> {
        let mut statement = self.conn.prepare(
            "SELECT
               cue_speaker_assignment.speaker_id,
               speaker_turn.local_speaker_label,
               cue_speaker_assignment.overlap_ms,
               cue_speaker_assignment.confidence
             FROM segment
             JOIN cue start_cue ON start_cue.id = segment.cue_start_id
             JOIN cue end_cue ON end_cue.id = segment.cue_end_id
             JOIN cue
               ON cue.track_id = segment.track_id
              AND cue.position BETWEEN start_cue.position AND end_cue.position
             JOIN cue_speaker_assignment ON cue_speaker_assignment.cue_id = cue.id
             JOIN speaker_turn ON speaker_turn.id = cue_speaker_assignment.speaker_turn_id
             WHERE segment.id = ?1",
        )?;
        let rows = statement.query_map(params![segment_id.0], |row| {
            Ok(SpeakerAssignmentRow {
                speaker_id: row.get::<_, Option<i64>>(0)?.map(SpeakerId),
                local_speaker_label: row.get(1)?,
                overlap_ms: row.get(2)?,
                confidence: row.get::<_, f64>(3)? as f32,
            })
        })?;
        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("loading segment speaker assignments")
    }

    fn count_cue_assignments_for_media_and_turn_source(
        &self,
        media_id: MediaId,
        source: &str,
        model_key: Option<&str>,
    ) -> Result<usize> {
        let count: i64 = if let Some(model_key) = model_key {
            self.conn.query_row(
                "SELECT COUNT(*)
                 FROM cue_speaker_assignment
                 JOIN speaker_turn ON speaker_turn.id = cue_speaker_assignment.speaker_turn_id
                 WHERE speaker_turn.media_id = ?1
                   AND speaker_turn.source = ?2
                   AND speaker_turn.model_key = ?3",
                params![media_id.0, source, model_key],
                |row| row.get(0),
            )?
        } else {
            self.conn.query_row(
                "SELECT COUNT(*)
                 FROM cue_speaker_assignment
                 JOIN speaker_turn ON speaker_turn.id = cue_speaker_assignment.speaker_turn_id
                 WHERE speaker_turn.media_id = ?1
                   AND speaker_turn.source = ?2",
                params![media_id.0, source],
                |row| row.get(0),
            )?
        };
        Ok(count as usize)
    }

    fn collection_ids_for_media(&self, media_id: MediaId) -> Result<Vec<CollectionId>> {
        let mut statement = self.conn.prepare(
            "SELECT collection_id
             FROM collection_item
             WHERE media_id = ?1
             ORDER BY collection_id",
        )?;
        let rows = statement.query_map(params![media_id.0], |row| {
            row.get::<_, i64>(0).map(CollectionId)
        })?;
        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("loading collections for media")
    }

    fn media_channel_scope_ids(&self, media_id: MediaId) -> Result<Vec<String>> {
        let metadata_json: String = self.conn.query_row(
            "SELECT metadata_json FROM media_item WHERE id = ?1",
            params![media_id.0],
            |row| row.get(0),
        )?;
        Ok(metadata_channel_scope_ids(&metadata_json))
    }

    fn table_count(&self, table: &str) -> Result<i64> {
        let sql = format!("SELECT COUNT(*) FROM {table}");
        self.conn
            .query_row(&sql, [], |row| row.get(0))
            .with_context(|| format!("counting {table}"))
    }

    fn vtt_voice_tag_cue_count(&self) -> Result<i64> {
        self.conn
            .query_row(
                "SELECT COUNT(*)
                 FROM cue
                 WHERE raw_text LIKE '%<v%' OR metadata_json LIKE '%vtt_voice_tag%'",
                [],
                |row| row.get(0),
            )
            .context("counting VTT voice tag cues")
    }

    pub fn replace_media_chapters(
        &self,
        media_id: MediaId,
        chapters: &[NewMediaChapter],
    ) -> Result<()> {
        self.conn.execute(
            "DELETE FROM media_chapter WHERE media_id = ?1",
            params![media_id.0],
        )?;

        for chapter in chapters {
            self.conn.execute(
                "INSERT INTO media_chapter
                 (media_id, position, start_ms, end_ms, title, metadata_json)
                 VALUES (?1, ?2, ?3, ?4, ?5, ?6)",
                params![
                    media_id.0,
                    chapter.position,
                    chapter.start_ms.0,
                    chapter.end_ms.map(|time| time.0),
                    chapter.title,
                    chapter.metadata_json,
                ],
            )?;
        }

        Ok(())
    }

    fn replace_media_chapters_from_metadata(
        &self,
        media_id: MediaId,
        metadata_json: &str,
    ) -> Result<()> {
        let chapters = media_chapters_from_metadata_json(metadata_json)?;
        self.replace_media_chapters(media_id, &chapters)
    }

    pub fn upsert_collection(&self, input: &NewCollection) -> Result<CollectionId> {
        if let Some(source_id) = &input.source_id {
            if let Some(id) = self.find_collection_by_source(&input.kind, source_id)? {
                self.conn.execute(
                    "UPDATE collection
                     SET source_url = ?2,
                         title = ?3,
                         author = ?4,
                         metadata_json = ?5,
                         updated_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now')
                     WHERE id = ?1",
                    params![
                        id.0,
                        input.source_url,
                        input.title,
                        input.author,
                        input.metadata_json,
                    ],
                )?;
                return Ok(id);
            }
        }

        self.conn.execute(
            "INSERT INTO collection (kind, source_id, source_url, title, author, metadata_json)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6)",
            params![
                input.kind,
                input.source_id,
                input.source_url,
                input.title,
                input.author,
                input.metadata_json,
            ],
        )?;

        Ok(CollectionId(self.conn.last_insert_rowid()))
    }

    pub fn find_collection_by_source(
        &self,
        kind: &str,
        source_id: &str,
    ) -> Result<Option<CollectionId>> {
        self.conn
            .query_row(
                "SELECT id FROM collection WHERE kind = ?1 AND source_id = ?2",
                params![kind, source_id],
                |row| row.get::<_, i64>(0).map(CollectionId),
            )
            .optional()
            .context("looking up collection by source")
    }

    pub fn link_collection_item(
        &self,
        collection_id: CollectionId,
        media_id: MediaId,
        position: Option<i64>,
    ) -> Result<()> {
        self.conn.execute(
            "INSERT INTO collection_item (collection_id, media_id, position)
             VALUES (?1, ?2, ?3)
             ON CONFLICT(collection_id, media_id)
             DO UPDATE SET position = excluded.position",
            params![collection_id.0, media_id.0, position],
        )?;
        Ok(())
    }

    #[cfg(feature = "semantic")]
    pub fn create_semantic_profile(&self, options: &SemanticProfileCreateOptions) -> Result<i64> {
        validate_distance_metric(&options.distance_metric)?;
        if options.dims <= 0 {
            bail!("embedding model dimensions must be positive");
        }
        if let Some(reranker_model_key) = &options.reranker_model_key {
            let reranker_count: i64 = self.conn.query_row(
                "SELECT COUNT(*) FROM reranker_model WHERE model_key = ?1",
                params![reranker_model_key],
                |row| row.get(0),
            )?;
            if reranker_count == 0 {
                bail!("reranker model {reranker_model_key:?} has not been imported");
            }
        }

        let existing_profile_count: i64 =
            self.conn
                .query_row("SELECT COUNT(*) FROM semantic_profile", [], |row| {
                    row.get(0)
                })?;
        self.conn.execute(
            "INSERT INTO embedding_model
             (model_key, provider, dims, distance_metric, document_instruction, query_instruction)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6)
             ON CONFLICT(model_key) DO UPDATE SET
               provider = excluded.provider,
               dims = excluded.dims,
               distance_metric = excluded.distance_metric,
               document_instruction = excluded.document_instruction,
               query_instruction = excluded.query_instruction",
            params![
                options.embedding_model_key,
                options.embedding_provider,
                options.dims,
                options.distance_metric,
                options.document_instruction,
                options.query_instruction,
            ],
        )?;
        let embedding_model_id: i64 = self.conn.query_row(
            "SELECT id FROM embedding_model WHERE model_key = ?1",
            params![options.embedding_model_key],
            |row| row.get(0),
        )?;

        let is_default = existing_profile_count == 0;
        if is_default {
            self.conn
                .execute("UPDATE semantic_profile SET is_default = 0", [])?;
        }

        self.conn.execute(
            "INSERT INTO semantic_profile
             (profile_key, embedding_model_id, reranker_model_key, vector_backend,
              retrieval_doc_version, is_default)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6)
             ON CONFLICT(profile_key) DO UPDATE SET
               embedding_model_id = excluded.embedding_model_id,
               reranker_model_key = excluded.reranker_model_key,
               vector_backend = excluded.vector_backend,
               retrieval_doc_version = excluded.retrieval_doc_version,
               is_default = CASE
                 WHEN semantic_profile.is_default = 1 THEN 1
                 ELSE excluded.is_default
               END",
            params![
                options.profile_key,
                embedding_model_id,
                options.reranker_model_key,
                options.vector_backend,
                options.retrieval_doc_version,
                if is_default { 1 } else { 0 },
            ],
        )?;

        self.conn
            .query_row(
                "SELECT id FROM semantic_profile WHERE profile_key = ?1",
                params![options.profile_key],
                |row| row.get(0),
            )
            .context("loading created semantic profile id")
    }

    #[cfg(feature = "semantic")]
    pub fn set_default_semantic_profile(&self, profile_key: &str) -> Result<()> {
        let exists: bool = self.conn.query_row(
            "SELECT EXISTS(SELECT 1 FROM semantic_profile WHERE profile_key = ?1)",
            params![profile_key],
            |row| row.get::<_, i64>(0).map(|value| value != 0),
        )?;
        if !exists {
            bail!("semantic profile {profile_key:?} does not exist");
        }

        self.conn.execute(
            "UPDATE semantic_profile
             SET is_default = CASE WHEN profile_key = ?1 THEN 1 ELSE 0 END",
            params![profile_key],
        )?;
        Ok(())
    }

    #[cfg(feature = "semantic")]
    pub fn import_semantic_embedding_model(
        &self,
        options: &SemanticModelImportOptions,
    ) -> Result<i64> {
        validate_distance_metric(&options.distance_metric)?;
        if options.dims <= 0 {
            bail!("embedding model dimensions must be positive");
        }

        self.conn.execute(
            "INSERT INTO embedding_model
             (model_key, provider, dims, distance_metric, document_instruction,
              query_instruction, quantization, model_path, model_sha256, license,
              metadata_json)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11)
             ON CONFLICT(model_key) DO UPDATE SET
               provider = excluded.provider,
               dims = excluded.dims,
               distance_metric = excluded.distance_metric,
               document_instruction = excluded.document_instruction,
               query_instruction = excluded.query_instruction,
               quantization = excluded.quantization,
               model_path = excluded.model_path,
               model_sha256 = excluded.model_sha256,
               license = excluded.license,
               metadata_json = excluded.metadata_json",
            params![
                options.model_key,
                options.provider,
                options.dims,
                options.distance_metric,
                options.document_instruction,
                options.query_instruction,
                options.quantization,
                options.model_path,
                options.model_sha256,
                options.license,
                options.metadata_json.as_deref().unwrap_or("{}"),
            ],
        )?;

        self.conn
            .query_row(
                "SELECT id FROM embedding_model WHERE model_key = ?1",
                params![options.model_key],
                |row| row.get(0),
            )
            .context("loading imported embedding model id")
    }

    #[cfg(feature = "semantic")]
    pub fn list_semantic_embedding_models(&self) -> Result<Vec<SemanticModelSummary>> {
        let mut statement = self.conn.prepare(
            "SELECT id, model_key, provider, dims, distance_metric, model_path,
                    model_sha256, license, quantization, metadata_json
             FROM embedding_model
             ORDER BY model_key",
        )?;
        let rows = statement.query_map([], |row| {
            Ok(SemanticModelSummary {
                id: row.get(0)?,
                model_key: row.get(1)?,
                provider: row.get(2)?,
                dims: row.get(3)?,
                distance_metric: row.get(4)?,
                model_path: row.get(5)?,
                model_sha256: row.get(6)?,
                license: row.get(7)?,
                quantization: row.get(8)?,
                metadata_json: row.get(9)?,
            })
        })?;

        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("listing semantic embedding models")
    }

    #[cfg(feature = "semantic")]
    pub fn import_semantic_reranker_model(
        &self,
        options: &SemanticRerankerModelImportOptions,
    ) -> Result<i64> {
        self.conn.execute(
            "INSERT INTO reranker_model
             (model_key, provider, model_path, model_sha256, license, quantization,
              metadata_json)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7)
             ON CONFLICT(model_key) DO UPDATE SET
               provider = excluded.provider,
               model_path = excluded.model_path,
               model_sha256 = excluded.model_sha256,
               license = excluded.license,
               quantization = excluded.quantization,
               metadata_json = excluded.metadata_json",
            params![
                options.model_key,
                options.provider,
                options.model_path,
                options.model_sha256,
                options.license,
                options.quantization,
                options.metadata_json.as_deref().unwrap_or("{}"),
            ],
        )?;

        self.conn
            .query_row(
                "SELECT id FROM reranker_model WHERE model_key = ?1",
                params![options.model_key],
                |row| row.get(0),
            )
            .context("loading imported reranker model id")
    }

    #[cfg(feature = "semantic")]
    pub fn list_semantic_reranker_models(&self) -> Result<Vec<SemanticRerankerModelSummary>> {
        let mut statement = self.conn.prepare(
            "SELECT id, model_key, provider, model_path, model_sha256, license, quantization,
                    metadata_json
             FROM reranker_model
             ORDER BY model_key",
        )?;
        let rows = statement.query_map([], |row| {
            Ok(SemanticRerankerModelSummary {
                id: row.get(0)?,
                model_key: row.get(1)?,
                provider: row.get(2)?,
                model_path: row.get(3)?,
                model_sha256: row.get(4)?,
                license: row.get(5)?,
                quantization: row.get(6)?,
                metadata_json: row.get(7)?,
            })
        })?;

        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("listing semantic reranker models")
    }

    #[cfg(feature = "semantic")]
    pub fn list_semantic_profiles(&self) -> Result<Vec<SemanticProfileSummary>> {
        let mut statement = self.conn.prepare(
            "SELECT
               semantic_profile.id,
               semantic_profile.profile_key,
               embedding_model.model_key,
               embedding_model.provider,
               embedding_model.dims,
               embedding_model.distance_metric,
               semantic_profile.reranker_model_key,
               reranker_model.provider,
               semantic_profile.vector_backend,
               semantic_profile.retrieval_doc_version,
               semantic_profile.is_default,
               (
                 SELECT COUNT(*)
                 FROM segment_retrieval_doc
                 WHERE segment_retrieval_doc.profile_id = semantic_profile.id
               ) AS retrieval_doc_count
             FROM semantic_profile
             JOIN embedding_model ON embedding_model.id = semantic_profile.embedding_model_id
             LEFT JOIN reranker_model
               ON reranker_model.model_key = semantic_profile.reranker_model_key
             ORDER BY semantic_profile.is_default DESC, semantic_profile.profile_key",
        )?;
        let rows = statement.query_map([], |row| {
            Ok(SemanticProfileSummary {
                id: row.get(0)?,
                profile_key: row.get(1)?,
                embedding_model_key: row.get(2)?,
                embedding_provider: row.get(3)?,
                dims: row.get(4)?,
                distance_metric: row.get(5)?,
                reranker_model_key: row.get(6)?,
                reranker_provider: row.get(7)?,
                vector_backend: row.get(8)?,
                retrieval_doc_version: row.get(9)?,
                is_default: row.get::<_, i64>(10)? == 1,
                retrieval_doc_count: row.get(11)?,
            })
        })?;

        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("listing semantic profiles")
    }

    #[cfg(feature = "semantic")]
    pub fn semantic_index_status(&self, profile_key: Option<&str>) -> Result<SemanticIndexStatus> {
        let default_profile_exists: bool = self.conn.query_row(
            "SELECT EXISTS(SELECT 1 FROM semantic_profile WHERE is_default = 1)",
            [],
            |row| row.get::<_, i64>(0).map(|value| value != 0),
        )?;
        let profile = match profile_key {
            Some(profile_key) => Some(self.semantic_profile_for_build(profile_key)?),
            None => self
                .conn
                .query_row(
                    "SELECT profile_key
                     FROM semantic_profile
                     ORDER BY is_default DESC, profile_key
                     LIMIT 1",
                    [],
                    |row| row.get::<_, String>(0),
                )
                .optional()?
                .map(|profile_key| self.semantic_profile_for_build(&profile_key))
                .transpose()?,
        };
        let Some(profile) = profile else {
            return Ok(SemanticIndexStatus {
                default_profile_exists,
                profile_key: None,
                embedding_model_key: None,
                embedding_provider: None,
                retrieval_doc_count: 0,
                embedding_count: 0,
                vector_index_count: 0,
                index_state_count: 0,
                stale: None,
            });
        };

        let retrieval_doc_count: i64 = self.conn.query_row(
            "SELECT COUNT(*) FROM segment_retrieval_doc WHERE profile_id = ?1",
            params![profile.id],
            |row| row.get(0),
        )?;
        let source_segment_count: i64 =
            self.conn
                .query_row("SELECT COUNT(*) FROM segment", [], |row| row.get(0))?;
        let embedding_count: i64 = self.conn.query_row(
            "SELECT COUNT(*) FROM segment_embedding WHERE profile_id = ?1",
            params![profile.id],
            |row| row.get(0),
        )?;
        let vector_index_count: i64 = self.conn.query_row(
            "SELECT COUNT(*) FROM semantic_vector_index WHERE profile_id = ?1",
            params![profile.id],
            |row| row.get(0),
        )?;
        let (index_state_count, pending_state_count): (i64, i64) = self.conn.query_row(
            "SELECT
               COUNT(*),
               SUM(CASE
                 WHEN embedding_status != 'indexed' OR vector_status != 'indexed'
                 THEN 1
                 ELSE 0
               END)
             FROM semantic_index_state
             WHERE profile_id = ?1",
            params![profile.id],
            |row| Ok((row.get(0)?, row.get::<_, Option<i64>>(1)?.unwrap_or(0))),
        )?;
        let stale = (index_state_count > 0 || source_segment_count > 0).then_some(
            pending_state_count > 0
                || retrieval_doc_count < source_segment_count
                || index_state_count != retrieval_doc_count
                || embedding_count < retrieval_doc_count
                || vector_index_count < retrieval_doc_count,
        );

        Ok(SemanticIndexStatus {
            default_profile_exists,
            profile_key: Some(profile.profile_key),
            embedding_model_key: Some(profile.embedding_model_key),
            embedding_provider: Some(profile.embedding_provider),
            retrieval_doc_count,
            embedding_count,
            vector_index_count,
            index_state_count,
            stale,
        })
    }

    #[cfg(feature = "semantic")]
    pub fn build_retrieval_docs(
        &mut self,
        profile_key: &str,
        media_id: Option<MediaId>,
    ) -> Result<SemanticIndexBuildSummary> {
        let profile = self.semantic_profile_for_build(profile_key)?;
        let segments = self.load_segments_for_retrieval_docs(media_id)?;
        let options = RetrievalDocBuildOptions {
            retrieval_doc_version: profile.retrieval_doc_version.clone(),
            ..RetrievalDocBuildOptions::default()
        };
        let hash_context = RetrievalDocHashContext {
            profile_key: &profile.profile_key,
            embedding_model_key: &profile.embedding_model_key,
            document_instruction: profile.document_instruction.as_deref(),
        };
        let builder = DefaultRetrievalDocBuilder;
        let transaction = self.conn.transaction()?;
        let mut docs_written = 0usize;
        let mut docs_skipped = 0usize;

        for segment in &segments {
            let draft = builder.build_for_segment(segment, &options, &hash_context)?;
            let existing_hash = transaction
                .query_row(
                    "SELECT retrieval_text_sha256
                     FROM segment_retrieval_doc
                     WHERE segment_id = ?1 AND profile_id = ?2",
                    params![draft.segment_id.0, profile.id],
                    |row| row.get::<_, String>(0),
                )
                .optional()?;

            if existing_hash.as_deref() == Some(draft.retrieval_text_sha256.as_str()) {
                docs_skipped += 1;
            } else {
                transaction.execute(
                    "INSERT INTO segment_retrieval_doc
                     (segment_id, profile_id, retrieval_text, retrieval_text_sha256)
                     VALUES (?1, ?2, ?3, ?4)
                     ON CONFLICT(segment_id, profile_id) DO UPDATE SET
                       retrieval_text = excluded.retrieval_text,
                       retrieval_text_sha256 = excluded.retrieval_text_sha256,
                       generated_keywords = NULL,
                       generated_summary = NULL,
                       generator_model_key = NULL,
                       generator_prompt_version = NULL",
                    params![
                        draft.segment_id.0,
                        profile.id,
                        draft.retrieval_text,
                        draft.retrieval_text_sha256,
                    ],
                )?;
                docs_written += 1;
            }

            transaction.execute(
                "INSERT INTO semantic_index_state
                 (profile_id, segment_id, retrieval_text_sha256, embedding_status, vector_status)
                 VALUES (?1, ?2, ?3, 'pending', 'pending')
                 ON CONFLICT(profile_id, segment_id) DO UPDATE SET
                   retrieval_text_sha256 = excluded.retrieval_text_sha256,
                   embedding_status = CASE
                     WHEN semantic_index_state.retrieval_text_sha256 = excluded.retrieval_text_sha256
                     THEN semantic_index_state.embedding_status
                     ELSE 'pending'
                   END,
                   vector_status = CASE
                     WHEN semantic_index_state.retrieval_text_sha256 = excluded.retrieval_text_sha256
                     THEN semantic_index_state.vector_status
                     ELSE 'pending'
                   END,
                   error_message = NULL,
                   updated_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now')",
                params![profile.id, segment.segment_id.0, draft.retrieval_text_sha256],
            )?;
        }

        transaction.commit()?;
        Ok(SemanticIndexBuildSummary {
            profile_id: profile.id,
            profile_key: profile.profile_key,
            segments_seen: segments.len(),
            docs_written,
            docs_skipped,
        })
    }

    #[cfg(feature = "semantic")]
    pub fn update_semantic_generated_fields(
        &mut self,
        profile_key: &str,
        updates: &[SemanticGeneratedFieldsUpdate],
    ) -> Result<SemanticGeneratedFieldsSummary> {
        let profile = self.semantic_profile_for_build(profile_key)?;
        let transaction = self.conn.transaction()?;
        let mut docs_updated = 0usize;

        for update in updates {
            let changed = transaction.execute(
                "UPDATE segment_retrieval_doc
                 SET generated_keywords = ?3,
                     generated_summary = ?4,
                     generator_model_key = ?5,
                     generator_prompt_version = ?6,
                     metadata_json = '{\"generated_fields_are_derived_non_evidence\":true}'
                 WHERE profile_id = ?1
                   AND segment_id = ?2",
                params![
                    profile.id,
                    update.segment_id.0,
                    update.generated_keywords,
                    update.generated_summary,
                    update.generator_model_key,
                    update.generator_prompt_version,
                ],
            )?;
            docs_updated += changed;
        }

        transaction.commit()?;
        Ok(SemanticGeneratedFieldsSummary {
            profile_id: profile.id,
            profile_key: profile.profile_key,
            docs_seen: updates.len(),
            docs_updated,
        })
    }

    #[cfg(feature = "semantic")]
    pub fn write_semantic_embeddings(
        &mut self,
        profile_key: &str,
        media_id: Option<MediaId>,
        provider: &mut dyn EmbeddingProvider,
    ) -> Result<SemanticEmbeddingIndexSummary> {
        self.write_semantic_embeddings_with_progress(profile_key, media_id, provider, &mut |_| {})
    }

    #[cfg(feature = "semantic")]
    pub fn write_semantic_embeddings_with_progress(
        &mut self,
        profile_key: &str,
        media_id: Option<MediaId>,
        provider: &mut dyn EmbeddingProvider,
        progress: &mut dyn FnMut(SemanticEmbeddingIndexProgress),
    ) -> Result<SemanticEmbeddingIndexSummary> {
        let profile = self.semantic_profile_for_build(profile_key)?;
        validate_embedding_provider(&profile, provider)?;
        let docs = self.load_retrieval_docs_for_embedding(profile.id, media_id)?;
        let mut embeddings_written = 0usize;
        let mut embeddings_skipped = 0usize;
        let mut embeddings_failed = 0usize;
        let mut docs_processed = 0usize;

        progress(SemanticEmbeddingIndexProgress {
            docs_seen: docs.len(),
            docs_processed,
            embeddings_written,
            embeddings_skipped,
            embeddings_failed,
        });

        for doc in &docs {
            if doc.embedding_status.as_deref() == Some("indexed")
                && doc.existing_embedding_count > 0
            {
                embeddings_skipped += 1;
                docs_processed += 1;
                progress(SemanticEmbeddingIndexProgress {
                    docs_seen: docs.len(),
                    docs_processed,
                    embeddings_written,
                    embeddings_skipped,
                    embeddings_failed,
                });
                continue;
            }

            match provider.embed_documents(std::slice::from_ref(&doc.retrieval_text)) {
                Ok(mut vectors) => {
                    let vector = vectors
                        .pop()
                        .context("embedding provider returned no document vector")?;
                    if vector.len() != profile.dims as usize {
                        embeddings_failed += 1;
                        mark_embedding_failed(
                            &self.conn,
                            profile.id,
                            doc.segment_id,
                            &doc.retrieval_text_sha256,
                            "embedding provider returned wrong dimensions",
                        )?;
                        docs_processed += 1;
                        progress(SemanticEmbeddingIndexProgress {
                            docs_seen: docs.len(),
                            docs_processed,
                            embeddings_written,
                            embeddings_skipped,
                            embeddings_failed,
                        });
                        continue;
                    }

                    let vector_blob = encode_vector(&vector);
                    let vector_sha256 = sha256_hex(&vector_blob);
                    self.conn.execute(
                        "INSERT INTO segment_embedding
                         (segment_id, profile_id, dims, vector, vector_sha256)
                         VALUES (?1, ?2, ?3, ?4, ?5)
                         ON CONFLICT(segment_id, profile_id) DO UPDATE SET
                           dims = excluded.dims,
                           vector = excluded.vector,
                           vector_sha256 = excluded.vector_sha256,
                           created_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now')",
                        params![
                            doc.segment_id.0,
                            profile.id,
                            profile.dims,
                            vector_blob,
                            vector_sha256,
                        ],
                    )?;
                    self.conn.execute(
                        "INSERT INTO semantic_index_state
                         (profile_id, segment_id, retrieval_text_sha256, embedding_status, vector_status)
                         VALUES (?1, ?2, ?3, 'indexed', 'pending')
                         ON CONFLICT(profile_id, segment_id) DO UPDATE SET
                           retrieval_text_sha256 = excluded.retrieval_text_sha256,
                           embedding_status = 'indexed',
                           vector_status = CASE
                             WHEN semantic_index_state.vector_status = 'indexed'
                             THEN 'stale'
                             ELSE semantic_index_state.vector_status
                           END,
                           error_message = NULL,
                           updated_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now')",
                        params![profile.id, doc.segment_id.0, doc.retrieval_text_sha256],
                    )?;
                    embeddings_written += 1;
                }
                Err(error) => {
                    embeddings_failed += 1;
                    mark_embedding_failed(
                        &self.conn,
                        profile.id,
                        doc.segment_id,
                        &doc.retrieval_text_sha256,
                        &error.to_string(),
                    )?;
                }
            }
            docs_processed += 1;
            progress(SemanticEmbeddingIndexProgress {
                docs_seen: docs.len(),
                docs_processed,
                embeddings_written,
                embeddings_skipped,
                embeddings_failed,
            });
        }

        Ok(SemanticEmbeddingIndexSummary {
            profile_id: profile.id,
            profile_key: profile.profile_key,
            docs_seen: docs.len(),
            embeddings_written,
            embeddings_skipped,
            embeddings_failed,
        })
    }

    #[cfg(feature = "semantic")]
    pub fn rebuild_semantic_vector_index(
        &self,
        profile_key: &str,
    ) -> Result<SemanticVectorRebuildSummary> {
        self.rebuild_semantic_vector_index_with_progress(profile_key, &mut |_| {})
    }

    #[cfg(feature = "semantic")]
    pub fn rebuild_semantic_vector_index_with_progress(
        &self,
        profile_key: &str,
        progress: &mut dyn FnMut(SemanticVectorIndexProgress),
    ) -> Result<SemanticVectorRebuildSummary> {
        let profile = self.semantic_profile_for_build(profile_key)?;
        if !matches!(
            profile.vector_backend.as_str(),
            "sqlite-blob" | "sqlite-vec"
        ) {
            bail!(
                "vector backend {} is not available in the local S3 implementation",
                profile.vector_backend
            );
        }
        let vectors = self.load_semantic_vectors_for_index(profile.id)?;
        let mut vector_rows_indexed = 0usize;
        let mut vector_rows_skipped = 0usize;
        let mut embeddings_processed = 0usize;

        progress(SemanticVectorIndexProgress {
            embeddings_seen: vectors.len(),
            embeddings_processed,
            vector_rows_indexed,
            vector_rows_skipped,
        });

        for vector in &vectors {
            if vector.vector_status.as_deref() == Some("indexed")
                && vector.existing_current_vector_count > 0
            {
                vector_rows_skipped += 1;
                embeddings_processed += 1;
                progress(SemanticVectorIndexProgress {
                    embeddings_seen: vectors.len(),
                    embeddings_processed,
                    vector_rows_indexed,
                    vector_rows_skipped,
                });
                continue;
            }

            self.conn.execute(
                "INSERT INTO semantic_vector_index
                 (profile_id, segment_id, dims, vector, retrieval_text_sha256)
                 VALUES (?1, ?2, ?3, ?4, ?5)
                 ON CONFLICT(profile_id, segment_id) DO UPDATE SET
                   dims = excluded.dims,
                   vector = excluded.vector,
                   retrieval_text_sha256 = excluded.retrieval_text_sha256,
                   indexed_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now')",
                params![
                    profile.id,
                    vector.segment_id.0,
                    vector.dims,
                    &vector.vector,
                    &vector.retrieval_text_sha256,
                ],
            )?;
            self.conn.execute(
                "UPDATE semantic_index_state
                 SET vector_status = 'indexed',
                     updated_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now')
                 WHERE profile_id = ?1
                   AND segment_id = ?2
                   AND embedding_status = 'indexed'",
                params![profile.id, vector.segment_id.0],
            )?;
            vector_rows_indexed += 1;
            embeddings_processed += 1;
            progress(SemanticVectorIndexProgress {
                embeddings_seen: vectors.len(),
                embeddings_processed,
                vector_rows_indexed,
                vector_rows_skipped,
            });
        }

        self.conn.execute(
            "DELETE FROM semantic_vector_index
             WHERE profile_id = ?1
               AND NOT EXISTS (
                 SELECT 1
                 FROM segment_embedding
                 JOIN semantic_index_state
                   ON semantic_index_state.profile_id = segment_embedding.profile_id
                  AND semantic_index_state.segment_id = segment_embedding.segment_id
                 WHERE segment_embedding.profile_id = semantic_vector_index.profile_id
                   AND segment_embedding.segment_id = semantic_vector_index.segment_id
                   AND segment_embedding.dims = semantic_vector_index.dims
                   AND semantic_index_state.embedding_status = 'indexed'
                   AND semantic_index_state.retrieval_text_sha256 = semantic_vector_index.retrieval_text_sha256
               )",
            params![profile.id],
        )?;

        Ok(SemanticVectorRebuildSummary {
            profile_id: profile.id,
            profile_key: profile.profile_key,
            embeddings_seen: vectors.len(),
            vector_rows_indexed,
        })
    }

    #[cfg(feature = "semantic")]
    pub fn clear_semantic_derived_data(&self, profile_key: &str) -> Result<SemanticClearSummary> {
        let profile = self.semantic_profile_for_build(profile_key)?;
        let vector_rows_deleted = self.conn.execute(
            "DELETE FROM semantic_vector_index WHERE profile_id = ?1",
            params![profile.id],
        )?;
        let embeddings_deleted = self.conn.execute(
            "DELETE FROM segment_embedding WHERE profile_id = ?1",
            params![profile.id],
        )?;
        let retrieval_docs_deleted = self.conn.execute(
            "DELETE FROM segment_retrieval_doc WHERE profile_id = ?1",
            params![profile.id],
        )?;
        let index_states_deleted = self.conn.execute(
            "DELETE FROM semantic_index_state WHERE profile_id = ?1",
            params![profile.id],
        )?;

        Ok(SemanticClearSummary {
            profile_id: profile.id,
            profile_key: profile.profile_key,
            retrieval_docs_deleted,
            embeddings_deleted,
            vector_rows_deleted,
            index_states_deleted,
        })
    }

    pub fn clear_media_tracks(&self, media_id: MediaId) -> Result<()> {
        self.conn
            .execute(
                "DELETE FROM text_track WHERE media_id = ?1",
                params![media_id.0],
            )
            .context("clearing existing tracks for media")?;
        Ok(())
    }

    pub fn clear_media_tracks_by_kind(&self, media_id: MediaId, kind: &str) -> Result<()> {
        self.conn
            .execute(
                "DELETE FROM text_track WHERE media_id = ?1 AND kind = ?2",
                params![media_id.0, kind],
            )
            .with_context(|| format!("clearing {kind} tracks for media {}", media_id.0))?;
        Ok(())
    }

    pub fn insert_track_with_cues(
        &mut self,
        input: &NewTextTrack,
        cues: &[CueDraft],
    ) -> Result<(TrackId, Vec<PersistedCue>)> {
        let transaction = self.conn.transaction()?;
        transaction.execute(
            "INSERT INTO text_track
             (media_id, kind, language, format, source_path, is_preferred, metadata_json)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7)",
            params![
                input.media_id.0,
                input.kind,
                input.language,
                input.format,
                input.source_path,
                if input.is_preferred { 1 } else { 0 },
                input.metadata_json,
            ],
        )?;
        let track_id = TrackId(transaction.last_insert_rowid());
        let mut persisted = Vec::with_capacity(cues.len());

        for (position, cue) in cues.iter().enumerate() {
            let cue_metadata_json = cue_metadata_json_from_raw_text(&cue.raw_text);
            transaction.execute(
                "INSERT INTO cue
                 (track_id, position, start_ms, end_ms, text, raw_text, metadata_json)
                 VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7)",
                params![
                    track_id.0,
                    position as i64,
                    cue.start_ms.0,
                    cue.end_ms.0,
                    cue.text,
                    cue.raw_text,
                    cue_metadata_json,
                ],
            )?;
            persisted.push(PersistedCue {
                id: fim_core::CueId(transaction.last_insert_rowid()),
                track_id,
                position: position as i64,
                start_ms: cue.start_ms,
                end_ms: cue.end_ms,
                text: cue.text.clone(),
                raw_text: cue.raw_text.clone(),
            });
        }

        transaction.commit()?;
        Ok((track_id, persisted))
    }

    pub fn replace_segments(
        &mut self,
        media_id: MediaId,
        track_id: TrackId,
        segments: &[SegmentDraft],
    ) -> Result<()> {
        let transaction = self.conn.transaction()?;
        transaction.execute(
            "DELETE FROM segment WHERE track_id = ?1",
            params![track_id.0],
        )?;

        for segment in segments {
            transaction.execute(
                "INSERT INTO segment
                 (media_id, track_id, position, start_ms, end_ms, text, normalized_text,
                  cue_start_id, cue_end_id, segmenter_version)
                 VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10)",
                params![
                    media_id.0,
                    track_id.0,
                    segment.position,
                    segment.start_ms.0,
                    segment.end_ms.0,
                    segment.text,
                    segment.normalized_text,
                    segment.cue_start_id.0,
                    segment.cue_end_id.0,
                    segment.segmenter_version,
                ],
            )?;
        }

        transaction.commit()?;
        Ok(())
    }

    pub fn insert_artifact(
        &self,
        media_id: Option<MediaId>,
        kind: &str,
        path: &str,
        sha256: Option<&str>,
    ) -> Result<i64> {
        self.conn.execute(
            "INSERT INTO artifact (media_id, kind, path, sha256)
             VALUES (?1, ?2, ?3, ?4)",
            params![media_id.map(|id| id.0), kind, path, sha256],
        )?;
        Ok(self.conn.last_insert_rowid())
    }

    pub fn search(&self, options: &SearchOptions) -> Result<Vec<SearchResult>> {
        let limit = options.normalized_limit();
        let mut results = match options.mode {
            QueryMode::Semantic => self.semantic_search(options, limit),
            QueryMode::Hybrid => self.hybrid_search(options, limit),
            QueryMode::Auto => self.auto_search(options, limit),
            QueryMode::Lexical => self.lexical_search(options, limit),
            mode => {
                let query = build_match_query(&options.query, mode)?;
                let mut results = self.search_once(&query, options, limit * 4)?;
                self.refine_results_to_query_cues(&mut results, &options.query)?;
                Ok(collapse_overlapping_results(results, 7_000, limit))
            }
        }?;
        self.attach_chapters_to_results(&mut results)?;
        Ok(results)
    }

    pub fn segment_document_frequency_for_term(&self, term: &str) -> Result<i64> {
        let term = term.trim();
        if term.is_empty() {
            return Ok(0);
        }
        self.conn
            .query_row(
                "SELECT COUNT(*)
                 FROM segment_fts
                 WHERE segment_fts MATCH ?1",
                params![quote_fts_term(term)],
                |row| row.get(0),
            )
            .with_context(|| format!("counting segment document frequency for {term:?}"))
    }

    pub fn segment_count_for_search_scope(&self, options: &SearchOptions) -> Result<i64> {
        let mut sql = String::from(
            "SELECT COUNT(*)
             FROM segment
             JOIN media_item ON media_item.id = segment.media_id",
        );
        let mut values = Vec::new();
        if options.collection_id.is_some() {
            sql.push_str(
                " JOIN collection_item scope_collection
                  ON scope_collection.media_id = media_item.id",
            );
        }
        sql.push_str(" WHERE 1 = 1");
        if let Some(media_id) = options.media_id {
            values.push(Value::Integer(media_id.0));
            sql.push_str(&format!(" AND media_item.id = ?{}", values.len()));
        }
        if let Some(collection_id) = options.collection_id {
            values.push(Value::Integer(collection_id));
            sql.push_str(&format!(
                " AND scope_collection.collection_id = ?{}",
                values.len()
            ));
        }

        self.conn
            .query_row(&sql, params_from_iter(values.iter()), |row| row.get(0))
            .context("counting segments for search scope")
    }

    pub fn media_matches_speaker_constraint(
        &self,
        media_id: MediaId,
        constraints: &[String],
    ) -> Result<bool> {
        if constraints.is_empty() {
            return Ok(false);
        }
        let (title, author, metadata_json): (String, Option<String>, String) =
            self.conn.query_row(
                "SELECT title, author, metadata_json
             FROM media_item
             WHERE id = ?1",
                params![media_id.0],
                |row| Ok((row.get(0)?, row.get(1)?, row.get(2)?)),
            )?;
        let collection_titles = self.collection_titles_for_media(media_id)?;
        let mut haystacks = vec![title];
        if let Some(author) = author {
            haystacks.push(author);
        }
        haystacks.extend(collection_titles);
        haystacks.extend(metadata_speaker_source_strings(&metadata_json));

        Ok(constraints.iter().any(|constraint| {
            haystacks
                .iter()
                .any(|haystack| normalized_contains_term(haystack, constraint))
        }))
    }

    fn collection_titles_for_media(&self, media_id: MediaId) -> Result<Vec<String>> {
        let mut statement = self.conn.prepare(
            "SELECT collection.title
             FROM collection
             JOIN collection_item ON collection_item.collection_id = collection.id
             WHERE collection_item.media_id = ?1
             ORDER BY collection.title",
        )?;
        let rows = statement.query_map(params![media_id.0], |row| row.get::<_, String>(0))?;
        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("loading collection titles for media")
    }

    #[cfg(feature = "semantic")]
    pub fn ask_library(&self, request: LibraryAskRequest) -> Result<LibraryAskResponse> {
        let mut provider = EvidenceOnlyAnswerSynthesizerProvider::default();
        self.ask_library_with_provider(request, &mut provider, "evidence-only")
    }

    #[cfg(feature = "semantic")]
    pub fn ask_library_with_provider(
        &self,
        request: LibraryAskRequest,
        provider: &mut dyn AnswerSynthesizerProvider,
        model_key: impl Into<String>,
    ) -> Result<LibraryAskResponse> {
        if request.question.trim().is_empty() {
            bail!("ask question cannot be empty");
        }

        let requested_model_key = model_key.into();
        let mut search_warnings = Vec::new();
        let mut degraded = false;
        let semantic_available = match self.semantic_index_ready(request.profile.as_deref()) {
            Ok(available) => available,
            Err(error) if request.allow_degraded => {
                degraded = true;
                search_warnings.push(format!(
                    "semantic retrieval unavailable ({error}); fell back to lexical retrieval"
                ));
                false
            }
            Err(error) => return Err(error),
        };
        let search_mode = if semantic_available {
            QueryMode::Hybrid
        } else {
            degraded = true;
            search_warnings
                .push("semantic search is not indexed yet; using lexical retrieval".to_string());
            QueryMode::Auto
        };
        let search_options = SearchOptions {
            query: request.question.clone(),
            mode: search_mode,
            semantic_profile: semantic_available
                .then(|| request.profile.clone())
                .flatten(),
            explain: true,
            offline: request.offline,
            media_id: request.media_id,
            collection_id: request.collection_id,
            limit: request.limit.max(request.evidence_limit).max(1),
        };
        let results = match self.search(&search_options) {
            Ok(results) => results,
            Err(error) if request.allow_degraded && search_mode == QueryMode::Hybrid => {
                degraded = true;
                search_warnings
                    .push("hybrid retrieval unavailable; using lexical retrieval".to_string());
                self.search(&SearchOptions {
                    mode: QueryMode::Auto,
                    semantic_profile: None,
                    ..search_options
                })?
            }
            Err(error) => return Err(error),
        };
        collect_search_warnings(&results, &mut search_warnings);
        let evidence = self.answer_evidence_from_results(
            results,
            request.evidence_limit.max(1),
            request.context_before_ms,
            request.context_after_ms,
        )?;
        let input = AnswerSynthesisInput {
            question: request.question,
            evidence,
        };
        let (mut output, model_key) = match provider.synthesize(&input) {
            Ok(output) => (output, requested_model_key),
            Err(_error) => {
                search_warnings
                    .push("answer provider unavailable; used evidence-only context".to_string());
                let mut fallback = EvidenceOnlyAnswerSynthesizerProvider::default();
                (fallback.synthesize(&input)?, "evidence-only".to_string())
            }
        };
        output.search_warnings = search_warnings;
        let citations = output
            .citations
            .iter()
            .map(library_ask_citation_from_answer)
            .collect::<Vec<_>>();
        let citation_summary = render_library_citation_summary(&citations);

        Ok(LibraryAskResponse {
            answer: output.answer,
            answer_sections: output.answer_sections,
            model_key,
            weak_evidence: output.weak_evidence,
            citations,
            evidence: output.evidence,
            citation_summary,
            search_warnings: output.search_warnings,
            degraded,
        })
    }

    #[cfg(feature = "semantic")]
    fn semantic_index_ready(&self, profile_key: Option<&str>) -> Result<bool> {
        let status = self.semantic_index_status(profile_key)?;
        Ok(status.profile_key.is_some()
            && status.retrieval_doc_count > 0
            && status.embedding_count > 0
            && status.vector_index_count > 0
            && status.stale != Some(true))
    }

    #[cfg(feature = "semantic")]
    fn answer_evidence_from_results(
        &self,
        results: Vec<SearchResult>,
        evidence_limit: usize,
        context_before_ms: i64,
        context_after_ms: i64,
    ) -> Result<Vec<AnswerEvidence>> {
        results
            .into_iter()
            .take(evidence_limit)
            .enumerate()
            .map(|(index, result)| {
                let snippet = self
                    .segment_context_snippet(result.segment_id, context_before_ms, context_after_ms)
                    .unwrap_or_else(|_| strip_hit_markup(&result.snippet));
                Ok(AnswerEvidence {
                    evidence_id: format!("E{}", index + 1),
                    segment_id: result.segment_id,
                    media_id: result.media_id,
                    title: result.title,
                    timestamp: result.timestamp,
                    start_ms: result.start_ms.0,
                    end_ms: result.end_ms.0,
                    context_start_ms: result.context_start_ms.0,
                    open_url: result.open_url,
                    source_url: result.source_url,
                    collection_titles: result.collection_titles,
                    snippet,
                })
            })
            .collect()
    }

    #[cfg(feature = "semantic")]
    pub fn segment_context_snippet(
        &self,
        segment_id: SegmentId,
        before_ms: i64,
        after_ms: i64,
    ) -> Result<String> {
        let (track_id, start_ms, end_ms): (TrackId, TimeMs, TimeMs) = self.conn.query_row(
            "SELECT track_id, start_ms, end_ms FROM segment WHERE id = ?1",
            params![segment_id.0],
            |row| {
                Ok((
                    TrackId(row.get(0)?),
                    TimeMs(row.get(1)?),
                    TimeMs(row.get(2)?),
                ))
            },
        )?;
        let window_start = start_ms.0.saturating_sub(before_ms.max(0)).max(0);
        let window_end = end_ms.0.saturating_add(after_ms.max(0)).max(window_start);
        let mut statement = self.conn.prepare(
            "SELECT start_ms, end_ms, text
             FROM cue
             WHERE track_id = ?1
               AND end_ms >= ?2
               AND start_ms <= ?3
             ORDER BY position",
        )?;
        let rows = statement.query_map(params![track_id.0, window_start, window_end], |row| {
            Ok((
                TimeMs(row.get::<_, i64>(0)?),
                TimeMs(row.get::<_, i64>(1)?),
                row.get::<_, String>(2)?,
            ))
        })?;
        let cues = rows.collect::<rusqlite::Result<Vec<_>>>()?;
        if cues.is_empty() {
            bail!("no cue context for segment {}", segment_id.0);
        }

        let mut lines = Vec::new();
        for (cue_start, cue_end, text) in cues {
            let selected = cue_start.0 <= end_ms.0 && cue_end.0 >= start_ms.0;
            let prefix = if selected { "selected " } else { "" };
            lines.push(format!(
                "[{}] {prefix}{}",
                cue_start.format_display(),
                strip_hit_markup(&text)
            ));
        }
        Ok(lines.join("\n"))
    }

    #[cfg(feature = "semantic")]
    pub fn answer_evidence_for_segment_context(
        &self,
        segment_id: SegmentId,
        before_ms: i64,
        after_ms: i64,
    ) -> Result<AnswerEvidence> {
        let (
            media_id,
            title,
            start_ms,
            end_ms,
            source_kind,
            source_id,
            source_url,
            collection_titles,
        ): SegmentContextEvidenceRow = self.conn.query_row(
            "SELECT
               media_item.id,
               media_item.title,
               segment.start_ms,
               segment.end_ms,
               media_item.source_kind,
               media_item.source_id,
               media_item.source_url,
               (
                 SELECT group_concat(collection.title, X'1F')
                 FROM collection
                 JOIN collection_item ON collection_item.collection_id = collection.id
                 WHERE collection_item.media_id = media_item.id
               ) AS collection_titles
             FROM segment
             JOIN media_item ON media_item.id = segment.media_id
             WHERE segment.id = ?1",
            params![segment_id.0],
            |row| {
                let collection_titles = row
                    .get::<_, Option<String>>(7)?
                    .map(|joined| joined.split('\u{1F}').map(str::to_string).collect())
                    .unwrap_or_else(Vec::new);
                Ok((
                    MediaId(row.get(0)?),
                    row.get(1)?,
                    TimeMs(row.get(2)?),
                    TimeMs(row.get(3)?),
                    row.get(4)?,
                    row.get(5)?,
                    row.get(6)?,
                    collection_titles,
                ))
            },
        )?;
        let snippet = self.segment_context_snippet(segment_id, before_ms, after_ms)?;

        Ok(AnswerEvidence {
            evidence_id: "E1".to_string(),
            segment_id,
            media_id,
            title,
            timestamp: start_ms.format_display(),
            start_ms: start_ms.0,
            end_ms: end_ms.0,
            context_start_ms: start_ms.0,
            open_url: build_open_url(
                &source_kind,
                source_id.as_deref(),
                source_url.as_deref(),
                start_ms,
            ),
            source_url,
            collection_titles,
            snippet,
        })
    }

    pub fn create_search_eval_case(&self, input: &SearchEvalCaseCreate) -> Result<i64> {
        validate_eval_kind(&input.kind)?;
        if input.query.trim().is_empty() {
            bail!("eval query cannot be empty");
        }
        if input.tolerance_ms < 0 {
            bail!("eval tolerance must be non-negative");
        }

        self.conn.execute(
            "INSERT INTO search_eval_case
             (query, kind, expected_media_id, expected_segment_id, expected_start_ms,
              tolerance_ms, notes)
             VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7)",
            params![
                input.query,
                input.kind,
                input.expected_media_id.map(|id| id.0),
                input.expected_segment_id.map(|id| id.0),
                input.expected_start_ms.map(|time| time.0),
                input.tolerance_ms,
                input.notes,
            ],
        )?;
        Ok(self.conn.last_insert_rowid())
    }

    pub fn list_search_eval_cases(&self) -> Result<Vec<SearchEvalCaseSummary>> {
        let mut statement = self.conn.prepare(
            "SELECT id, query, kind, expected_media_id, expected_segment_id,
                    expected_start_ms, tolerance_ms, notes
             FROM search_eval_case
             ORDER BY id",
        )?;
        let rows = statement.query_map([], |row| {
            Ok(SearchEvalCaseSummary {
                id: row.get(0)?,
                query: row.get(1)?,
                kind: row.get(2)?,
                expected_media_id: row.get::<_, Option<i64>>(3)?.map(MediaId),
                expected_segment_id: row.get::<_, Option<i64>>(4)?.map(SegmentId),
                expected_start_ms: row.get::<_, Option<i64>>(5)?.map(TimeMs),
                tolerance_ms: row.get(6)?,
                notes: row.get(7)?,
            })
        })?;

        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("listing search eval cases")
    }

    pub fn run_search_eval(
        &self,
        mode: QueryMode,
        profile_key: Option<String>,
        limit: usize,
    ) -> Result<SearchEvalRunSummary> {
        let cases = self.list_search_eval_cases()?;
        let profile_id = match profile_key.as_deref() {
            Some(profile_key) => self
                .conn
                .query_row(
                    "SELECT id FROM semantic_profile WHERE profile_key = ?1",
                    params![profile_key],
                    |row| row.get::<_, i64>(0),
                )
                .optional()?,
            None => None,
        };
        let search_limit = limit.clamp(10, 100);
        let mut outcomes = Vec::with_capacity(cases.len());
        let mut hits_at_5 = 0usize;
        let mut hits_at_10 = 0usize;
        let mut reciprocal_rank_sum = 0.0f32;

        for case in &cases {
            let results = self.search(&SearchOptions {
                query: case.query.clone(),
                mode,
                semantic_profile: profile_key.clone(),
                explain: true,
                offline: true,
                media_id: None,
                collection_id: None,
                limit: search_limit,
            })?;
            let matched = results
                .iter()
                .enumerate()
                .find(|(_, result)| eval_result_matches(case, result))
                .map(|(index, result)| {
                    (
                        index + 1,
                        result.segment_id,
                        result.media_id,
                        serde_json::to_string(&result.scores).unwrap_or_else(|_| "{}".to_string()),
                    )
                });
            if let Some((rank, _, _, _)) = matched {
                if rank <= 5 {
                    hits_at_5 += 1;
                }
                if rank <= 10 {
                    hits_at_10 += 1;
                    reciprocal_rank_sum += 1.0 / rank as f32;
                }
            }
            outcomes.push((case.id, matched));
        }

        let case_count = cases.len();
        let denominator = case_count.max(1) as f32;
        let metrics = SearchEvalMetrics {
            case_count,
            recall_at_5: hits_at_5 as f32 / denominator,
            recall_at_10: hits_at_10 as f32 / denominator,
            mrr_at_10: reciprocal_rank_sum / denominator,
            precision_at_5: hits_at_5 as f32 / (case_count.max(1) * 5) as f32,
        };
        let metrics_json = serde_json::to_string(&metrics)?;
        let search_mode = query_mode_key(mode).to_string();
        self.conn.execute(
            "INSERT INTO search_eval_run (profile_id, search_mode, metrics_json)
             VALUES (?1, ?2, ?3)",
            params![profile_id, search_mode, metrics_json],
        )?;
        let run_id = self.conn.last_insert_rowid();

        for (case_id, matched) in outcomes {
            let (rank, matched_segment_id, matched_media_id, score_json, passed) =
                if let Some((rank, segment_id, media_id, score_json)) = matched {
                    (
                        Some(rank as i64),
                        Some(segment_id.0),
                        Some(media_id.0),
                        score_json,
                        rank <= 10,
                    )
                } else {
                    (None, None, None, "{}".to_string(), false)
                };
            self.conn.execute(
                "INSERT INTO search_eval_result
                 (run_id, case_id, rank, matched_segment_id, matched_media_id, score_json, passed)
                 VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7)",
                params![
                    run_id,
                    case_id,
                    rank,
                    matched_segment_id,
                    matched_media_id,
                    score_json,
                    if passed { 1 } else { 0 },
                ],
            )?;
        }

        Ok(SearchEvalRunSummary {
            run_id,
            search_mode,
            profile_key,
            metrics,
        })
    }

    fn lexical_search(&self, options: &SearchOptions, limit: usize) -> Result<Vec<SearchResult>> {
        let plan = plan_query(&options.query, &QueryPlannerOptions::default())?;
        self.search_planned_lexical_probes(options, limit, &plan, true)
    }

    fn auto_search(&self, options: &SearchOptions, limit: usize) -> Result<Vec<SearchResult>> {
        let plan = plan_query(&options.query, &QueryPlannerOptions::default())?;
        let results = self.search_planned_lexical_probes(options, limit, &plan, true)?;
        if !results.is_empty() {
            return Ok(results);
        }

        #[cfg(feature = "semantic")]
        if self.semantic_search_available(options.semantic_profile.as_deref())? {
            return self.hybrid_search(options, limit);
        }

        Ok(Vec::new())
    }

    fn search_planned_lexical_probes(
        &self,
        options: &SearchOptions,
        limit: usize,
        plan: &QueryPlan,
        include_fallbacks: bool,
    ) -> Result<Vec<SearchResult>> {
        let focus_terms = self.focus_terms_for_search(plan)?;
        if should_use_focus_first_probes(plan) {
            let mut probes = Vec::new();
            for phrase in &plan.phrase_probes {
                if phrase_contains_any_term(phrase, &focus_terms) {
                    probes.push(PlannedLexicalProbe {
                        fts_query: build_match_query(phrase, QueryMode::Phrase)?,
                        refine_terms: query_search_terms(phrase),
                        source: PlannedLexicalProbeSource::Phrase,
                        label: "focus_phrase",
                    });
                }
            }
            if let Some(query) = &plan.context_fts_all_terms_query {
                probes.push(PlannedLexicalProbe {
                    fts_query: query.clone(),
                    refine_terms: focus_terms.clone(),
                    source: PlannedLexicalProbeSource::Terms,
                    label: "focus_context_all",
                });
            }
            if !focus_terms.is_empty() {
                probes.push(PlannedLexicalProbe {
                    fts_query: join_fts_terms(&focus_terms, " AND "),
                    refine_terms: focus_terms.clone(),
                    source: PlannedLexicalProbeSource::Terms,
                    label: "focus_all",
                });
                probes.push(PlannedLexicalProbe {
                    fts_query: join_fts_terms(&focus_terms, " OR "),
                    refine_terms: focus_terms.clone(),
                    source: PlannedLexicalProbeSource::Terms,
                    label: "focus_any",
                });
            }
            for query in &plan.focus_fts_singleton_queries {
                probes.push(PlannedLexicalProbe {
                    fts_query: query.clone(),
                    refine_terms: focus_terms.clone(),
                    source: PlannedLexicalProbeSource::Terms,
                    label: "focus_singleton",
                });
            }

            dedupe_planned_probes(&mut probes);
            let mut accumulated_results = Vec::new();
            for probe in probes {
                let mut results = self.search_once(&probe.fts_query, options, limit * 4)?;
                self.refine_results_to_matching_cues(&mut results, &probe.refine_terms)?;
                if !results.is_empty() {
                    self.annotate_planned_lexical_results(
                        &mut results,
                        plan,
                        probe.source,
                        probe.label,
                        options.explain,
                    )?;
                    push_unique_results(&mut accumulated_results, results);
                }
            }
            if !accumulated_results.is_empty() {
                return Ok(collapse_overlapping_results(
                    accumulated_results,
                    7_000,
                    limit,
                ));
            }

            if include_fallbacks {
                if let Some((fuzzy_query, fuzzy_terms)) =
                    self.fuzzy_single_term_query(&focus_terms)?
                {
                    let mut fuzzy_results = self.search_once(&fuzzy_query, options, limit * 4)?;
                    self.refine_results_to_matching_cues(&mut fuzzy_results, &fuzzy_terms)?;
                    if !fuzzy_results.is_empty() {
                        self.annotate_planned_lexical_results(
                            &mut fuzzy_results,
                            plan,
                            PlannedLexicalProbeSource::Terms,
                            "focus_fuzzy_single_term",
                            options.explain,
                        )?;
                        return Ok(collapse_overlapping_results(fuzzy_results, 7_000, limit));
                    }
                }

                if let Some(prefix_query) = build_prefix_terms_query_from_terms(&focus_terms) {
                    let mut prefix_results = self.search_once(&prefix_query, options, limit * 4)?;
                    self.refine_results_to_matching_prefix_cues(&mut prefix_results, &focus_terms)?;
                    if !prefix_results.is_empty() {
                        self.annotate_planned_lexical_results(
                            &mut prefix_results,
                            plan,
                            PlannedLexicalProbeSource::Terms,
                            "focus_prefix_terms",
                            options.explain,
                        )?;
                        return Ok(collapse_overlapping_results(prefix_results, 7_000, limit));
                    }
                }
            }

            if RELAXED_FOCUS_BACKFILL {
                return self.search_planned_context_backfill(options, limit, plan);
            }

            return Ok(Vec::new());
        }

        if include_fallbacks {
            if let Some((fuzzy_query, fuzzy_terms)) =
                self.fuzzy_single_term_query(&plan.important_terms)?
            {
                let mut fuzzy_results = self.search_once(&fuzzy_query, options, limit * 4)?;
                self.refine_results_to_matching_cues(&mut fuzzy_results, &fuzzy_terms)?;
                if !fuzzy_results.is_empty() {
                    self.annotate_planned_lexical_results(
                        &mut fuzzy_results,
                        plan,
                        PlannedLexicalProbeSource::Terms,
                        "fuzzy_single_term",
                        options.explain,
                    )?;
                    return Ok(collapse_overlapping_results(fuzzy_results, 7_000, limit));
                }
            }
        }

        let mut probes = Vec::new();
        if should_probe_original_phrase(plan) {
            probes.push(PlannedLexicalProbe {
                fts_query: build_match_query(&plan.original_query, QueryMode::Phrase)?,
                refine_terms: plan.important_terms.clone(),
                source: PlannedLexicalProbeSource::Phrase,
                label: "original_phrase",
            });
        }
        for phrase in &plan.phrase_probes {
            probes.push(PlannedLexicalProbe {
                fts_query: build_match_query(phrase, QueryMode::Phrase)?,
                refine_terms: query_search_terms(phrase),
                source: PlannedLexicalProbeSource::Phrase,
                label: "quoted_phrase",
            });
        }
        if let Some(query) = &plan.fts_all_terms_query {
            probes.push(PlannedLexicalProbe {
                fts_query: query.clone(),
                refine_terms: plan.important_terms.clone(),
                source: PlannedLexicalProbeSource::Terms,
                label: "fts_all_terms",
            });
        }
        if let Some(query) = &plan.fts_any_terms_query {
            probes.push(PlannedLexicalProbe {
                fts_query: query.clone(),
                refine_terms: plan.important_terms.clone(),
                source: PlannedLexicalProbeSource::Terms,
                label: "fts_any_terms",
            });
        }
        for query in &plan.fts_singleton_queries {
            probes.push(PlannedLexicalProbe {
                fts_query: query.clone(),
                refine_terms: plan.important_terms.clone(),
                source: PlannedLexicalProbeSource::Terms,
                label: "fts_singleton",
            });
        }

        dedupe_planned_probes(&mut probes);
        for probe in probes {
            let mut results = self.search_once(&probe.fts_query, options, limit * 4)?;
            self.refine_results_to_matching_cues(&mut results, &probe.refine_terms)?;
            if !results.is_empty() {
                self.annotate_planned_lexical_results(
                    &mut results,
                    plan,
                    probe.source,
                    probe.label,
                    options.explain,
                )?;
                return Ok(collapse_overlapping_results(results, 7_000, limit));
            }
        }

        if !include_fallbacks {
            return Ok(Vec::new());
        }

        if let Some(prefix_query) = build_prefix_terms_query_from_terms(&plan.important_terms) {
            let mut prefix_results = self.search_once(&prefix_query, options, limit * 4)?;
            self.refine_results_to_matching_prefix_cues(
                &mut prefix_results,
                &plan.important_terms,
            )?;
            if !prefix_results.is_empty() {
                self.annotate_planned_lexical_results(
                    &mut prefix_results,
                    plan,
                    PlannedLexicalProbeSource::Terms,
                    "prefix_terms",
                    options.explain,
                )?;
                return Ok(collapse_overlapping_results(prefix_results, 7_000, limit));
            }
        }

        Ok(Vec::new())
    }

    fn search_planned_context_backfill(
        &self,
        options: &SearchOptions,
        limit: usize,
        plan: &QueryPlan,
    ) -> Result<Vec<SearchResult>> {
        let Some(query) = &plan.fts_any_terms_query else {
            return Ok(Vec::new());
        };
        let mut results = self.search_once(query, options, limit * 4)?;
        self.refine_results_to_matching_cues(&mut results, &plan.important_terms)?;
        self.annotate_planned_lexical_results(
            &mut results,
            plan,
            PlannedLexicalProbeSource::Terms,
            "relaxed_context_backfill",
            options.explain,
        )?;
        Ok(collapse_overlapping_results(results, 7_000, limit))
    }

    fn focus_terms_for_search(&self, plan: &QueryPlan) -> Result<Vec<String>> {
        let mut terms = plan.focus_terms.clone();
        if terms.len() <= 1 {
            return Ok(terms);
        }

        let mut frequencies = terms
            .iter()
            .map(|term| {
                self.segment_document_frequency_for_term(term)
                    .map(|frequency| (term.clone(), frequency))
            })
            .collect::<Result<Vec<_>>>()?;
        frequencies.sort_by(|left, right| left.1.cmp(&right.1).then_with(|| left.0.cmp(&right.0)));
        terms = frequencies.into_iter().map(|(term, _)| term).collect();
        Ok(terms)
    }

    fn result_speaker_or_source_match(
        &self,
        result: &SearchResult,
        speaker_constraints: &[String],
        source_constraints: &[String],
    ) -> Result<Option<SpeakerSourceMatch>> {
        let constraints = speaker_constraints
            .iter()
            .chain(source_constraints.iter())
            .cloned()
            .collect::<Vec<_>>();
        if constraints.is_empty() {
            return Ok(None);
        }
        if let Some(segment_match) = self.segment_speaker_match(result.segment_id, &constraints)? {
            return Ok(Some(segment_match));
        }
        if let Some(media_match) = self.media_source_match(result.media_id, &constraints)? {
            return Ok(Some(media_match));
        }

        let mut haystacks = vec![result.title.clone(), result.snippet.clone()];
        if let Some(author) = &result.author {
            haystacks.push(author.clone());
        }
        haystacks.extend(result.collection_titles.clone());
        for constraint in &constraints {
            if haystacks
                .iter()
                .any(|haystack| normalized_contains_term(haystack, constraint))
            {
                return Ok(Some(SpeakerSourceMatch {
                    matched: true,
                    speaker_id: None,
                    matched_label: constraint.clone(),
                    confidence: 0.20,
                    source: "title_author_collection".to_string(),
                    scope: "compatibility".to_string(),
                }));
            }
        }
        Ok(None)
    }

    fn annotate_planned_lexical_results(
        &self,
        results: &mut [SearchResult],
        plan: &QueryPlan,
        source: PlannedLexicalProbeSource,
        matched_probe: &'static str,
        explain: bool,
    ) -> Result<()> {
        let constraints = plan
            .speaker_constraints
            .iter()
            .chain(plan.source_constraints.iter())
            .cloned()
            .collect::<Vec<_>>();
        let mut speaker_matches = HashMap::new();
        if !constraints.is_empty() {
            for result in results.iter() {
                if let Some(speaker_match) = self.result_speaker_or_source_match(
                    result,
                    &plan.speaker_constraints,
                    &plan.source_constraints,
                )? {
                    speaker_matches.insert(result.segment_id, speaker_match);
                }
            }
            results.sort_by(|left, right| {
                let left_confidence = speaker_matches
                    .get(&left.segment_id)
                    .map(|speaker_match| speaker_match.confidence)
                    .unwrap_or(0.0);
                let right_confidence = speaker_matches
                    .get(&right.segment_id)
                    .map(|speaker_match| speaker_match.confidence)
                    .unwrap_or(0.0);
                right_confidence
                    .partial_cmp(&left_confidence)
                    .unwrap_or(std::cmp::Ordering::Equal)
                    .then_with(|| {
                        left.score
                            .partial_cmp(&right.score)
                            .unwrap_or(std::cmp::Ordering::Equal)
                    })
            });
        }
        let diagnostics = explain.then(|| {
            let mut diagnostics = query_plan_diagnostics(plan);
            push_unique_diagnostic(
                &mut diagnostics,
                format!("query_plan matched_probe={matched_probe}"),
            );
            diagnostics
        });
        for (index, result) in results.iter_mut().enumerate() {
            result.matched_terms = matched_query_terms(result, primary_match_terms(plan));
            if explain && result.scores.is_none() {
                let mut warnings = diagnostics.clone().unwrap_or_default();
                if let Some(speaker_match) = speaker_matches.get(&result.segment_id) {
                    append_speaker_match_diagnostics(&mut warnings, speaker_match);
                } else if !constraints.is_empty() {
                    push_unique_diagnostic(&mut warnings, "speaker_source_match=false".to_string());
                }
                let (fts_phrase_rank, fts_terms_rank) = match source {
                    PlannedLexicalProbeSource::Phrase => (Some(index + 1), None),
                    PlannedLexicalProbeSource::Terms => (None, Some(index + 1)),
                };
                result.scores = Some(SearchScoreBreakdown {
                    fts_phrase_rank,
                    fts_terms_rank,
                    retrieval_doc_fts_rank: None,
                    vector_rank: None,
                    fusion_score: None,
                    reranker_score: None,
                    final_score: result.score as f32,
                    semantic_profile: None,
                    warnings,
                });
            }
        }
        Ok(())
    }

    fn fuzzy_single_term_query(&self, terms: &[String]) -> Result<Option<(String, Vec<String>)>> {
        let [term] = terms else {
            return Ok(None);
        };

        let mut variants = self.caption_spelling_variants(term)?;
        if variants.is_empty() {
            return Ok(None);
        }

        variants.insert(0, term.clone());
        variants.dedup();
        let query = variants
            .iter()
            .map(|term| quote_fts_term(term))
            .collect::<Vec<_>>()
            .join(" OR ");
        Ok(Some((query, variants)))
    }

    fn caption_spelling_variants(&self, term: &str) -> Result<Vec<String>> {
        if !is_fuzzy_caption_query_term(term) {
            return Ok(Vec::new());
        }

        let first = term.chars().next().unwrap();
        let like = format!("%{first}%");
        let mut statement = self.conn.prepare(
            "SELECT normalized_text
             FROM segment
             WHERE normalized_text LIKE ?1",
        )?;
        let rows = statement.query_map(params![like], |row| row.get::<_, String>(0))?;

        let mut variants = Vec::new();
        for text in rows.collect::<rusqlite::Result<Vec<_>>>()? {
            for candidate in query_search_terms(&text) {
                if candidate.starts_with(first)
                    && is_caption_spelling_variant(term, &candidate)
                    && !variants.contains(&candidate)
                {
                    variants.push(candidate);
                }
            }
        }
        variants.sort_by(|left, right| {
            levenshtein_distance(term, left)
                .cmp(&levenshtein_distance(term, right))
                .then_with(|| {
                    left.len()
                        .abs_diff(term.len())
                        .cmp(&right.len().abs_diff(term.len()))
                })
                .then_with(|| left.cmp(right))
        });
        variants.truncate(8);
        Ok(variants)
    }

    fn refine_results_to_matching_cues(
        &self,
        results: &mut [SearchResult],
        terms: &[String],
    ) -> Result<()> {
        for result in results {
            self.refine_result_to_matching_cue(result, terms)?;
        }
        Ok(())
    }

    fn refine_results_to_query_cues(
        &self,
        results: &mut [SearchResult],
        query: &str,
    ) -> Result<()> {
        let terms = query_search_terms(query);
        if terms.is_empty() {
            return Ok(());
        }
        self.refine_results_to_matching_cues(results, &terms)
    }

    fn refine_results_to_matching_prefix_cues(
        &self,
        results: &mut [SearchResult],
        prefixes: &[String],
    ) -> Result<()> {
        for result in results {
            self.refine_result_to_matching_prefix_cue(result, prefixes)?;
        }
        Ok(())
    }

    fn refine_result_to_matching_cue(
        &self,
        result: &mut SearchResult,
        terms: &[String],
    ) -> Result<()> {
        let mut statement = self.conn.prepare(
            "SELECT
               cue.start_ms,
               cue.end_ms,
               cue.text,
               cue.raw_text,
               media_item.source_kind,
               media_item.source_id,
               media_item.source_url
             FROM segment
             JOIN media_item ON media_item.id = segment.media_id
             JOIN cue start_cue ON start_cue.id = segment.cue_start_id
             JOIN cue end_cue ON end_cue.id = segment.cue_end_id
             JOIN cue
               ON cue.track_id = segment.track_id
              AND cue.position BETWEEN start_cue.position AND end_cue.position
             WHERE segment.id = ?1
             ORDER BY cue.start_ms",
        )?;
        let mut rows = statement.query(params![result.segment_id.0])?;
        let mut fallback_match = None;

        while let Some(row) = rows.next()? {
            let cue_text: String = row.get(2)?;
            if !text_contains_any_query_term(&cue_text, terms) {
                continue;
            }

            let raw_text: String = row.get(3)?;
            let cue_start_ms = TimeMs(row.get(0)?);
            let start_ms = timed_caption_term_start(&raw_text, terms).unwrap_or(cue_start_ms);
            let end_ms = TimeMs(row.get(1)?);
            let source_kind: String = row.get(4)?;
            let source_id: Option<String> = row.get(5)?;
            let source_url: Option<String> = row.get(6)?;

            let candidate = (start_ms, end_ms, source_kind, source_id, source_url);
            if terms.len() > 1 && !text_contains_all_query_terms(&cue_text, terms) {
                if fallback_match.is_none() {
                    fallback_match = Some(candidate);
                }
                continue;
            }

            let (start_ms, end_ms, source_kind, source_id, source_url) = candidate;
            result.start_ms = start_ms;
            result.end_ms = end_ms;
            result.timestamp = start_ms.format_display();
            result.open_url = build_open_url(
                &source_kind,
                source_id.as_deref(),
                source_url.as_deref(),
                start_ms,
            );
            return Ok(());
        }

        if let Some((start_ms, end_ms, source_kind, source_id, source_url)) = fallback_match {
            result.start_ms = start_ms;
            result.end_ms = end_ms;
            result.timestamp = start_ms.format_display();
            result.open_url = build_open_url(
                &source_kind,
                source_id.as_deref(),
                source_url.as_deref(),
                start_ms,
            );
        }

        Ok(())
    }

    fn refine_result_to_matching_prefix_cue(
        &self,
        result: &mut SearchResult,
        prefixes: &[String],
    ) -> Result<()> {
        let mut statement = self.conn.prepare(
            "SELECT
               cue.start_ms,
               cue.end_ms,
               cue.text,
               cue.raw_text,
               media_item.source_kind,
               media_item.source_id,
               media_item.source_url
             FROM segment
             JOIN media_item ON media_item.id = segment.media_id
             JOIN cue start_cue ON start_cue.id = segment.cue_start_id
             JOIN cue end_cue ON end_cue.id = segment.cue_end_id
             JOIN cue
               ON cue.track_id = segment.track_id
              AND cue.position BETWEEN start_cue.position AND end_cue.position
             WHERE segment.id = ?1
             ORDER BY cue.start_ms",
        )?;
        let mut rows = statement.query(params![result.segment_id.0])?;
        let mut fallback_match = None;

        while let Some(row) = rows.next()? {
            let cue_text: String = row.get(2)?;
            let matched_terms = matching_text_terms_for_prefixes(&cue_text, prefixes);
            if matched_terms.is_empty() {
                continue;
            }

            let raw_text: String = row.get(3)?;
            let cue_start_ms = TimeMs(row.get(0)?);
            let start_ms =
                timed_caption_term_start(&raw_text, &matched_terms).unwrap_or(cue_start_ms);
            let end_ms = TimeMs(row.get(1)?);
            let source_kind: String = row.get(4)?;
            let source_id: Option<String> = row.get(5)?;
            let source_url: Option<String> = row.get(6)?;

            let candidate = (start_ms, end_ms, source_kind, source_id, source_url);
            if prefixes.len() > 1 && !text_contains_all_query_prefixes(&cue_text, prefixes) {
                if fallback_match.is_none() {
                    fallback_match = Some(candidate);
                }
                continue;
            }

            let (start_ms, end_ms, source_kind, source_id, source_url) = candidate;
            result.start_ms = start_ms;
            result.end_ms = end_ms;
            result.timestamp = start_ms.format_display();
            result.open_url = build_open_url(
                &source_kind,
                source_id.as_deref(),
                source_url.as_deref(),
                start_ms,
            );
            return Ok(());
        }

        if let Some((start_ms, end_ms, source_kind, source_id, source_url)) = fallback_match {
            result.start_ms = start_ms;
            result.end_ms = end_ms;
            result.timestamp = start_ms.format_display();
            result.open_url = build_open_url(
                &source_kind,
                source_id.as_deref(),
                source_url.as_deref(),
                start_ms,
            );
        }

        Ok(())
    }

    fn attach_chapters_to_results(&self, results: &mut [SearchResult]) -> Result<()> {
        for result in results {
            if let Some(chapter) = self.chapter_for_media_at(result.media_id, result.start_ms)? {
                result.chapter_title = Some(chapter.title);
                result.chapter_start_ms = Some(chapter.start_ms);
                result.chapter_open_url = chapter.open_url;
            }
        }
        Ok(())
    }

    fn chapter_for_media_at(
        &self,
        media_id: MediaId,
        timestamp: TimeMs,
    ) -> Result<Option<ChapterMatch>> {
        self.conn
            .query_row(
                "SELECT
                   media_chapter.title,
                   media_chapter.start_ms,
                   media_chapter.end_ms,
                   media_item.source_kind,
                   media_item.source_id,
                   media_item.source_url
                 FROM media_chapter
                 JOIN media_item ON media_item.id = media_chapter.media_id
                 WHERE media_chapter.media_id = ?1
                   AND media_chapter.start_ms <= ?2
                   AND (media_chapter.end_ms IS NULL OR media_chapter.end_ms > ?2)
                 ORDER BY media_chapter.start_ms DESC, media_chapter.position DESC
                 LIMIT 1",
                params![media_id.0, timestamp.0],
                |row| {
                    let title: String = row.get(0)?;
                    let start_ms = TimeMs(row.get(1)?);
                    let source_kind: String = row.get(3)?;
                    let source_id: Option<String> = row.get(4)?;
                    let source_url: Option<String> = row.get(5)?;
                    Ok(ChapterMatch {
                        title,
                        start_ms,
                        open_url: build_open_url(
                            &source_kind,
                            source_id.as_deref(),
                            source_url.as_deref(),
                            start_ms,
                        ),
                    })
                },
            )
            .optional()
            .with_context(|| {
                format!(
                    "loading chapter for media {} at {}",
                    media_id.0,
                    timestamp.format_display()
                )
            })
    }

    pub fn list_media(&self) -> Result<Vec<MediaSummary>> {
        let mut statement = self.conn.prepare(
            "SELECT id, source_kind, source_url, title, author, duration_ms
             FROM media_item
             ORDER BY imported_at DESC, id DESC",
        )?;
        let rows = statement.query_map([], media_summary_from_row)?;
        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("listing media")
    }

    pub fn list_collections(&self) -> Result<Vec<CollectionSummary>> {
        let mut statement = self.conn.prepare(
            "SELECT id, kind, title
             FROM collection
             ORDER BY imported_at DESC, id DESC",
        )?;
        let rows = statement.query_map([], |row| {
            Ok(CollectionSummary {
                id: CollectionId(row.get(0)?),
                kind: row.get(1)?,
                title: row.get(2)?,
            })
        })?;
        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("listing collections")
    }

    pub fn load_transcript(&self, media_id: MediaId) -> Result<TranscriptDocument> {
        let media = self
            .conn
            .query_row(
                "SELECT id, source_kind, source_url, title, author, duration_ms
                 FROM media_item
                 WHERE id = ?1",
                params![media_id.0],
                media_summary_from_row,
            )
            .with_context(|| format!("loading media {}", media_id.0))?;

        let track = self
            .conn
            .query_row(
                "SELECT id, media_id, kind, language, format, source_path
                 FROM text_track
                 WHERE media_id = ?1
                 ORDER BY is_preferred DESC, id DESC
                 LIMIT 1",
                params![media_id.0],
                |row| {
                    Ok(TextTrackSummary {
                        id: TrackId(row.get(0)?),
                        media_id: MediaId(row.get(1)?),
                        kind: row.get(2)?,
                        language: row.get(3)?,
                        format: row.get(4)?,
                        source_path: row.get(5)?,
                    })
                },
            )
            .with_context(|| format!("loading preferred track for media {}", media_id.0))?;

        let mut statement = self.conn.prepare(
            "SELECT id, track_id, position, start_ms, end_ms, text, raw_text
             FROM cue
             WHERE track_id = ?1
             ORDER BY position",
        )?;
        let cue_rows = statement.query_map(params![track.id.0], |row| {
            Ok(PersistedCue {
                id: fim_core::CueId(row.get(0)?),
                track_id: TrackId(row.get(1)?),
                position: row.get(2)?,
                start_ms: TimeMs(row.get(3)?),
                end_ms: TimeMs(row.get(4)?),
                text: row.get(5)?,
                raw_text: row.get(6)?,
            })
        })?;
        let cues = cue_rows
            .collect::<rusqlite::Result<Vec<_>>>()
            .context("loading cues")?;

        Ok(TranscriptDocument { media, track, cues })
    }

    pub fn open_target_for_segment(&self, segment_id: SegmentId) -> Result<OpenTarget> {
        self.conn
            .query_row(
                "SELECT
                   media_item.id,
                   media_item.source_kind,
                   media_item.source_id,
                   media_item.source_url,
                   media_item.local_path,
                   segment.start_ms
                 FROM segment
                 JOIN media_item ON media_item.id = segment.media_id
                 WHERE segment.id = ?1",
                params![segment_id.0],
                |row| {
                    let media_id = MediaId(row.get(0)?);
                    let source_kind: String = row.get(1)?;
                    let source_id: Option<String> = row.get(2)?;
                    let source_url: Option<String> = row.get(3)?;
                    let local_path: Option<String> = row.get(4)?;
                    let timestamp = TimeMs(row.get(5)?);
                    let (target, is_url) = build_target(
                        &source_kind,
                        source_id.as_deref(),
                        source_url.as_deref(),
                        local_path.as_deref(),
                        timestamp,
                    )
                    .ok_or_else(|| rusqlite::Error::QueryReturnedNoRows)?;

                    Ok(OpenTarget {
                        media_id,
                        segment_id: Some(segment_id),
                        target,
                        timestamp,
                        is_url,
                    })
                },
            )
            .with_context(|| format!("loading open target for segment {}", segment_id.0))
    }

    pub fn open_target_for_media(
        &self,
        media_id: MediaId,
        timestamp: TimeMs,
    ) -> Result<OpenTarget> {
        self.conn
            .query_row(
                "SELECT source_kind, source_id, source_url, local_path
                 FROM media_item
                 WHERE id = ?1",
                params![media_id.0],
                |row| {
                    let source_kind: String = row.get(0)?;
                    let source_id: Option<String> = row.get(1)?;
                    let source_url: Option<String> = row.get(2)?;
                    let local_path: Option<String> = row.get(3)?;
                    let (target, is_url) = build_target(
                        &source_kind,
                        source_id.as_deref(),
                        source_url.as_deref(),
                        local_path.as_deref(),
                        timestamp,
                    )
                    .ok_or_else(|| rusqlite::Error::QueryReturnedNoRows)?;

                    Ok(OpenTarget {
                        media_id,
                        segment_id: None,
                        target,
                        timestamp,
                        is_url,
                    })
                },
            )
            .with_context(|| format!("loading open target for media {}", media_id.0))
    }

    #[cfg(feature = "semantic")]
    fn semantic_profile_for_build(&self, profile_key: &str) -> Result<SemanticProfileForBuild> {
        self.conn
            .query_row(
                "SELECT
                   semantic_profile.id,
                   semantic_profile.profile_key,
                   embedding_model.model_key,
                   embedding_model.provider,
                   embedding_model.model_path,
                   embedding_model.metadata_json,
                   embedding_model.dims,
                   embedding_model.distance_metric,
                   semantic_profile.vector_backend,
                   embedding_model.document_instruction,
                   semantic_profile.retrieval_doc_version,
                   semantic_profile.reranker_model_key,
                   reranker_model.provider,
                   reranker_model.model_path,
                   reranker_model.metadata_json
                 FROM semantic_profile
                 JOIN embedding_model ON embedding_model.id = semantic_profile.embedding_model_id
                 LEFT JOIN reranker_model
                   ON reranker_model.model_key = semantic_profile.reranker_model_key
                 WHERE semantic_profile.profile_key = ?1",
                params![profile_key],
                |row| {
                    Ok(SemanticProfileForBuild {
                        id: row.get(0)?,
                        profile_key: row.get(1)?,
                        embedding_model_key: row.get(2)?,
                        embedding_provider: row.get(3)?,
                        embedding_model_path: row.get(4)?,
                        embedding_model_metadata_json: row.get(5)?,
                        dims: row.get(6)?,
                        distance_metric: row.get(7)?,
                        vector_backend: row.get(8)?,
                        document_instruction: row.get(9)?,
                        retrieval_doc_version: row.get(10)?,
                        reranker_model_key: row.get(11)?,
                        reranker_provider: row.get(12)?,
                        reranker_model_path: row.get(13)?,
                        reranker_model_metadata_json: row.get(14)?,
                    })
                },
            )
            .with_context(|| format!("loading semantic profile {profile_key:?}"))
    }

    #[cfg(feature = "semantic")]
    fn load_segments_for_retrieval_docs(
        &self,
        media_id: Option<MediaId>,
    ) -> Result<Vec<SegmentWithContext>> {
        let mut sql = String::from(
            "SELECT
               segment.id,
               media_item.id,
               media_item.title,
               media_item.author,
               text_track.language,
               media_item.source_kind,
               segment.start_ms,
               segment.text,
               (
                 SELECT previous.text
                 FROM segment previous
                 WHERE previous.track_id = segment.track_id
                   AND previous.position < segment.position
                 ORDER BY previous.position DESC
                 LIMIT 1
               ) AS previous_text,
               (
                 SELECT next.text
                 FROM segment next
                 WHERE next.track_id = segment.track_id
                   AND next.position > segment.position
                 ORDER BY next.position
                 LIMIT 1
               ) AS next_text,
               (
                 SELECT group_concat(collection.title, X'1F')
                 FROM collection
                 JOIN collection_item ON collection_item.collection_id = collection.id
                 WHERE collection_item.media_id = media_item.id
               ) AS collection_titles
             FROM segment
             JOIN media_item ON media_item.id = segment.media_id
             JOIN text_track ON text_track.id = segment.track_id",
        );

        let mut values = Vec::new();
        if let Some(media_id) = media_id {
            values.push(Value::Integer(media_id.0));
            sql.push_str(" WHERE media_item.id = ?1");
        }
        sql.push_str(" ORDER BY media_item.id, text_track.id, segment.position");

        let mut statement = self.conn.prepare(&sql)?;
        let rows = statement.query_map(params_from_iter(values.iter()), |row| {
            let start_ms = TimeMs(row.get(6)?);
            let collection_titles = row
                .get::<_, Option<String>>(10)?
                .map(|joined| joined.split('\u{1F}').map(str::to_string).collect())
                .unwrap_or_else(Vec::new);

            Ok((
                MediaId(row.get(1)?),
                SegmentWithContext {
                    segment_id: SegmentId(row.get(0)?),
                    title: row.get(2)?,
                    author: row.get(3)?,
                    collection_titles,
                    speaker_evidence: Vec::new(),
                    source_speaker_hints: Vec::new(),
                    language: row.get(4)?,
                    source_kind: row.get(5)?,
                    timestamp: start_ms.format_display(),
                    previous_context: row.get(8)?,
                    transcript: row.get(7)?,
                    next_context: row.get(9)?,
                },
            ))
        })?;

        let mut segments = rows
            .collect::<rusqlite::Result<Vec<_>>>()
            .context("loading segments for retrieval docs")?;
        for (media_id, segment) in &mut segments {
            let (speaker_evidence, source_speaker_hints) =
                self.retrieval_doc_speaker_lines(segment.segment_id, *media_id)?;
            segment.speaker_evidence = speaker_evidence;
            segment.source_speaker_hints = source_speaker_hints;
        }
        Ok(segments.into_iter().map(|(_, segment)| segment).collect())
    }

    #[cfg(feature = "semantic")]
    fn retrieval_doc_speaker_lines(
        &self,
        segment_id: SegmentId,
        media_id: MediaId,
    ) -> Result<(Vec<String>, Vec<String>)> {
        let mut speaker_evidence = Vec::new();
        if let Some(summary) = self.segment_speaker_summary(segment_id)? {
            let label = if let Some(speaker_id) = summary.primary_speaker_id {
                self.conn
                    .query_row(
                        "SELECT display_name FROM speaker WHERE id = ?1",
                        params![speaker_id.0],
                        |row| row.get::<_, String>(0),
                    )
                    .optional()?
                    .or(summary.primary_local_speaker_label)
                    .unwrap_or_else(|| speaker_id.to_string())
            } else {
                summary
                    .primary_local_speaker_label
                    .unwrap_or_else(|| "unknown".to_string())
            };
            speaker_evidence.push(format!(
                "{label}, source segment_speaker_summary, confidence {:.2}",
                summary.confidence
            ));
        }

        let mut source_speaker_hints = Vec::new();
        let mut statement = self.conn.prepare(
            "SELECT speaker.display_name, media_speaker_hint.source, media_speaker_hint.confidence
             FROM media_speaker_hint
             JOIN speaker ON speaker.id = media_speaker_hint.speaker_id
             WHERE media_speaker_hint.media_id = ?1
               AND media_speaker_hint.role = 'source'
             ORDER BY media_speaker_hint.confidence DESC, speaker.display_name",
        )?;
        let rows = statement.query_map(params![media_id.0], |row| {
            Ok((
                row.get::<_, String>(0)?,
                row.get::<_, String>(1)?,
                row.get::<_, f64>(2)? as f32,
            ))
        })?;
        for row in rows {
            let (label, source, confidence) = row?;
            source_speaker_hints.push(format!(
                "{label}, source {source}, confidence {confidence:.2}"
            ));
        }

        let mut statement = self.conn.prepare(
            "SELECT speaker.display_name, collection_speaker_hint.source, collection_speaker_hint.confidence
             FROM collection_speaker_hint
             JOIN speaker ON speaker.id = collection_speaker_hint.speaker_id
             JOIN collection_item ON collection_item.collection_id = collection_speaker_hint.collection_id
             WHERE collection_item.media_id = ?1
               AND collection_speaker_hint.role = 'source'
             ORDER BY collection_speaker_hint.confidence DESC, speaker.display_name",
        )?;
        let rows = statement.query_map(params![media_id.0], |row| {
            Ok((
                row.get::<_, String>(0)?,
                row.get::<_, String>(1)?,
                row.get::<_, f64>(2)? as f32,
            ))
        })?;
        for row in rows {
            let (label, source, confidence) = row?;
            let line = format!("{label}, source {source}, confidence {confidence:.2}");
            if !source_speaker_hints.contains(&line) {
                source_speaker_hints.push(line);
            }
        }

        Ok((speaker_evidence, source_speaker_hints))
    }

    #[cfg(feature = "semantic")]
    fn load_retrieval_docs_for_embedding(
        &self,
        profile_id: i64,
        media_id: Option<MediaId>,
    ) -> Result<Vec<RetrievalDocForEmbedding>> {
        let mut sql = String::from(
            "SELECT
               segment_retrieval_doc.segment_id,
               segment_retrieval_doc.retrieval_text,
               segment_retrieval_doc.retrieval_text_sha256,
               semantic_index_state.embedding_status,
               (
                 SELECT COUNT(*)
                 FROM segment_embedding
                 WHERE segment_embedding.profile_id = segment_retrieval_doc.profile_id
                   AND segment_embedding.segment_id = segment_retrieval_doc.segment_id
               ) AS existing_embedding_count
             FROM segment_retrieval_doc
             JOIN segment ON segment.id = segment_retrieval_doc.segment_id
             LEFT JOIN semantic_index_state
               ON semantic_index_state.profile_id = segment_retrieval_doc.profile_id
              AND semantic_index_state.segment_id = segment_retrieval_doc.segment_id
             WHERE segment_retrieval_doc.profile_id = ?1",
        );

        let mut values = vec![Value::Integer(profile_id)];
        if let Some(media_id) = media_id {
            values.push(Value::Integer(media_id.0));
            sql.push_str(&format!(" AND segment.media_id = ?{}", values.len()));
        }
        sql.push_str(" ORDER BY segment_retrieval_doc.segment_id");

        let mut statement = self.conn.prepare(&sql)?;
        let rows = statement.query_map(params_from_iter(values.iter()), |row| {
            Ok(RetrievalDocForEmbedding {
                segment_id: SegmentId(row.get(0)?),
                retrieval_text: row.get(1)?,
                retrieval_text_sha256: row.get(2)?,
                embedding_status: row.get(3)?,
                existing_embedding_count: row.get(4)?,
            })
        })?;

        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("loading retrieval docs for embedding")
    }

    #[cfg(feature = "semantic")]
    fn load_semantic_vectors_for_index(
        &self,
        profile_id: i64,
    ) -> Result<Vec<SemanticVectorForIndex>> {
        let mut statement = self.conn.prepare(
            "SELECT
               segment_embedding.segment_id,
               segment_embedding.dims,
               segment_embedding.vector,
               semantic_index_state.retrieval_text_sha256,
               semantic_index_state.vector_status,
               (
                 SELECT COUNT(*)
                 FROM semantic_vector_index
                 WHERE semantic_vector_index.profile_id = segment_embedding.profile_id
                   AND semantic_vector_index.segment_id = segment_embedding.segment_id
                   AND semantic_vector_index.dims = segment_embedding.dims
                   AND semantic_vector_index.retrieval_text_sha256 = semantic_index_state.retrieval_text_sha256
               ) AS existing_current_vector_count
             FROM segment_embedding
             JOIN semantic_index_state
               ON semantic_index_state.profile_id = segment_embedding.profile_id
              AND semantic_index_state.segment_id = segment_embedding.segment_id
             WHERE segment_embedding.profile_id = ?1
               AND semantic_index_state.embedding_status = 'indexed'
             ORDER BY segment_embedding.segment_id",
        )?;
        let rows = statement.query_map(params![profile_id], |row| {
            Ok(SemanticVectorForIndex {
                segment_id: SegmentId(row.get(0)?),
                dims: row.get(1)?,
                vector: row.get(2)?,
                retrieval_text_sha256: row.get(3)?,
                vector_status: row.get(4)?,
                existing_current_vector_count: row.get(5)?,
            })
        })?;

        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("loading semantic vectors for index")
    }

    #[cfg(not(feature = "semantic"))]
    fn semantic_search(
        &self,
        _options: &SearchOptions,
        _limit: usize,
    ) -> Result<Vec<SearchResult>> {
        bail!("semantic search support is not compiled; rebuild with `--features semantic`")
    }

    #[cfg(not(feature = "semantic"))]
    fn hybrid_search(&self, _options: &SearchOptions, _limit: usize) -> Result<Vec<SearchResult>> {
        bail!("hybrid search support is not compiled; rebuild with `--features semantic`")
    }

    #[cfg(feature = "semantic")]
    fn semantic_search(&self, options: &SearchOptions, limit: usize) -> Result<Vec<SearchResult>> {
        let profile = self.semantic_profile_for_search(options.semantic_profile.as_deref())?;
        let candidates = self.ranked_semantic_vector_candidates(&profile, options, limit * 4)?;

        let mut results = Vec::new();
        for (index, candidate) in candidates.into_iter().enumerate() {
            let vector_rank = index + 1;
            let profile_key = profile.profile_key.clone();
            let final_score = candidate.similarity;
            let mut result = search_result_from_semantic_candidate(candidate);
            result.scores = Some(SearchScoreBreakdown {
                fts_phrase_rank: None,
                fts_terms_rank: None,
                retrieval_doc_fts_rank: None,
                vector_rank: Some(vector_rank),
                fusion_score: None,
                reranker_score: None,
                final_score,
                semantic_profile: Some(profile_key.clone()),
                warnings: Vec::new(),
            });
            result.semantic_profile = Some(profile_key);
            results.push(result);
        }

        Ok(collapse_overlapping_results(results, 7_000, limit))
    }

    #[cfg(feature = "semantic")]
    fn hybrid_search(&self, options: &SearchOptions, limit: usize) -> Result<Vec<SearchResult>> {
        const FTS_PHRASE_LIMIT: usize = 100;
        const FTS_TERMS_LIMIT: usize = 200;
        const RETRIEVAL_DOC_FTS_LIMIT: usize = 200;
        const VECTOR_LIMIT: usize = 200;
        const FUSION_LIMIT: usize = 200;

        let profile = self.semantic_profile_for_search(options.semantic_profile.as_deref())?;
        let plan = plan_query(&options.query, &QueryPlannerOptions::default())?;
        let focus_terms = self.focus_terms_for_search(&plan)?;
        let role_aware_focus = should_use_focus_first_probes(&plan);
        let plan_diagnostics = query_plan_diagnostics(&plan);

        let mut phrase_queries = Vec::new();
        if !role_aware_focus && should_probe_original_phrase(&plan) {
            phrase_queries.push((
                build_match_query(&options.query, QueryMode::Phrase)?,
                options.query.as_str(),
            ));
        }
        for probe in &plan.phrase_probes {
            if role_aware_focus && !phrase_contains_any_term(probe, &focus_terms) {
                continue;
            }
            let probe_query = build_match_query(probe, QueryMode::Phrase)?;
            if !phrase_queries
                .iter()
                .any(|(existing_query, _)| existing_query == &probe_query)
            {
                phrase_queries.push((probe_query, probe.as_str()));
            }
        }

        let mut phrase_results = Vec::new();
        for (query, refine_query) in phrase_queries {
            let mut results = self.search_once(&query, options, FTS_PHRASE_LIMIT)?;
            self.refine_results_to_query_cues(&mut results, refine_query)?;
            push_unique_results(&mut phrase_results, results);
        }

        let mut term_results = Vec::new();
        let mut focus_term_results = Vec::new();
        let mut context_term_results = Vec::new();
        if role_aware_focus {
            let mut focus_queries = Vec::new();
            if !focus_terms.is_empty() {
                focus_queries.push((join_fts_terms(&focus_terms, " AND "), "focus_all"));
                focus_queries.push((join_fts_terms(&focus_terms, " OR "), "focus_any"));
            }
            for query in &plan.focus_fts_singleton_queries {
                focus_queries.push((query.clone(), "focus_singleton"));
            }
            dedupe_labeled_queries(&mut focus_queries);
            for (query, _label) in focus_queries {
                let mut results = self.search_once(&query, options, FTS_TERMS_LIMIT)?;
                self.refine_results_to_matching_cues(&mut results, &focus_terms)?;
                push_unique_results(&mut focus_term_results, results);
            }
            if let Some(query) = &plan.context_fts_all_terms_query {
                let mut results = self.search_once(query, options, FTS_TERMS_LIMIT)?;
                self.refine_results_to_matching_cues(&mut results, &focus_terms)?;
                push_unique_results(&mut context_term_results, results);
            }
        } else {
            for query in [&plan.fts_all_terms_query, &plan.fts_any_terms_query]
                .into_iter()
                .flatten()
            {
                let mut results = self.search_once(query, options, FTS_TERMS_LIMIT)?;
                self.refine_results_to_matching_cues(&mut results, &plan.important_terms)?;
                push_unique_results(&mut term_results, results);
            }
        }

        let mut retrieval_doc_results = Vec::new();
        let mut retrieval_doc_focus_results = Vec::new();
        let mut retrieval_doc_context_results = Vec::new();
        if role_aware_focus {
            let mut focus_queries = Vec::new();
            if !focus_terms.is_empty() {
                focus_queries.push((
                    join_fts_terms(&focus_terms, " AND "),
                    "retrieval_doc_focus_all",
                ));
                focus_queries.push((
                    join_fts_terms(&focus_terms, " OR "),
                    "retrieval_doc_focus_any",
                ));
            }
            for query in &plan.focus_fts_singleton_queries {
                focus_queries.push((query.clone(), "retrieval_doc_focus_singleton"));
            }
            dedupe_labeled_queries(&mut focus_queries);
            for (query, _label) in focus_queries {
                let results = self.retrieval_doc_search_once(
                    &query,
                    profile.id,
                    options,
                    RETRIEVAL_DOC_FTS_LIMIT,
                )?;
                push_unique_results(&mut retrieval_doc_focus_results, results);
            }
            if let Some(query) = &plan.context_fts_all_terms_query {
                let results = self.retrieval_doc_search_once(
                    query,
                    profile.id,
                    options,
                    RETRIEVAL_DOC_FTS_LIMIT,
                )?;
                push_unique_results(&mut retrieval_doc_context_results, results);
            }
        } else {
            for query in [&plan.fts_all_terms_query, &plan.fts_any_terms_query]
                .into_iter()
                .flatten()
            {
                let results = self.retrieval_doc_search_once(
                    query,
                    profile.id,
                    options,
                    RETRIEVAL_DOC_FTS_LIMIT,
                )?;
                push_unique_results(&mut retrieval_doc_results, results);
            }
        }

        let mut semantic_options = options.clone();
        semantic_options.query = role_aware_semantic_query(&plan);
        let vector_results =
            self.ranked_semantic_vector_candidates(&profile, &semantic_options, VECTOR_LIMIT)?;

        let mut ranks_by_segment: HashMap<SegmentId, CandidateRanks> = HashMap::new();
        let mut results_by_segment: HashMap<SegmentId, SearchResult> = HashMap::new();
        let mut vector_similarity_by_segment: HashMap<SegmentId, f32> = HashMap::new();

        for (index, result) in phrase_results.into_iter().enumerate() {
            let segment_id = result.segment_id;
            results_by_segment.entry(segment_id).or_insert(result);
            merge_candidate_rank(&mut ranks_by_segment, segment_id, |ranks| {
                ranks.fts_phrase_rank = Some(index + 1);
                ranks.matched_probe.get_or_insert("phrase");
            });
        }

        for (index, result) in term_results.into_iter().enumerate() {
            let segment_id = result.segment_id;
            results_by_segment.entry(segment_id).or_insert(result);
            merge_candidate_rank(&mut ranks_by_segment, segment_id, |ranks| {
                ranks.fts_terms_rank = Some(index + 1);
                ranks.matched_probe.get_or_insert("terms");
            });
        }

        for (index, result) in focus_term_results.iter().cloned().enumerate() {
            let segment_id = result.segment_id;
            results_by_segment.entry(segment_id).or_insert(result);
            merge_candidate_rank(&mut ranks_by_segment, segment_id, |ranks| {
                ranks.fts_focus_rank = Some(index + 1);
                ranks.matched_probe.get_or_insert("focus_fts");
            });
        }

        for (index, result) in context_term_results.into_iter().enumerate() {
            let segment_id = result.segment_id;
            results_by_segment.entry(segment_id).or_insert(result);
            merge_candidate_rank(&mut ranks_by_segment, segment_id, |ranks| {
                ranks.fts_context_rank = Some(index + 1);
                ranks.matched_probe.get_or_insert("context_boost");
            });
        }

        for (index, result) in retrieval_doc_results.into_iter().enumerate() {
            let segment_id = result.segment_id;
            results_by_segment.entry(segment_id).or_insert(result);
            merge_candidate_rank(&mut ranks_by_segment, segment_id, |ranks| {
                ranks.retrieval_doc_fts_rank = Some(index + 1);
                ranks.matched_probe.get_or_insert("retrieval_doc_terms");
            });
        }

        for (index, result) in retrieval_doc_focus_results.iter().cloned().enumerate() {
            let segment_id = result.segment_id;
            results_by_segment.entry(segment_id).or_insert(result);
            merge_candidate_rank(&mut ranks_by_segment, segment_id, |ranks| {
                ranks.retrieval_doc_focus_rank = Some(index + 1);
                ranks.matched_probe.get_or_insert("retrieval_doc_focus");
            });
        }

        for (index, result) in retrieval_doc_context_results.into_iter().enumerate() {
            let segment_id = result.segment_id;
            results_by_segment.entry(segment_id).or_insert(result);
            merge_candidate_rank(&mut ranks_by_segment, segment_id, |ranks| {
                ranks.retrieval_doc_context_rank = Some(index + 1);
                ranks.matched_probe.get_or_insert("retrieval_doc_context");
            });
        }

        for (index, candidate) in vector_results.into_iter().enumerate() {
            let segment_id = candidate.segment_id;
            vector_similarity_by_segment.insert(segment_id, candidate.similarity);
            results_by_segment
                .entry(segment_id)
                .or_insert_with(|| search_result_from_semantic_candidate(candidate));
            merge_candidate_rank(&mut ranks_by_segment, segment_id, |ranks| {
                ranks.vector_rank = Some(index + 1);
                ranks.matched_probe.get_or_insert("vector");
            });
        }

        let query_terms = primary_match_terms(&plan).to_vec();
        let exact_focus_matches_found = role_aware_focus && !focus_term_results.is_empty();
        let mut candidates = Vec::new();
        for (segment_id, ranks) in ranks_by_segment {
            let Some(mut result) = results_by_segment.remove(&segment_id) else {
                continue;
            };
            let fusion_score = hybrid_fusion_score(&ranks);
            let vector_similarity = vector_similarity_by_segment.get(&segment_id).copied();
            let focus_matches = matched_query_terms(&result, &focus_terms);
            let has_focus_match = !focus_terms.is_empty()
                && (!focus_matches.is_empty() || ranks.fts_focus_rank.is_some());
            if exact_focus_matches_found && !has_focus_match && !RELAXED_FOCUS_BACKFILL {
                continue;
            }
            let speaker_source_match = self.result_speaker_or_source_match(
                &result,
                &plan.speaker_constraints,
                &plan.source_constraints,
            )?;
            let role_score = role_adjusted_hybrid_score(
                fusion_score,
                &ranks,
                has_focus_match,
                speaker_source_match.as_ref(),
                role_aware_focus,
                exact_focus_matches_found,
            );
            result.score = role_score as f64;
            result.matched_terms = if role_aware_focus && !focus_terms.is_empty() {
                focus_matches
            } else {
                matched_query_terms(&result, &query_terms)
            };
            result.semantic_profile = Some(profile.profile_key.clone());
            let mut warnings = plan_diagnostics.clone();
            if let Some(matched_probe) = ranks.matched_probe {
                push_unique_diagnostic(
                    &mut warnings,
                    format!("query_plan matched_probe={matched_probe}"),
                );
            }
            if has_focus_match && ranks.vector_rank.is_some() && ranks.fts_focus_rank.is_none() {
                push_unique_diagnostic(
                    &mut warnings,
                    "query_plan matched_probe=vector_focus".to_string(),
                );
            }
            if let Some(speaker_match) = &speaker_source_match {
                append_speaker_match_diagnostics(&mut warnings, speaker_match);
            } else if !plan.speaker_constraints.is_empty() || !plan.source_constraints.is_empty() {
                push_unique_diagnostic(&mut warnings, "speaker_source_match=false".to_string());
            }
            result.scores = Some(SearchScoreBreakdown {
                fts_phrase_rank: ranks.fts_phrase_rank,
                fts_terms_rank: ranks
                    .fts_focus_rank
                    .or(ranks.fts_terms_rank)
                    .or(ranks.fts_context_rank),
                retrieval_doc_fts_rank: ranks
                    .retrieval_doc_focus_rank
                    .or(ranks.retrieval_doc_fts_rank)
                    .or(ranks.retrieval_doc_context_rank),
                vector_rank: ranks.vector_rank,
                fusion_score: Some(fusion_score),
                reranker_score: None,
                final_score: role_score,
                semantic_profile: Some(profile.profile_key.clone()),
                warnings,
            });
            candidates.push(HybridSearchCandidate {
                result,
                ranks,
                vector_similarity,
                fusion_score: role_score,
            });
        }

        candidates.sort_by(|left, right| {
            right
                .fusion_score
                .partial_cmp(&left.fusion_score)
                .unwrap_or(std::cmp::Ordering::Equal)
                .then_with(|| {
                    right
                        .vector_similarity
                        .partial_cmp(&left.vector_similarity)
                        .unwrap_or(std::cmp::Ordering::Equal)
                })
                .then_with(|| {
                    left.ranks
                        .fts_phrase_rank
                        .unwrap_or(usize::MAX)
                        .cmp(&right.ranks.fts_phrase_rank.unwrap_or(usize::MAX))
                })
        });
        let rerank_query = role_aware_rerank_query(&plan);
        apply_hybrid_rerank(&profile, &rerank_query, &mut candidates);
        candidates.sort_by(|left, right| {
            right
                .result
                .score
                .partial_cmp(&left.result.score)
                .unwrap_or(std::cmp::Ordering::Equal)
                .then_with(|| {
                    left.ranks
                        .fts_phrase_rank
                        .unwrap_or(usize::MAX)
                        .cmp(&right.ranks.fts_phrase_rank.unwrap_or(usize::MAX))
                })
        });

        let results = candidates
            .into_iter()
            .take(FUSION_LIMIT)
            .map(|candidate| candidate.result)
            .collect();
        Ok(collapse_overlapping_results(results, 7_000, limit))
    }

    #[cfg(feature = "semantic")]
    fn ranked_semantic_vector_candidates(
        &self,
        profile: &SemanticProfileForBuild,
        options: &SearchOptions,
        vector_limit: usize,
    ) -> Result<Vec<SemanticVectorCandidate>> {
        let query_vector = embed_semantic_query(profile, &options.query)?;
        let mut candidates = self.semantic_vector_candidates(profile, options)?;

        for candidate in &mut candidates {
            let vector = decode_vector(&candidate.vector, profile.dims as usize)
                .context("decoding segment embedding")?;
            candidate.similarity = cosine_similarity(&query_vector, &vector);
        }
        candidates.sort_by(|left, right| {
            right
                .similarity
                .partial_cmp(&left.similarity)
                .unwrap_or(std::cmp::Ordering::Equal)
        });
        candidates.truncate(vector_limit);
        Ok(candidates)
    }

    #[cfg(feature = "semantic")]
    fn semantic_search_available(&self, profile_key: Option<&str>) -> Result<bool> {
        if let Some(profile_key) = profile_key {
            self.semantic_profile_for_build(profile_key)?;
            return Ok(true);
        }

        let count: i64 = self.conn.query_row(
            "SELECT COUNT(*)
             FROM semantic_profile
             WHERE is_default = 1",
            [],
            |row| row.get(0),
        )?;
        Ok(count > 0)
    }

    #[cfg(feature = "semantic")]
    fn retrieval_doc_search_once(
        &self,
        match_query: &str,
        profile_id: i64,
        options: &SearchOptions,
        query_limit: usize,
    ) -> Result<Vec<SearchResult>> {
        let mut sql = String::from(
            "SELECT
               segment.id AS segment_id,
               media_item.id AS media_id,
               text_track.id AS track_id,
               media_item.title,
               media_item.author,
               segment.start_ms,
               segment.end_ms,
               segment.text,
               bm25(segment_retrieval_doc_fts) AS score,
               media_item.source_kind,
               media_item.source_id,
               media_item.source_url,
               (
                 SELECT group_concat(collection.title, X'1F')
                 FROM collection
                 JOIN collection_item ON collection_item.collection_id = collection.id
                 WHERE collection_item.media_id = media_item.id
               ) AS collection_titles
             FROM segment_retrieval_doc_fts
             JOIN segment_retrieval_doc
               ON segment_retrieval_doc_fts.rowid = segment_retrieval_doc.id
             JOIN segment ON segment.id = segment_retrieval_doc.segment_id
             JOIN media_item ON media_item.id = segment.media_id
             JOIN text_track ON text_track.id = segment.track_id",
        );

        let mut values = vec![
            Value::Text(match_query.to_string()),
            Value::Integer(profile_id),
        ];
        if options.collection_id.is_some() {
            sql.push_str(
                " JOIN collection_item scope_collection
                  ON scope_collection.media_id = media_item.id",
            );
        }

        sql.push_str(
            " WHERE segment_retrieval_doc_fts MATCH ?1
                AND segment_retrieval_doc.profile_id = ?2",
        );

        if let Some(media_id) = options.media_id {
            values.push(Value::Integer(media_id.0));
            sql.push_str(&format!(" AND media_item.id = ?{}", values.len()));
        }

        if let Some(collection_id) = options.collection_id {
            values.push(Value::Integer(collection_id));
            sql.push_str(&format!(
                " AND scope_collection.collection_id = ?{}",
                values.len()
            ));
        }

        values.push(Value::Integer(query_limit as i64));
        sql.push_str(&format!(" ORDER BY score LIMIT ?{}", values.len()));

        let mut statement = self.conn.prepare(&sql)?;
        let rows = statement.query_map(params_from_iter(values.iter()), |row| {
            let source_kind: String = row.get(9)?;
            let source_id: Option<String> = row.get(10)?;
            let source_url: Option<String> = row.get(11)?;
            let start_ms = TimeMs(row.get(5)?);
            let segment_text: String = row.get(7)?;
            let collection_titles = row
                .get::<_, Option<String>>(12)?
                .map(|joined| joined.split('\u{1F}').map(str::to_string).collect())
                .unwrap_or_else(Vec::new);

            Ok(SearchResult {
                segment_id: SegmentId(row.get(0)?),
                media_id: MediaId(row.get(1)?),
                track_id: TrackId(row.get(2)?),
                title: row.get(3)?,
                author: row.get(4)?,
                start_ms,
                end_ms: TimeMs(row.get(6)?),
                context_start_ms: start_ms,
                timestamp: start_ms.format_display(),
                snippet: semantic_snippet(&segment_text),
                score: row.get(8)?,
                source_url: source_url.clone(),
                open_url: build_open_url(
                    &source_kind,
                    source_id.as_deref(),
                    source_url.as_deref(),
                    start_ms,
                ),
                chapter_title: None,
                chapter_start_ms: None,
                chapter_open_url: None,
                collection_titles,
                scores: Some(SearchScoreBreakdown {
                    fts_phrase_rank: None,
                    fts_terms_rank: None,
                    retrieval_doc_fts_rank: None,
                    vector_rank: None,
                    fusion_score: None,
                    reranker_score: None,
                    final_score: 0.0,
                    semantic_profile: None,
                    warnings: Vec::new(),
                }),
                matched_terms: Vec::new(),
                semantic_profile: None,
                collapsed_segment_ids: Vec::new(),
            })
        })?;

        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("executing retrieval-doc FTS search")
    }

    #[cfg(feature = "semantic")]
    fn semantic_profile_for_search(
        &self,
        profile_key: Option<&str>,
    ) -> Result<SemanticProfileForBuild> {
        if let Some(profile_key) = profile_key {
            return self.semantic_profile_for_build(profile_key);
        }

        self.conn
            .query_row(
                "SELECT profile_key FROM semantic_profile WHERE is_default = 1 LIMIT 1",
                [],
                |row| row.get::<_, String>(0),
            )
            .optional()?
            .map(|profile_key| self.semantic_profile_for_build(&profile_key))
            .transpose()?
            .context("semantic search requires a configured semantic profile")
    }

    #[cfg(feature = "semantic")]
    fn semantic_vector_candidates(
        &self,
        profile: &SemanticProfileForBuild,
        options: &SearchOptions,
    ) -> Result<Vec<SemanticVectorCandidate>> {
        let mut sql = String::from(
            "SELECT
               segment.id,
               media_item.id,
               text_track.id,
               media_item.title,
               media_item.author,
               segment.start_ms,
               segment.end_ms,
               segment.text,
               media_item.source_kind,
               media_item.source_id,
               media_item.source_url,
               (
                 SELECT group_concat(collection.title, X'1F')
                 FROM collection
                 JOIN collection_item ON collection_item.collection_id = collection.id
                 WHERE collection_item.media_id = media_item.id
               ) AS collection_titles,
               semantic_vector_index.vector
             FROM semantic_vector_index
             JOIN segment ON segment.id = semantic_vector_index.segment_id
             JOIN media_item ON media_item.id = segment.media_id
             JOIN text_track ON text_track.id = segment.track_id
             JOIN segment_retrieval_doc
               ON segment_retrieval_doc.profile_id = semantic_vector_index.profile_id
              AND segment_retrieval_doc.segment_id = semantic_vector_index.segment_id
             JOIN semantic_index_state
               ON semantic_index_state.profile_id = semantic_vector_index.profile_id
              AND semantic_index_state.segment_id = semantic_vector_index.segment_id",
        );

        let mut values = vec![Value::Integer(profile.id), Value::Integer(profile.dims)];
        if options.collection_id.is_some() {
            sql.push_str(
                " JOIN collection_item scope_collection
                  ON scope_collection.media_id = media_item.id",
            );
        }

        sql.push_str(
            " WHERE semantic_vector_index.profile_id = ?1
                AND semantic_vector_index.dims = ?2
                AND semantic_index_state.embedding_status = 'indexed'
                AND semantic_index_state.vector_status = 'indexed'
                AND semantic_vector_index.retrieval_text_sha256 = segment_retrieval_doc.retrieval_text_sha256
                AND semantic_index_state.retrieval_text_sha256 = segment_retrieval_doc.retrieval_text_sha256",
        );

        if let Some(media_id) = options.media_id {
            values.push(Value::Integer(media_id.0));
            sql.push_str(&format!(" AND media_item.id = ?{}", values.len()));
        }
        if let Some(collection_id) = options.collection_id {
            values.push(Value::Integer(collection_id));
            sql.push_str(&format!(
                " AND scope_collection.collection_id = ?{}",
                values.len()
            ));
        }
        sql.push_str(" ORDER BY segment.id");

        let mut statement = self.conn.prepare(&sql)?;
        let rows = statement.query_map(params_from_iter(values.iter()), |row| {
            let collection_titles = row
                .get::<_, Option<String>>(11)?
                .map(|joined| joined.split('\u{1F}').map(str::to_string).collect())
                .unwrap_or_else(Vec::new);

            Ok(SemanticVectorCandidate {
                segment_id: SegmentId(row.get(0)?),
                media_id: MediaId(row.get(1)?),
                track_id: TrackId(row.get(2)?),
                title: row.get(3)?,
                author: row.get(4)?,
                start_ms: TimeMs(row.get(5)?),
                end_ms: TimeMs(row.get(6)?),
                segment_text: row.get(7)?,
                source_kind: row.get(8)?,
                source_id: row.get(9)?,
                source_url: row.get(10)?,
                collection_titles,
                vector: row.get(12)?,
                similarity: 0.0,
            })
        })?;

        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("loading semantic vector candidates")
    }

    fn search_once(
        &self,
        match_query: &str,
        options: &SearchOptions,
        query_limit: usize,
    ) -> Result<Vec<SearchResult>> {
        let mut sql = String::from(
            "SELECT
               segment.id AS segment_id,
               media_item.id AS media_id,
               text_track.id AS track_id,
               media_item.title,
               media_item.author,
               segment.start_ms,
               segment.end_ms,
               snippet(segment_fts, 0, '[[', ']]', '...', 16) AS snippet,
               bm25(segment_fts) AS score,
               media_item.source_kind,
               media_item.source_id,
               media_item.source_url,
               (
                 SELECT group_concat(collection.title, X'1F')
                 FROM collection
                 JOIN collection_item ON collection_item.collection_id = collection.id
                 WHERE collection_item.media_id = media_item.id
               ) AS collection_titles
             FROM segment_fts
             JOIN segment ON segment_fts.rowid = segment.id
             JOIN media_item ON media_item.id = segment.media_id
             JOIN text_track ON text_track.id = segment.track_id",
        );

        let mut values = vec![Value::Text(match_query.to_string())];
        if options.collection_id.is_some() {
            sql.push_str(
                " JOIN collection_item scope_collection
                  ON scope_collection.media_id = media_item.id",
            );
        }

        sql.push_str(" WHERE segment_fts MATCH ?1");

        if let Some(media_id) = options.media_id {
            values.push(Value::Integer(media_id.0));
            sql.push_str(&format!(" AND media_item.id = ?{}", values.len()));
        }

        if let Some(collection_id) = options.collection_id {
            values.push(Value::Integer(collection_id));
            sql.push_str(&format!(
                " AND scope_collection.collection_id = ?{}",
                values.len()
            ));
        }

        values.push(Value::Integer(query_limit as i64));
        sql.push_str(&format!(" ORDER BY score LIMIT ?{}", values.len()));

        let mut statement = self.conn.prepare(&sql)?;
        let rows = statement.query_map(params_from_iter(values.iter()), |row| {
            let source_kind: String = row.get(9)?;
            let source_id: Option<String> = row.get(10)?;
            let source_url: Option<String> = row.get(11)?;
            let start_ms = TimeMs(row.get(5)?);
            let collection_titles = row
                .get::<_, Option<String>>(12)?
                .map(|joined| joined.split('\u{1F}').map(str::to_string).collect())
                .unwrap_or_else(Vec::new);

            Ok(SearchResult {
                segment_id: SegmentId(row.get(0)?),
                media_id: MediaId(row.get(1)?),
                track_id: TrackId(row.get(2)?),
                title: row.get(3)?,
                author: row.get(4)?,
                start_ms,
                end_ms: TimeMs(row.get(6)?),
                context_start_ms: start_ms,
                timestamp: start_ms.format_display(),
                snippet: row.get(7)?,
                score: row.get(8)?,
                source_url: source_url.clone(),
                open_url: build_open_url(
                    &source_kind,
                    source_id.as_deref(),
                    source_url.as_deref(),
                    start_ms,
                ),
                chapter_title: None,
                chapter_start_ms: None,
                chapter_open_url: None,
                collection_titles,
                scores: None,
                matched_terms: Vec::new(),
                semantic_profile: None,
                collapsed_segment_ids: Vec::new(),
            })
        })?;

        rows.collect::<rusqlite::Result<Vec<_>>>()
            .context("executing search")
    }
}

fn configure_connection(conn: &Connection) -> Result<()> {
    conn.execute_batch(
        "PRAGMA foreign_keys = ON;
         PRAGMA journal_mode = WAL;
         PRAGMA synchronous = NORMAL;
         PRAGMA busy_timeout = 5000;",
    )
    .context("configuring SQLite connection")?;
    Ok(())
}

fn media_summary_from_row(row: &rusqlite::Row<'_>) -> rusqlite::Result<MediaSummary> {
    Ok(MediaSummary {
        id: MediaId(row.get(0)?),
        source_kind: row.get(1)?,
        source_url: row.get(2)?,
        title: row.get(3)?,
        author: row.get(4)?,
        duration_ms: row.get::<_, Option<i64>>(5)?.map(TimeMs),
    })
}

fn media_chapters_from_metadata_json(metadata_json: &str) -> Result<Vec<NewMediaChapter>> {
    let raw: JsonValue =
        serde_json::from_str(metadata_json).context("parsing media metadata JSON for chapters")?;
    let Some(chapters) = raw.get("chapters").and_then(JsonValue::as_array) else {
        return Ok(Vec::new());
    };

    let mut drafts = Vec::new();
    for (index, chapter) in chapters.iter().enumerate() {
        let Some(start_ms) = chapter
            .get("start_time")
            .and_then(JsonValue::as_f64)
            .and_then(seconds_to_time_ms)
        else {
            continue;
        };
        let end_ms = chapter
            .get("end_time")
            .and_then(JsonValue::as_f64)
            .and_then(seconds_to_time_ms);
        let title = chapter
            .get("title")
            .and_then(JsonValue::as_str)
            .map(str::trim)
            .filter(|title| !title.is_empty())
            .map(str::to_string)
            .unwrap_or_else(|| format!("Chapter {}", index + 1));

        drafts.push(NewMediaChapter {
            position: index as i64,
            start_ms,
            end_ms,
            title,
            metadata_json: chapter.to_string(),
        });
    }

    Ok(drafts)
}

fn seconds_to_time_ms(seconds: f64) -> Option<TimeMs> {
    seconds
        .is_finite()
        .then_some(seconds)
        .filter(|seconds| *seconds >= 0.0)
        .map(|seconds| TimeMs((seconds * 1000.0).round() as i64))
}

fn validate_eval_kind(kind: &str) -> Result<()> {
    match kind {
        "exact" | "paraphrase" | "concept" | "entity" | "acronym" | "fuzzy_memory" | "title"
        | "author" => Ok(()),
        other => bail!("unsupported eval case kind: {other}"),
    }
}

fn query_mode_key(mode: QueryMode) -> &'static str {
    match mode {
        QueryMode::Auto => "auto",
        QueryMode::Lexical => "lexical",
        QueryMode::Phrase => "phrase",
        QueryMode::Terms => "terms",
        QueryMode::Semantic => "semantic",
        QueryMode::Hybrid => "hybrid",
    }
}

#[cfg(feature = "semantic")]
fn collect_search_warnings(results: &[SearchResult], warnings: &mut Vec<String>) {
    for warning in results
        .iter()
        .filter_map(|result| result.scores.as_ref())
        .flat_map(|scores| scores.warnings.iter())
    {
        if !warnings.contains(warning) {
            warnings.push(warning.clone());
        }
    }
}

#[cfg(feature = "semantic")]
fn library_ask_citation_from_answer(citation: &AnswerCitation) -> LibraryAskCitation {
    LibraryAskCitation {
        evidence_id: citation.evidence_id.clone(),
        segment_id: citation.segment_id,
        media_id: citation.media_id,
        title: citation.title.clone(),
        timestamp: citation.timestamp.clone(),
        start_ms: citation.start_ms,
        end_ms: citation.end_ms,
        context_start_ms: citation.context_start_ms,
        open_url: citation.open_url.clone(),
    }
}

#[cfg(feature = "semantic")]
fn render_library_citation_summary(citations: &[LibraryAskCitation]) -> String {
    citations
        .iter()
        .take(4)
        .map(|citation| {
            let target = citation.open_url.as_deref().unwrap_or("no open URL");
            format!(
                "[{}] {} at {} ({target})",
                citation.evidence_id, citation.title, citation.timestamp
            )
        })
        .collect::<Vec<_>>()
        .join("  ")
}

#[cfg(feature = "semantic")]
fn strip_hit_markup(text: &str) -> String {
    text.replace("[[", "").replace("]]", "")
}

fn push_unique_results(target: &mut Vec<SearchResult>, results: Vec<SearchResult>) {
    for result in results {
        if !target
            .iter()
            .any(|existing| existing.segment_id == result.segment_id)
        {
            target.push(result);
        }
    }
}

fn query_search_terms(query: &str) -> Vec<String> {
    query
        .split(|ch: char| !(ch.is_alphanumeric() || ch == '\'' || ch == '_'))
        .map(|term| term.trim_matches('\'').to_ascii_lowercase())
        .filter(|term| !term.is_empty())
        .collect()
}

fn normalized_contains_term(text: &str, term: &str) -> bool {
    let normalized_text = text.to_ascii_lowercase();
    let normalized_term = term.to_ascii_lowercase();
    normalized_text.contains(normalized_term.as_str())
}

fn metadata_speaker_source_strings(metadata_json: &str) -> Vec<String> {
    let Ok(value) = serde_json::from_str::<JsonValue>(metadata_json) else {
        return Vec::new();
    };
    let mut values = Vec::new();
    collect_metadata_strings_for_keys(
        &value,
        &[
            "author",
            "channel",
            "channel_name",
            "creator",
            "speaker",
            "speakers",
            "source",
            "title",
            "uploader",
            "uploader_id",
        ],
        &mut values,
    );
    values
}

fn cue_metadata_json_from_raw_text(raw_text: &str) -> String {
    vtt_voice_tag_speaker(raw_text)
        .map(|speaker| {
            serde_json::json!({
                "speaker": speaker,
                "speaker_source": "vtt_voice_tag"
            })
            .to_string()
        })
        .unwrap_or_else(|| "{}".to_string())
}

fn cue_metadata_speaker(metadata_json: &str) -> Option<String> {
    let value = serde_json::from_str::<JsonValue>(metadata_json).ok()?;
    let speaker_source = value
        .get("speaker_source")
        .and_then(JsonValue::as_str)
        .unwrap_or_default();
    if speaker_source != "vtt_voice_tag" {
        return None;
    }
    value
        .get("speaker")
        .and_then(JsonValue::as_str)
        .map(str::trim)
        .filter(|value| !value.is_empty())
        .map(str::to_string)
}

fn normalize_speaker_alias(value: &str) -> String {
    value
        .split_whitespace()
        .collect::<Vec<_>>()
        .join(" ")
        .to_ascii_lowercase()
}

fn normalized_scope_id(scope_kind: &str, scope_id: Option<&str>) -> Option<String> {
    match scope_kind {
        "global" => None,
        _ => scope_id
            .map(str::trim)
            .filter(|value| !value.is_empty())
            .map(str::to_string),
    }
}

fn validate_scope_kind(value: &str) -> Result<()> {
    match value {
        "global" | "collection" | "media" | "channel" => Ok(()),
        other => bail!("unsupported speaker alias scope_kind {other}"),
    }
}

fn validate_alias_source(value: &str) -> Result<()> {
    match value {
        "user" | "metadata" | "vtt" | "diarization" | "inference" => Ok(()),
        other => bail!("unsupported speaker source {other}"),
    }
}

fn validate_speaker_turn_source(value: &str) -> Result<()> {
    match value {
        "vtt_voice_tag" | "diarization" | "manual" | "metadata" => Ok(()),
        other => bail!("unsupported speaker turn source {other}"),
    }
}

fn validate_hint_role(value: &str) -> Result<()> {
    match value {
        "primary_speaker" | "host" | "guest" | "speaker" | "source" | "unknown" => Ok(()),
        other => bail!("unsupported speaker hint role {other}"),
    }
}

fn validate_confidence(value: f32) -> Result<()> {
    if !(0.0..=1.0).contains(&value) {
        bail!("confidence must be between 0 and 1");
    }
    Ok(())
}

fn dedupe_alias_resolutions(resolved: &mut Vec<SpeakerAliasResolution>) {
    let mut deduped = Vec::with_capacity(resolved.len());
    for resolution in resolved.drain(..) {
        if !deduped.iter().any(|existing: &SpeakerAliasResolution| {
            existing.speaker_id == resolution.speaker_id
                && existing.scope_kind == resolution.scope_kind
                && existing.scope_id == resolution.scope_id
        }) {
            deduped.push(resolution);
        }
    }
    *resolved = deduped;
}

fn metadata_channel_scope_ids(metadata_json: &str) -> Vec<String> {
    let Ok(value) = serde_json::from_str::<JsonValue>(metadata_json) else {
        return Vec::new();
    };
    let mut values = Vec::new();
    collect_metadata_strings_for_keys(
        &value,
        &["channel_id", "uploader_id", "channel", "uploader"],
        &mut values,
    );
    values.sort();
    values.dedup();
    values
}

fn speaker_hint_effective_confidence(role: &str, source: &str, confidence: f32) -> f32 {
    let role_floor = match (role, source) {
        ("primary_speaker", "user") => 0.90,
        ("source", "metadata") => 0.45,
        _ => 0.0,
    };
    confidence.max(role_floor).clamp(0.0, 1.0)
}

fn overlap_ms(left_start: TimeMs, left_end: TimeMs, right_start: TimeMs, right_end: TimeMs) -> i64 {
    let start = left_start.0.max(right_start.0);
    let end = left_end.0.min(right_end.0);
    (end - start).max(0)
}

fn speaker_turn_summary_from_row(row: &rusqlite::Row<'_>) -> rusqlite::Result<SpeakerTurnSummary> {
    Ok(SpeakerTurnSummary {
        id: SpeakerTurnId(row.get(0)?),
        media_id: MediaId(row.get(1)?),
        track_id: row.get::<_, Option<i64>>(2)?.map(TrackId),
        start_ms: TimeMs(row.get(3)?),
        end_ms: TimeMs(row.get(4)?),
        local_speaker_label: row.get(5)?,
        speaker_id: row.get::<_, Option<i64>>(6)?.map(SpeakerId),
        speaker_display_name: row.get(7)?,
        confidence: row.get::<_, f64>(8)? as f32,
        source: row.get(9)?,
        model_key: row.get(10)?,
        metadata_json: row.get(11)?,
    })
}

fn collect_metadata_strings_for_keys(value: &JsonValue, keys: &[&str], values: &mut Vec<String>) {
    match value {
        JsonValue::Object(map) => {
            for (key, value) in map {
                if keys
                    .iter()
                    .any(|candidate| key.eq_ignore_ascii_case(candidate))
                {
                    collect_json_strings(value, values);
                } else if value.is_object() || value.is_array() {
                    collect_metadata_strings_for_keys(value, keys, values);
                }
            }
        }
        JsonValue::Array(items) => {
            for item in items {
                collect_metadata_strings_for_keys(item, keys, values);
            }
        }
        _ => {}
    }
}

fn collect_json_strings(value: &JsonValue, values: &mut Vec<String>) {
    match value {
        JsonValue::String(value) => values.push(value.clone()),
        JsonValue::Array(items) => {
            for item in items {
                collect_json_strings(item, values);
            }
        }
        JsonValue::Object(map) => {
            for value in map.values() {
                collect_json_strings(value, values);
            }
        }
        _ => {}
    }
}

fn build_prefix_terms_query_from_terms(terms: &[String]) -> Option<String> {
    should_use_prefix_query(terms).then(|| {
        terms
            .iter()
            .map(|term| quote_fts_prefix_term(term))
            .collect::<Vec<_>>()
            .join(" AND ")
    })
}

fn join_fts_terms(terms: &[String], separator: &str) -> String {
    terms
        .iter()
        .map(|term| quote_fts_term(term))
        .collect::<Vec<_>>()
        .join(separator)
}

fn primary_match_terms(plan: &QueryPlan) -> &[String] {
    if !plan.focus_terms.is_empty() {
        &plan.focus_terms
    } else {
        &plan.important_terms
    }
}

fn should_use_focus_first_probes(plan: &QueryPlan) -> bool {
    !plan.focus_terms.is_empty()
        && (!plan.required_focus_terms.is_empty()
            || !plan.speaker_constraints.is_empty()
            || !plan.source_constraints.is_empty()
            || !plan.context_terms.is_empty())
}

fn phrase_contains_any_term(phrase: &str, terms: &[String]) -> bool {
    let phrase = phrase.to_ascii_lowercase();
    terms.iter().any(|term| phrase.contains(term.as_str()))
}

fn should_use_prefix_query(terms: &[String]) -> bool {
    terms.last().is_some_and(|term| term.chars().count() >= 3)
}

fn quote_fts_term(term: &str) -> String {
    format!("\"{}\"", term.replace('"', "\"\""))
}

fn quote_fts_prefix_term(term: &str) -> String {
    format!("{}*", quote_fts_term(term))
}

fn should_probe_original_phrase(plan: &QueryPlan) -> bool {
    let term_count = query_search_terms(&plan.original_query).len();
    term_count <= 6 || plan.dropped_terms.is_empty()
}

fn dedupe_planned_probes(probes: &mut Vec<PlannedLexicalProbe>) {
    let mut deduped = Vec::with_capacity(probes.len());
    for probe in probes.drain(..) {
        if !deduped
            .iter()
            .any(|existing: &PlannedLexicalProbe| existing.fts_query == probe.fts_query)
        {
            deduped.push(probe);
        }
    }
    *probes = deduped;
}

#[cfg(feature = "semantic")]
fn dedupe_labeled_queries(queries: &mut Vec<(String, &'static str)>) {
    let mut deduped = Vec::with_capacity(queries.len());
    for query in queries.drain(..) {
        if !deduped
            .iter()
            .any(|existing: &(String, &'static str)| existing.0 == query.0)
        {
            deduped.push(query);
        }
    }
    *queries = deduped;
}

fn query_plan_diagnostics(plan: &QueryPlan) -> Vec<String> {
    let mut diagnostics = plan.warnings.clone();
    push_query_plan_diagnostic(
        &mut diagnostics,
        "query_plan focus_terms",
        &plan.focus_terms,
    );
    push_query_plan_diagnostic(
        &mut diagnostics,
        "query_plan required_focus_terms",
        &plan.required_focus_terms,
    );
    push_query_plan_diagnostic(
        &mut diagnostics,
        "query_plan speaker_constraints",
        &plan.speaker_constraints,
    );
    push_query_plan_diagnostic(
        &mut diagnostics,
        "query_plan source_constraints",
        &plan.source_constraints,
    );
    push_query_plan_diagnostic(
        &mut diagnostics,
        "query_plan context_terms",
        &plan.context_terms,
    );
    push_query_plan_diagnostic(
        &mut diagnostics,
        "query_plan important_terms",
        &plan.important_terms,
    );
    push_query_plan_diagnostic(
        &mut diagnostics,
        "query_plan optional_terms",
        &plan.optional_terms,
    );
    push_query_plan_diagnostic(
        &mut diagnostics,
        "query_plan dropped_terms",
        &plan.dropped_terms,
    );
    push_query_plan_diagnostic(
        &mut diagnostics,
        "query_plan phrase_probes",
        &plan.phrase_probes,
    );
    if let Some(query) = &plan.fts_all_terms_query {
        push_unique_diagnostic(&mut diagnostics, format!("query_plan fts_all={query}"));
    }
    if let Some(query) = &plan.fts_any_terms_query {
        push_unique_diagnostic(&mut diagnostics, format!("query_plan fts_any={query}"));
    }
    if let Some(query) = &plan.focus_fts_all_terms_query {
        push_unique_diagnostic(
            &mut diagnostics,
            format!("query_plan focus_fts_all={query}"),
        );
    }
    if let Some(query) = &plan.focus_fts_any_terms_query {
        push_unique_diagnostic(
            &mut diagnostics,
            format!("query_plan focus_fts_any={query}"),
        );
    }
    if let Some(query) = &plan.context_fts_all_terms_query {
        push_unique_diagnostic(
            &mut diagnostics,
            format!("query_plan context_fts_all={query}"),
        );
    }
    push_query_plan_diagnostic(
        &mut diagnostics,
        "query_plan singletons",
        &plan.fts_singleton_queries,
    );
    push_query_plan_diagnostic(
        &mut diagnostics,
        "query_plan focus_singletons",
        &plan.focus_fts_singleton_queries,
    );
    diagnostics
}

fn push_query_plan_diagnostic(diagnostics: &mut Vec<String>, label: &str, values: &[String]) {
    if values.is_empty() {
        return;
    }
    push_unique_diagnostic(diagnostics, format!("{label}={}", values.join(",")));
}

fn append_speaker_match_diagnostics(
    diagnostics: &mut Vec<String>,
    speaker_match: &SpeakerSourceMatch,
) {
    push_unique_diagnostic(diagnostics, "speaker_source_match=true".to_string());
    push_unique_diagnostic(
        diagnostics,
        format!("speaker_source_match_source={}", speaker_match.source),
    );
    push_unique_diagnostic(
        diagnostics,
        format!("speaker_source_match_label={}", speaker_match.matched_label),
    );
    push_unique_diagnostic(
        diagnostics,
        format!(
            "speaker_source_match_confidence={:.2}",
            speaker_match.confidence
        ),
    );
}

fn push_unique_diagnostic(diagnostics: &mut Vec<String>, value: String) {
    if !diagnostics.contains(&value) {
        diagnostics.push(value);
    }
}

fn is_fuzzy_caption_query_term(term: &str) -> bool {
    (3..=12).contains(&term.len())
        && term.chars().all(|ch| ch.is_ascii_alphanumeric())
        && consonant_signature(term).len() >= 2
}

fn is_caption_spelling_variant(query: &str, candidate: &str) -> bool {
    if query == candidate || !is_fuzzy_caption_query_term(candidate) {
        return false;
    }
    if consonant_signature(query) != consonant_signature(candidate) {
        return false;
    }
    levenshtein_distance(query, candidate) <= 2
}

fn consonant_signature(input: &str) -> String {
    input
        .chars()
        .filter(|ch| {
            ch.is_ascii_alphanumeric()
                && !matches!(ch.to_ascii_lowercase(), 'a' | 'e' | 'i' | 'o' | 'u' | 'y')
        })
        .map(|ch| ch.to_ascii_lowercase())
        .collect()
}

fn levenshtein_distance(left: &str, right: &str) -> usize {
    let right_chars = right.chars().collect::<Vec<_>>();
    let mut previous = (0..=right_chars.len()).collect::<Vec<_>>();
    let mut current = vec![0; right_chars.len() + 1];

    for (left_index, left_ch) in left.chars().enumerate() {
        current[0] = left_index + 1;
        for (right_index, right_ch) in right_chars.iter().enumerate() {
            let substitution = previous[right_index] + usize::from(left_ch != *right_ch);
            let insertion = current[right_index] + 1;
            let deletion = previous[right_index + 1] + 1;
            current[right_index + 1] = substitution.min(insertion).min(deletion);
        }
        std::mem::swap(&mut previous, &mut current);
    }

    previous[right_chars.len()]
}

fn text_contains_any_query_term(text: &str, terms: &[String]) -> bool {
    query_search_terms(text)
        .into_iter()
        .any(|term| terms.iter().any(|query_term| query_term == &term))
}

fn text_contains_all_query_terms(text: &str, terms: &[String]) -> bool {
    let text_terms = query_search_terms(text);
    terms
        .iter()
        .all(|query_term| text_terms.iter().any(|term| term == query_term))
}

fn text_contains_all_query_prefixes(text: &str, prefixes: &[String]) -> bool {
    let text_terms = query_search_terms(text);
    prefixes
        .iter()
        .all(|prefix| text_terms.iter().any(|term| term.starts_with(prefix)))
}

fn matching_text_terms_for_prefixes(text: &str, prefixes: &[String]) -> Vec<String> {
    let mut terms = Vec::new();
    for text_term in query_search_terms(text) {
        if prefixes.iter().any(|prefix| text_term.starts_with(prefix))
            && !terms.contains(&text_term)
        {
            terms.push(text_term);
        }
    }
    terms
}

fn timed_caption_term_start(raw_text: &str, terms: &[String]) -> Option<TimeMs> {
    let lower = raw_text.to_ascii_lowercase();
    let mut best = None;

    for term in terms {
        for (index, _) in lower.match_indices(term) {
            if !is_raw_word_boundary(&lower, index, index + term.len()) {
                continue;
            }
            let Some(timestamp) = first_vtt_timestamp_tag(&raw_text[index + term.len()..]) else {
                continue;
            };
            best = Some(best.map_or(timestamp, |current: TimeMs| current.min(timestamp)));
        }
    }

    best
}

fn is_raw_word_boundary(input: &str, start: usize, end: usize) -> bool {
    let before = input[..start].chars().next_back();
    let after = input[end..].chars().next();
    !before.is_some_and(|ch| ch.is_ascii_alphanumeric() || ch == '_')
        && !after.is_some_and(|ch| ch.is_ascii_alphanumeric() || ch == '_')
}

fn first_vtt_timestamp_tag(input: &str) -> Option<TimeMs> {
    let mut rest = input.trim_start();
    loop {
        let after_open = rest.strip_prefix('<')?;
        let (tag, after_tag) = after_open.split_once('>')?;
        let tag = tag.trim();
        if let Ok(timestamp) = TimeMs::parse_vtt(tag) {
            return Some(timestamp);
        }
        if tag.starts_with('/') || tag.starts_with('c') {
            rest = after_tag.trim_start();
            continue;
        }
        return None;
    }
}

fn eval_result_matches(case: &SearchEvalCaseSummary, result: &SearchResult) -> bool {
    if let Some(expected_segment_id) = case.expected_segment_id {
        if result.segment_id != expected_segment_id {
            return false;
        }
    }
    if let Some(expected_media_id) = case.expected_media_id {
        if result.media_id != expected_media_id {
            return false;
        }
    }
    if let Some(expected_start_ms) = case.expected_start_ms {
        if (result.start_ms.0 - expected_start_ms.0).abs() > case.tolerance_ms {
            return false;
        }
    }
    case.expected_segment_id.is_some()
        || case.expected_media_id.is_some()
        || case.expected_start_ms.is_some()
}

#[cfg(feature = "semantic")]
fn validate_distance_metric(metric: &str) -> Result<()> {
    match metric {
        "cosine" | "dot" | "l2" => Ok(()),
        other => bail!("unsupported distance metric: {other}"),
    }
}

#[cfg(feature = "semantic")]
fn validate_embedding_provider(
    profile: &SemanticProfileForBuild,
    provider: &dyn EmbeddingProvider,
) -> Result<()> {
    if profile.embedding_model_key != provider.model_key() {
        bail!(
            "embedding provider model mismatch: profile uses {}, provider is {}",
            profile.embedding_model_key,
            provider.model_key()
        );
    }
    if !matches!(
        profile.embedding_provider.as_str(),
        "fake-local" | "fastembed-local"
    ) {
        bail!(
            "embedding provider {} is not available in the local semantic implementation",
            profile.embedding_provider
        );
    }
    if profile.dims != provider.dims() as i64 {
        bail!(
            "embedding provider dimension mismatch: profile uses {}, provider is {}",
            profile.dims,
            provider.dims()
        );
    }
    if profile.distance_metric != provider.distance_metric().as_str() {
        bail!(
            "embedding provider metric mismatch: profile uses {}, provider is {}",
            profile.distance_metric,
            provider.distance_metric().as_str()
        );
    }
    Ok(())
}

#[cfg(feature = "semantic")]
fn embed_semantic_query(profile: &SemanticProfileForBuild, query: &str) -> Result<Vec<f32>> {
    match profile.embedding_provider.as_str() {
        "fake-local" => {
            let mut provider = FakeEmbeddingProvider::new(
                profile.embedding_model_key.clone(),
                profile
                    .dims
                    .try_into()
                    .context("invalid embedding dimensions")?,
            );
            validate_embedding_provider(profile, &provider)?;
            provider.embed_query(query)
        }
        "fastembed-local" => {
            let model_path = profile.embedding_model_path.as_deref().with_context(|| {
                format!(
                    "embedding model {} does not have a local model_path",
                    profile.embedding_model_key
                )
            })?;
            let layout =
                FastEmbedModelLayout::from_metadata_json(&profile.embedding_model_metadata_json)?;
            let mut provider = FastEmbedEmbeddingProvider::from_model_dir_with_layout(
                profile.embedding_model_key.clone(),
                model_path,
                profile
                    .dims
                    .try_into()
                    .context("invalid embedding dimensions")?,
                DistanceMetric::parse(&profile.distance_metric)?,
                &layout,
            )?;
            validate_embedding_provider(profile, &provider)?;
            provider.embed_query(query)
        }
        other => bail!("embedding provider {other} is not available for local search"),
    }
}

#[cfg(feature = "semantic")]
fn mark_embedding_failed(
    conn: &Connection,
    profile_id: i64,
    segment_id: SegmentId,
    retrieval_text_sha256: &str,
    error_message: &str,
) -> Result<()> {
    conn.execute(
        "INSERT INTO semantic_index_state
         (profile_id, segment_id, retrieval_text_sha256, embedding_status, vector_status, error_message)
         VALUES (?1, ?2, ?3, 'failed', 'pending', ?4)
         ON CONFLICT(profile_id, segment_id) DO UPDATE SET
           retrieval_text_sha256 = excluded.retrieval_text_sha256,
           embedding_status = 'failed',
           error_message = excluded.error_message,
           updated_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now')",
        params![profile_id, segment_id.0, retrieval_text_sha256, error_message],
    )?;
    Ok(())
}

#[cfg(feature = "semantic")]
fn semantic_snippet(text: &str) -> String {
    const MAX_CHARS: usize = 220;
    let mut end = 0usize;
    for (count, (index, ch)) in text.char_indices().enumerate() {
        if count == MAX_CHARS {
            return format!("{}...", text[..end].trim_end());
        }
        end = index + ch.len_utf8();
    }
    text.to_string()
}

#[cfg(feature = "semantic")]
fn search_result_from_semantic_candidate(candidate: SemanticVectorCandidate) -> SearchResult {
    let start_ms = candidate.start_ms;
    let open_url = build_open_url(
        &candidate.source_kind,
        candidate.source_id.as_deref(),
        candidate.source_url.as_deref(),
        start_ms,
    );

    SearchResult {
        segment_id: candidate.segment_id,
        media_id: candidate.media_id,
        track_id: candidate.track_id,
        title: candidate.title,
        author: candidate.author,
        start_ms,
        end_ms: candidate.end_ms,
        context_start_ms: start_ms,
        timestamp: start_ms.format_display(),
        snippet: semantic_snippet(&candidate.segment_text),
        score: candidate.similarity as f64,
        source_url: candidate.source_url,
        open_url,
        chapter_title: None,
        chapter_start_ms: None,
        chapter_open_url: None,
        collection_titles: candidate.collection_titles,
        scores: None,
        matched_terms: Vec::new(),
        semantic_profile: None,
        collapsed_segment_ids: Vec::new(),
    }
}

#[cfg(feature = "semantic")]
fn hybrid_fusion_score(ranks: &CandidateRanks) -> f32 {
    let mut score = 0.0;
    if let Some(rank) = ranks.fts_phrase_rank {
        score += 1.00 * reciprocal_rank(rank, 60.0);
    }
    if let Some(rank) = ranks.fts_focus_rank {
        score += 1.10 * reciprocal_rank(rank, 60.0);
    } else if let Some(rank) = ranks.fts_terms_rank {
        score += 0.85 * reciprocal_rank(rank, 60.0);
    }
    if let Some(rank) = ranks.fts_context_rank {
        score += 0.40 * reciprocal_rank(rank, 60.0);
    }
    if let Some(rank) = ranks.retrieval_doc_focus_rank {
        score += 0.80 * reciprocal_rank(rank, 60.0);
    } else if let Some(rank) = ranks.retrieval_doc_fts_rank {
        score += 0.65 * reciprocal_rank(rank, 60.0);
    }
    if let Some(rank) = ranks.retrieval_doc_context_rank {
        score += 0.35 * reciprocal_rank(rank, 60.0);
    }
    if let Some(rank) = ranks.vector_rank {
        score += 0.95 * reciprocal_rank(rank, 60.0);
    }
    score
}

#[cfg(feature = "semantic")]
fn role_adjusted_hybrid_score(
    fusion_score: f32,
    ranks: &CandidateRanks,
    has_focus_match: bool,
    speaker_source_match: Option<&SpeakerSourceMatch>,
    role_aware_focus: bool,
    exact_focus_matches_found: bool,
) -> f32 {
    if !role_aware_focus {
        return fusion_score;
    }

    let mut score = fusion_score;
    if has_focus_match {
        score += 2.0;
        if let Some(rank) = ranks.fts_focus_rank {
            score += 0.60 * reciprocal_rank(rank, 10.0);
        }
        if let Some(rank) = ranks.retrieval_doc_focus_rank {
            score += 0.35 * reciprocal_rank(rank, 10.0);
        }
    } else if exact_focus_matches_found {
        score -= 4.0;
    }
    if let Some(speaker_source_match) = speaker_source_match {
        score += speaker_source_boost(speaker_source_match);
    }
    if ranks.fts_context_rank.is_some() || ranks.retrieval_doc_context_rank.is_some() {
        score += 0.15;
    }
    score
}

#[cfg(feature = "semantic")]
fn speaker_source_boost(speaker_source_match: &SpeakerSourceMatch) -> f32 {
    let base = match speaker_source_match.source.as_str() {
        "segment_speaker_summary" | "speaker_turn" => 0.55,
        "vtt_voice_tag" => 0.50,
        "media_hint" | "collection_hint"
            if speaker_source_match.scope.contains("primary_speaker") =>
        {
            0.45
        }
        "media_hint" | "collection_hint" => 0.30,
        "raw_vtt" => 0.18,
        "title_author_collection" => 0.12,
        _ => 0.10,
    };
    base * speaker_source_match.confidence.clamp(0.0, 1.0)
}

#[cfg(feature = "semantic")]
fn role_aware_semantic_query(plan: &QueryPlan) -> String {
    if plan.focus_terms.is_empty() || !should_use_focus_first_probes(plan) {
        return plan.semantic_query.clone();
    }
    let focus = plan.focus_terms.join(" ");
    let context = plan
        .speaker_constraints
        .iter()
        .chain(plan.source_constraints.iter())
        .chain(plan.context_terms.iter())
        .cloned()
        .collect::<Vec<_>>();
    if context.is_empty() {
        return focus;
    }
    format!(
        "mentions {focus}; speaker/source context {}",
        context.join(" ")
    )
}

#[cfg(feature = "semantic")]
fn role_aware_rerank_query(plan: &QueryPlan) -> String {
    if plan.focus_terms.is_empty() || !should_use_focus_first_probes(plan) {
        return plan.original_query.clone();
    }
    let focus = plan.focus_terms.join(" ");
    let context = plan
        .speaker_constraints
        .iter()
        .chain(plan.source_constraints.iter())
        .cloned()
        .collect::<Vec<_>>();
    if context.is_empty() {
        return format!("Find transcript segments where the topic is {focus}.");
    }
    format!(
        "Find transcript segments where the topic is {focus}. Prefer source/speaker context {}. Do not rank context-only segments highly.",
        context.join(" ")
    )
}

fn matched_query_terms(result: &SearchResult, query_terms: &[String]) -> Vec<String> {
    let mut haystack = format!("{} {}", result.title, result.snippet).to_ascii_lowercase();
    if let Some(author) = &result.author {
        haystack.push(' ');
        haystack.push_str(&author.to_ascii_lowercase());
    }
    for collection in &result.collection_titles {
        haystack.push(' ');
        haystack.push_str(&collection.to_ascii_lowercase());
    }

    query_terms
        .iter()
        .filter(|term| haystack.contains(term.as_str()))
        .cloned()
        .collect()
}

#[cfg(feature = "semantic")]
fn apply_hybrid_rerank(
    profile: &SemanticProfileForBuild,
    query: &str,
    candidates: &mut [HybridSearchCandidate],
) {
    const RERANK_LIMIT: usize = 80;

    let Some(model_key) = profile.reranker_model_key.as_deref() else {
        return;
    };
    let Some(provider_name) = profile.reranker_provider.as_deref() else {
        add_rerank_warning(
            candidates,
            format!("reranker model {model_key} is missing provider metadata"),
        );
        return;
    };
    let rerank_count = candidates.len().min(RERANK_LIMIT);
    if rerank_count == 0 {
        return;
    }

    let rerank_candidates = candidates
        .iter()
        .take(rerank_count)
        .enumerate()
        .map(|(index, candidate)| RerankCandidate {
            segment_id: candidate.result.segment_id,
            text: rerank_document(&candidate.result),
            initial_rank: index + 1,
            initial_score: candidate.fusion_score,
        })
        .collect::<Vec<_>>();

    let hits = match provider_name {
        "fake-local" => {
            let mut provider = FakeRerankerProvider::new(model_key);
            provider.rerank(query, &rerank_candidates)
        }
        "fastembed-local" => {
            let Some(model_path) = profile.reranker_model_path.as_deref() else {
                add_rerank_warning(
                    candidates,
                    format!("reranker model {model_key} does not have a local model_path"),
                );
                return;
            };
            let layout = profile
                .reranker_model_metadata_json
                .as_deref()
                .map(FastEmbedModelLayout::from_metadata_json)
                .transpose();
            let layout = match layout {
                Ok(layout) => layout.unwrap_or_default(),
                Err(error) => {
                    add_rerank_warning(
                        candidates,
                        format!("reranker model {model_key} has invalid layout metadata: {error}"),
                    );
                    return;
                }
            };
            match FastEmbedRerankerProvider::from_model_dir_with_layout(
                model_key, model_path, &layout,
            ) {
                Ok(mut provider) => provider.rerank(query, &rerank_candidates),
                Err(error) => Err(error),
            }
        }
        other => {
            add_rerank_warning(
                candidates,
                format!("reranker provider {other} is unavailable; using fused order"),
            );
            return;
        }
    };
    let hits = match hits {
        Ok(hits) => hits,
        Err(error) => {
            add_rerank_warning(
                candidates,
                format!("reranker {model_key} failed: {error}; using fused order"),
            );
            return;
        }
    };
    let hits_by_segment = hits
        .into_iter()
        .map(|hit| (hit.segment_id, hit))
        .collect::<HashMap<_, _>>();
    let max_fusion_score = candidates
        .iter()
        .take(rerank_count)
        .map(|candidate| candidate.fusion_score)
        .fold(0.0_f32, f32::max)
        .max(f32::EPSILON);

    for candidate in candidates.iter_mut().take(rerank_count) {
        let Some(hit) = hits_by_segment.get(&candidate.result.segment_id) else {
            continue;
        };
        let normalized_fusion_score = candidate.fusion_score / max_fusion_score;
        let final_score = 0.35 * normalized_fusion_score + 0.65 * hit.score;
        candidate.result.score = final_score as f64;
        if let Some(scores) = candidate.result.scores.as_mut() {
            scores.reranker_score = Some(hit.score);
            scores.final_score = final_score;
        }
    }
}

#[cfg(feature = "semantic")]
fn rerank_document(result: &SearchResult) -> String {
    let author = result.author.as_deref().unwrap_or("unknown author");
    let snippet = result.snippet.replace("[[", "").replace("]]", "");
    bounded_text(
        &format!(
            "{} - {}\n[{}]\n{}",
            result.title, author, result.timestamp, snippet
        ),
        2_000,
    )
}

#[cfg(feature = "semantic")]
fn bounded_text(text: &str, max_chars: usize) -> String {
    let mut end = text.len();
    for (count, (index, _)) in text.char_indices().enumerate() {
        if count == max_chars {
            end = index;
            break;
        }
    }
    text[..end].to_string()
}

#[cfg(feature = "semantic")]
fn add_rerank_warning(candidates: &mut [HybridSearchCandidate], warning: String) {
    for candidate in candidates {
        if let Some(scores) = candidate.result.scores.as_mut() {
            if !scores.warnings.contains(&warning) {
                scores.warnings.push(warning.clone());
            }
        }
    }
}

#[cfg(feature = "semantic")]
fn sha256_hex(bytes: &[u8]) -> String {
    let digest = Sha256::digest(bytes);
    format!("{digest:x}")
}

fn build_open_url(
    source_kind: &str,
    source_id: Option<&str>,
    source_url: Option<&str>,
    start_ms: TimeMs,
) -> Option<String> {
    if source_kind == "youtube" {
        let seconds = start_ms.seconds_floor();
        if let Some(source_id) = source_id {
            return Some(format!(
                "https://www.youtube.com/watch?v={source_id}&t={seconds}s"
            ));
        }
        if let Some(source_url) = source_url {
            let separator = if source_url.contains('?') { '&' } else { '?' };
            return Some(format!("{source_url}{separator}t={seconds}s"));
        }
    }
    None
}

fn build_target(
    source_kind: &str,
    source_id: Option<&str>,
    source_url: Option<&str>,
    local_path: Option<&str>,
    start_ms: TimeMs,
) -> Option<(String, bool)> {
    build_open_url(source_kind, source_id, source_url, start_ms)
        .map(|url| (url, true))
        .or_else(|| local_path.map(|path| (path.to_string(), false)))
}

#[cfg(test)]
mod tests {
    use super::*;
    use fim_caption::{build_segments, normalize_search_text, SegmentOptions};

    #[test]
    fn imports_segments_and_searches_with_fts() {
        let mut database = Database::open_in_memory().unwrap();
        let media_id = database
            .upsert_media(&NewMediaItem {
                source_kind: "manual_caption".to_string(),
                source_id: Some("fixture".to_string()),
                source_url: Some("https://example.com/demo".to_string()),
                canonical_url: None,
                local_path: None,
                content_hash: None,
                title: "Demo Video".to_string(),
                author: Some("Example".to_string()),
                duration_ms: Some(TimeMs(6_000)),
                thumbnail_url: None,
                metadata_json: "{}".to_string(),
            })
            .unwrap();

        let cues = vec![
            CueDraft {
                start_ms: TimeMs(1_000),
                end_ms: TimeMs(3_000),
                text: "Rollback".to_string(),
                raw_text: "Rollback".to_string(),
            },
            CueDraft {
                start_ms: TimeMs(3_000),
                end_ms: TimeMs(5_000),
                text: "networking lets the client predict.".to_string(),
                raw_text: "networking lets the client predict.".to_string(),
            },
        ];
        let (track_id, persisted) = database
            .insert_track_with_cues(
                &NewTextTrack {
                    media_id,
                    kind: "manual_captions".to_string(),
                    language: Some("en".to_string()),
                    format: "vtt".to_string(),
                    source_path: None,
                    is_preferred: true,
                    metadata_json: "{}".to_string(),
                },
                &cues,
            )
            .unwrap();
        let segments = build_segments(
            &persisted,
            SegmentOptions {
                min_duration_ms: 1_000,
                ..SegmentOptions::default()
            },
        );
        database
            .replace_segments(media_id, track_id, &segments)
            .unwrap();

        let results = database
            .search(&SearchOptions {
                query: "rollback networking".to_string(),
                mode: QueryMode::Auto,
                semantic_profile: None,
                explain: false,
                offline: true,
                media_id: None,
                collection_id: None,
                limit: 10,
            })
            .unwrap();

        assert_eq!(results.len(), 1);
        assert_eq!(results[0].title, "Demo Video");
        assert_eq!(results[0].timestamp, "00:01");
        assert!(results[0].snippet.contains("[[rollback networking]]"));
    }

    #[test]
    fn query_plan_keeps_meaningful_terms_from_long_query() {
        let plan = plan_query(
            "There was a video where Alex talks about Bjarne",
            &QueryPlannerOptions::default(),
        )
        .unwrap();

        assert_eq!(plan.important_terms, vec!["alex", "bjarne"]);
        assert!(plan
            .fts_singleton_queries
            .contains(&"\"bjarne\"".to_string()));
        assert!(!plan.important_terms.contains(&"there".to_string()));
        assert!(!plan.important_terms.contains(&"video".to_string()));
    }

    #[test]
    fn auto_search_long_natural_language_query_finds_rare_term() {
        let mut database = Database::open_in_memory().unwrap();
        let media_id = database
            .upsert_media(&NewMediaItem {
                source_kind: "manual_caption".to_string(),
                source_id: Some("bjarne-fixture".to_string()),
                source_url: None,
                canonical_url: None,
                local_path: None,
                content_hash: None,
                title: "Programming Interview".to_string(),
                author: None,
                duration_ms: Some(TimeMs(6_000)),
                thumbnail_url: None,
                metadata_json: "{}".to_string(),
            })
            .unwrap();
        let cues = vec![CueDraft {
            start_ms: TimeMs(1_000),
            end_ms: TimeMs(4_000),
            text: "for example bjarne explains the tradeoff".to_string(),
            raw_text: "for example bjarne explains the tradeoff".to_string(),
        }];
        let (track_id, persisted) = database
            .insert_track_with_cues(
                &NewTextTrack {
                    media_id,
                    kind: "manual_captions".to_string(),
                    language: Some("en".to_string()),
                    format: "vtt".to_string(),
                    source_path: None,
                    is_preferred: true,
                    metadata_json: "{}".to_string(),
                },
                &cues,
            )
            .unwrap();
        let segment_text = "for example bjarne explains the tradeoff";
        let segments = vec![SegmentDraft {
            position: 0,
            start_ms: TimeMs(1_000),
            end_ms: TimeMs(4_000),
            text: segment_text.to_string(),
            normalized_text: normalize_search_text(segment_text),
            cue_start_id: persisted[0].id,
            cue_end_id: persisted[0].id,
            segmenter_version: "test".to_string(),
        }];
        database
            .replace_segments(media_id, track_id, &segments)
            .unwrap();

        let results = database
            .search(&SearchOptions {
                query: "There was a video where Alex talks about Bjarne".to_string(),
                mode: QueryMode::Auto,
                semantic_profile: None,
                explain: true,
                offline: true,
                media_id: None,
                collection_id: None,
                limit: 10,
            })
            .unwrap();

        assert_eq!(results.len(), 1);
        assert_eq!(results[0].title, "Programming Interview");
        assert!(results[0].snippet.contains("[[bjarne]]"));
        let scores = results[0].scores.as_ref().unwrap();
        assert!(scores
            .warnings
            .iter()
            .any(|warning| warning.contains("dropped_terms=there,was,a,video,where,talks,about")));
        assert!(scores
            .warnings
            .iter()
            .any(|warning| warning == "query_plan matched_probe=focus_all"));
        assert_eq!(results[0].matched_terms, vec!["bjarne".to_string()]);

        let lexical_results = database
            .search(&SearchOptions {
                query: "There was a video where Alex talks about Bjarne".to_string(),
                mode: QueryMode::Lexical,
                semantic_profile: None,
                explain: true,
                offline: true,
                media_id: None,
                collection_id: None,
                limit: 10,
            })
            .unwrap();

        assert_eq!(lexical_results.len(), 1);
        assert_eq!(lexical_results[0].title, "Programming Interview");
        assert!(lexical_results[0].snippet.contains("[[bjarne]]"));
        let lexical_scores = lexical_results[0].scores.as_ref().unwrap();
        assert!(lexical_scores
            .warnings
            .iter()
            .any(|warning| warning == "query_plan matched_probe=focus_all"));

        let phrase_results = database
            .search(&SearchOptions {
                query: "There was a video where Alex talks about Bjarne".to_string(),
                mode: QueryMode::Phrase,
                semantic_profile: None,
                explain: false,
                offline: true,
                media_id: None,
                collection_id: None,
                limit: 10,
            })
            .unwrap();

        assert!(phrase_results.is_empty());
    }

    #[test]
    fn auto_search_role_query_does_not_backfill_speaker_only_results() {
        let mut database = Database::open_in_memory().unwrap();
        insert_role_distractor_corpus(&mut database);

        let results = database
            .search(&role_query_options(
                "alex talks about bjarne",
                QueryMode::Auto,
                None,
            ))
            .unwrap();

        assert_bjarne_focus_results(&results, 4);
        assert!(results[0]
            .scores
            .as_ref()
            .unwrap()
            .warnings
            .iter()
            .any(|warning| warning.contains("query_plan focus_terms=bjarne")));
        assert!(results[0]
            .scores
            .as_ref()
            .unwrap()
            .warnings
            .iter()
            .any(|warning| warning.contains("query_plan speaker_constraints=alex")));
        assert_eq!(results[0].matched_terms, vec!["bjarne".to_string()]);
    }

    #[test]
    fn insert_track_preserves_vtt_voice_tag_metadata() {
        let mut database = Database::open_in_memory().unwrap();
        let media_id = insert_role_distractor_corpus(&mut database);

        let metadata_json: String = database
            .conn
            .query_row(
                "SELECT cue.metadata_json
                 FROM cue
                 JOIN text_track ON text_track.id = cue.track_id
                 WHERE text_track.media_id = ?1
                   AND cue.raw_text LIKE '<v Alex>%'
                 LIMIT 1",
                params![media_id.0],
                |row| row.get(0),
            )
            .unwrap();

        assert_eq!(
            metadata_json,
            serde_json::json!({
                "speaker": "Alex",
                "speaker_source": "vtt_voice_tag"
            })
            .to_string()
        );
    }

    #[test]
    fn rebuild_vtt_speaker_turns_merges_adjacent_tags_and_summarizes_segments() {
        let mut database = Database::open_in_memory().unwrap();
        let media_id = insert_searchable_fixture_media(&mut database, "speaker-merge", "seed");
        let alex_id = database
            .upsert_speaker(&NewSpeaker {
                display_name: "Alex".to_string(),
                canonical_name: Some("alex".to_string()),
                metadata_json: "{}".to_string(),
            })
            .unwrap();
        database
            .upsert_speaker_alias(&NewSpeakerAlias {
                speaker_id: alex_id,
                alias: "Alex".to_string(),
                scope_kind: "global".to_string(),
                scope_id: None,
                confidence: 1.0,
                source: "user".to_string(),
                metadata_json: "{}".to_string(),
            })
            .unwrap();

        let cues = vec![
            CueDraft {
                start_ms: TimeMs(0),
                end_ms: TimeMs(1_000),
                text: "first thought".to_string(),
                raw_text: "<v Alex>first thought</v>".to_string(),
            },
            CueDraft {
                start_ms: TimeMs(2_200),
                end_ms: TimeMs(3_000),
                text: "second thought".to_string(),
                raw_text: "<v Alex>second thought</v>".to_string(),
            },
        ];
        let (track_id, persisted) = database
            .insert_track_with_cues(
                &NewTextTrack {
                    media_id,
                    kind: "manual_captions".to_string(),
                    language: Some("en".to_string()),
                    format: "vtt".to_string(),
                    source_path: None,
                    is_preferred: true,
                    metadata_json: "{}".to_string(),
                },
                &cues,
            )
            .unwrap();
        database
            .replace_segments(
                media_id,
                track_id,
                &[SegmentDraft {
                    position: 0,
                    start_ms: TimeMs(0),
                    end_ms: TimeMs(3_000),
                    text: "first thought second thought".to_string(),
                    normalized_text: normalize_search_text("first thought second thought"),
                    cue_start_id: persisted[0].id,
                    cue_end_id: persisted[1].id,
                    segmenter_version: "test".to_string(),
                }],
            )
            .unwrap();
        let segment_id = database
            .conn
            .query_row(
                "SELECT id
                 FROM segment
                 WHERE media_id = ?1 AND track_id = ?2
                 ORDER BY id DESC
                 LIMIT 1",
                params![media_id.0, track_id.0],
                |row| row.get::<_, i64>(0).map(SegmentId),
            )
            .unwrap();

        let summary = database.rebuild_vtt_speaker_turns(Some(media_id)).unwrap();
        let turns = database.speaker_turns_for_media(media_id).unwrap();
        let segment_summary = database
            .segment_speaker_summary(segment_id)
            .unwrap()
            .unwrap();

        assert_eq!(summary.media_seen, 1);
        assert_eq!(summary.turns_written, 1);
        assert_eq!(summary.cue_assignments_written, 2);
        assert_eq!(summary.segment_summaries_written, 1);
        assert_eq!(turns.len(), 1);
        assert_eq!(turns[0].start_ms, TimeMs(0));
        assert_eq!(turns[0].end_ms, TimeMs(3_000));
        assert_eq!(turns[0].speaker_id, Some(alex_id));
        assert_eq!(turns[0].speaker_display_name.as_deref(), Some("Alex"));
        assert_eq!(segment_summary.primary_speaker_id, Some(alex_id));
        assert_eq!(
            segment_summary.primary_local_speaker_label.as_deref(),
            Some("Alex")
        );
    }

    #[test]
    fn speaker_aliases_are_null_safe_and_collection_hints_inherit() {
        let mut database = Database::open_in_memory().unwrap();
        let media_id = insert_searchable_fixture_media(&mut database, "speaker-hint", "topic");
        let collection_id = database
            .upsert_collection(&NewCollection {
                kind: "youtube_playlist".to_string(),
                source_id: Some("PL-speaker".to_string()),
                source_url: None,
                title: "Speaker Playlist".to_string(),
                author: None,
                metadata_json: "{}".to_string(),
            })
            .unwrap();
        database
            .link_collection_item(collection_id, media_id, Some(0))
            .unwrap();
        let alex_id = database
            .upsert_speaker(&NewSpeaker {
                display_name: "Alex".to_string(),
                canonical_name: Some("alex".to_string()),
                metadata_json: "{}".to_string(),
            })
            .unwrap();
        let first_alias = database
            .upsert_speaker_alias(&NewSpeakerAlias {
                speaker_id: alex_id,
                alias: "Alex".to_string(),
                scope_kind: "global".to_string(),
                scope_id: None,
                confidence: 0.9,
                source: "user".to_string(),
                metadata_json: "{}".to_string(),
            })
            .unwrap();
        let second_alias = database
            .upsert_speaker_alias(&NewSpeakerAlias {
                speaker_id: alex_id,
                alias: "  ALEX  ".to_string(),
                scope_kind: "global".to_string(),
                scope_id: None,
                confidence: 1.0,
                source: "user".to_string(),
                metadata_json: "{}".to_string(),
            })
            .unwrap();
        database
            .add_collection_speaker_hint(&NewCollectionSpeakerHint {
                collection_id,
                speaker_id: alex_id,
                role: "source".to_string(),
                confidence: 0.6,
                source: "metadata".to_string(),
                metadata_json: "{}".to_string(),
            })
            .unwrap();

        let alias_count: i64 = database
            .conn
            .query_row("SELECT COUNT(*) FROM speaker_alias", [], |row| row.get(0))
            .unwrap();
        let inherited = database
            .media_source_match(media_id, &["alex".to_string()])
            .unwrap()
            .unwrap();

        assert_eq!(first_alias, second_alias);
        assert_eq!(alias_count, 1);
        assert_eq!(inherited.speaker_id, Some(alex_id));
        assert_eq!(inherited.source, "collection_hint");
        assert!(inherited.scope.contains("source:metadata"));
        assert!(inherited.confidence >= 0.6);
    }

    #[test]
    fn diarization_import_accepts_ms_and_seconds_and_resolves_after_alias() {
        let mut database = Database::open_in_memory().unwrap();
        let media_id = insert_searchable_fixture_media(&mut database, "diarization", "seed");
        let turns_json = serde_json::json!({
            "turns": [
                {"speaker": "SPEAKER_00", "start_ms": 0, "end_ms": 900},
                {"speaker": "SPEAKER_00", "start": 1.0, "end": 1.8}
            ]
        })
        .to_string();

        let unresolved = database
            .import_speaker_turns_json(media_id, &turns_json, "diarization", Some("cluster-v1"))
            .unwrap();
        let unresolved_turns = database.speaker_turns_for_media(media_id).unwrap();
        assert_eq!(unresolved.turns_written, 2);
        assert!(unresolved_turns
            .iter()
            .all(|turn| turn.speaker_id.is_none()));

        let alex_id = database
            .upsert_speaker(&NewSpeaker {
                display_name: "Alex".to_string(),
                canonical_name: Some("alex".to_string()),
                metadata_json: "{}".to_string(),
            })
            .unwrap();
        database
            .upsert_speaker_alias(&NewSpeakerAlias {
                speaker_id: alex_id,
                alias: "SPEAKER_00".to_string(),
                scope_kind: "global".to_string(),
                scope_id: None,
                confidence: 0.95,
                source: "user".to_string(),
                metadata_json: "{}".to_string(),
            })
            .unwrap();

        let resolved = database
            .import_speaker_turns_json(media_id, &turns_json, "diarization", Some("cluster-v1"))
            .unwrap();
        let turns = database.speaker_turns_for_media(media_id).unwrap();
        let segment_summary = database
            .segment_speaker_summary(SegmentId(1))
            .unwrap()
            .unwrap();

        assert_eq!(resolved.turns_deleted, 2);
        assert_eq!(resolved.turns_written, 2);
        assert_eq!(turns[0].speaker_id, Some(alex_id));
        assert_eq!(turns[1].start_ms, TimeMs(1_000));
        assert_eq!(turns[1].end_ms, TimeMs(1_800));
        assert_eq!(segment_summary.primary_speaker_id, Some(alex_id));
    }

    #[test]
    fn search_explain_includes_speaker_source_match_after_vtt_rebuild() {
        let mut database = Database::open_in_memory().unwrap();
        let media_id = insert_role_distractor_corpus(&mut database);
        database.rebuild_vtt_speaker_turns(Some(media_id)).unwrap();

        let results = database
            .search(&role_query_options(
                "alex talks about bjarne",
                QueryMode::Auto,
                None,
            ))
            .unwrap();
        let warnings = &results[0].scores.as_ref().unwrap().warnings;

        assert!(warnings
            .iter()
            .any(|warning| warning == "speaker_source_match=true"));
        assert!(warnings
            .iter()
            .any(|warning| warning.starts_with("speaker_source_match_source=")));
        assert!(warnings
            .iter()
            .any(|warning| warning.starts_with("speaker_source_match_label=Alex")));
        assert!(warnings
            .iter()
            .any(|warning| warning.starts_with("speaker_source_match_confidence=")));
    }

    #[test]
    fn lexical_search_role_query_does_not_backfill_speaker_only_results() {
        let mut database = Database::open_in_memory().unwrap();
        insert_role_distractor_corpus(&mut database);

        let results = database
            .search(&role_query_options(
                "alex talks about bjarne",
                QueryMode::Lexical,
                None,
            ))
            .unwrap();

        assert_bjarne_focus_results(&results, 4);
        assert_eq!(results[0].matched_terms, vec!["bjarne".to_string()]);
    }

    #[test]
    fn single_term_role_query_still_allows_that_entity() {
        let mut database = Database::open_in_memory().unwrap();
        insert_role_distractor_corpus(&mut database);

        let results = database
            .search(&role_query_options("alex", QueryMode::Auto, None))
            .unwrap();

        assert!(!results.is_empty());
        assert!(results
            .iter()
            .any(|result| clean_result_snippet(result).contains("alex")));
    }

    #[test]
    fn reverse_role_query_focuses_on_alex() {
        let mut database = Database::open_in_memory().unwrap();
        insert_role_distractor_corpus(&mut database);

        let results = database
            .search(&role_query_options(
                "bjarne talks about alex",
                QueryMode::Auto,
                None,
            ))
            .unwrap();

        assert!(!results.is_empty());
        assert!(clean_result_snippet(&results[0]).contains("alex"));
        assert_eq!(results[0].matched_terms, vec!["alex".to_string()]);
    }

    #[test]
    fn original_long_sentence_role_query_prioritizes_focus() {
        let mut database = Database::open_in_memory().unwrap();
        insert_role_distractor_corpus(&mut database);

        let results = database
            .search(&role_query_options(
                "There was a video where Alex talks about Bjarne",
                QueryMode::Auto,
                None,
            ))
            .unwrap();

        assert_bjarne_focus_results(&results, 4);
    }

    #[test]
    fn auto_search_expands_caption_spelling_and_refines_to_word_time() {
        let mut database = Database::open_in_memory().unwrap();
        let media_id = database
            .upsert_media(&NewMediaItem {
                source_kind: "youtube".to_string(),
                source_id: Some("abc123".to_string()),
                source_url: Some("https://www.youtube.com/watch?v=abc123".to_string()),
                canonical_url: None,
                local_path: None,
                content_hash: None,
                title: "MIPS Lecture".to_string(),
                author: None,
                duration_ms: Some(TimeMs(2_000_000)),
                thumbnail_url: None,
                metadata_json: "{}".to_string(),
            })
            .unwrap();
        let cues = vec![
            CueDraft {
                start_ms: TimeMs(1_910_720),
                end_ms: TimeMs(1_913_870),
                text: "called meeps heard of any of you heard of M".to_string(),
                raw_text: "called\nmeeps<00:31:51.720><c> heard</c>".to_string(),
            },
            CueDraft {
                start_ms: TimeMs(1_921_760),
                end_ms: TimeMs(1_925_190),
                text: "called SGI and we were making meeps".to_string(),
                raw_text: "called SGI and we were making\nmeeps<00:32:05.190><c> based</c>"
                    .to_string(),
            },
            CueDraft {
                start_ms: TimeMs(1_929_720),
                end_ms: TimeMs(1_933_389),
                text: "owned mips uh so he knows a little bit".to_string(),
                raw_text: "owned\nmips<00:32:10.720><c> uh</c>".to_string(),
            },
        ];
        let (track_id, persisted) = database
            .insert_track_with_cues(
                &NewTextTrack {
                    media_id,
                    kind: "auto_captions".to_string(),
                    language: Some("en".to_string()),
                    format: "vtt".to_string(),
                    source_path: None,
                    is_preferred: true,
                    metadata_json: "{}".to_string(),
                },
                &cues,
            )
            .unwrap();
        let first_segment_text = "called meeps heard of any of you heard of M \
            called SGI and we were making meeps owned mips uh so he knows a little bit";
        let second_segment_text = "owned mips uh so he knows a little bit";
        let segments = vec![
            SegmentDraft {
                position: 0,
                start_ms: TimeMs(1_894_230),
                end_ms: TimeMs(1_933_389),
                text: first_segment_text.to_string(),
                normalized_text: normalize_search_text(first_segment_text),
                cue_start_id: persisted[0].id,
                cue_end_id: persisted[2].id,
                segmenter_version: "test".to_string(),
            },
            SegmentDraft {
                position: 1,
                start_ms: TimeMs(1_929_720),
                end_ms: TimeMs(1_933_389),
                text: second_segment_text.to_string(),
                normalized_text: normalize_search_text(second_segment_text),
                cue_start_id: persisted[2].id,
                cue_end_id: persisted[2].id,
                segmenter_version: "test".to_string(),
            },
        ];
        database
            .replace_segments(media_id, track_id, &segments)
            .unwrap();

        let results = database
            .search(&SearchOptions {
                query: "mips".to_string(),
                mode: QueryMode::Auto,
                semantic_profile: None,
                explain: false,
                offline: true,
                media_id: None,
                collection_id: None,
                limit: 10,
            })
            .unwrap();

        assert_eq!(results.len(), 2);
        assert_eq!(results[0].timestamp, "31:51");
        assert_eq!(results[0].start_ms, TimeMs(1_911_720));
        assert_eq!(results[0].context_start_ms, TimeMs(1_894_230));
        assert_eq!(
            results[0].open_url.as_deref(),
            Some("https://www.youtube.com/watch?v=abc123&t=1911s")
        );
        assert!(results[0].snippet.contains("[[meeps]]"));
    }

    #[test]
    fn auto_search_refines_exact_and_prefix_match_to_word_time() {
        let mut database = Database::open_in_memory().unwrap();
        let media_id = database
            .upsert_media(&NewMediaItem {
                source_kind: "youtube".to_string(),
                source_id: Some("abc123".to_string()),
                source_url: Some("https://www.youtube.com/watch?v=abc123".to_string()),
                canonical_url: None,
                local_path: None,
                content_hash: None,
                title: "Programming Conversations".to_string(),
                author: None,
                duration_ms: Some(TimeMs(1_000_000)),
                thumbnail_url: None,
                metadata_json: "{}".to_string(),
            })
            .unwrap();
        let cues = vec![
            CueDraft {
                start_ms: TimeMs(700_030),
                end_ms: TimeMs(702_190),
                text: "getting into books since we claim we're discipline we need to".to_string(),
                raw_text: "getting into books since we claim we're\ndiscipline<00:11:41.040><c> we</c><00:11:41.160><c> need</c><00:11:41.360><c> to</c>"
                    .to_string(),
            },
            CueDraft {
                start_ms: TimeMs(724_720),
                end_ms: TimeMs(727_750),
                text: "should go back to they great books and you say Oh you mean Scott M no I do not"
                    .to_string(),
                raw_text: "should go back to they great books and\nyou<00:12:04.839><c> say</c><00:12:05.079><c> Oh</c><00:12:05.200><c> you</c><00:12:05.279><c> mean</c><00:12:05.519><c> Scott</c><00:12:05.839><c> M</c><00:12:06.480><c> no</c>"
                    .to_string(),
            },
        ];
        let (track_id, persisted) = database
            .insert_track_with_cues(
                &NewTextTrack {
                    media_id,
                    kind: "auto_captions".to_string(),
                    language: Some("en".to_string()),
                    format: "vtt".to_string(),
                    source_path: None,
                    is_preferred: true,
                    metadata_json: "{}".to_string(),
                },
                &cues,
            )
            .unwrap();
        let segment_text = "getting into books since we claim we're discipline we need to \
            should go back to they great books and you say Oh you mean Scott M no I do not";
        let segments = vec![SegmentDraft {
            position: 0,
            start_ms: TimeMs(700_030),
            end_ms: TimeMs(727_750),
            text: segment_text.to_string(),
            normalized_text: normalize_search_text(segment_text),
            cue_start_id: persisted[0].id,
            cue_end_id: persisted[1].id,
            segmenter_version: "test".to_string(),
        }];
        database
            .replace_segments(media_id, track_id, &segments)
            .unwrap();

        let results = database
            .search(&SearchOptions {
                query: "scott".to_string(),
                mode: QueryMode::Auto,
                semantic_profile: None,
                explain: false,
                offline: true,
                media_id: None,
                collection_id: None,
                limit: 10,
            })
            .unwrap();

        assert_eq!(results.len(), 1);
        assert_eq!(results[0].timestamp, "12:05");
        assert_eq!(results[0].start_ms, TimeMs(725_839));
        assert_eq!(results[0].context_start_ms, TimeMs(700_030));
        assert_eq!(
            results[0].open_url.as_deref(),
            Some("https://www.youtube.com/watch?v=abc123&t=725s")
        );
        assert!(results[0].snippet.contains("[[scott]]"));

        let prefix_results = database
            .search(&SearchOptions {
                query: "scot".to_string(),
                mode: QueryMode::Auto,
                semantic_profile: None,
                explain: false,
                offline: true,
                media_id: None,
                collection_id: None,
                limit: 10,
            })
            .unwrap();

        assert_eq!(prefix_results.len(), 1);
        assert_eq!(prefix_results[0].timestamp, "12:05");
        assert_eq!(prefix_results[0].start_ms, TimeMs(725_839));
        assert_eq!(prefix_results[0].context_start_ms, TimeMs(700_030));
        assert_eq!(
            prefix_results[0].open_url.as_deref(),
            Some("https://www.youtube.com/watch?v=abc123&t=725s")
        );
        assert!(prefix_results[0].snippet.contains("[[scott]]"));
    }

    #[test]
    fn search_result_inside_youtube_chapter_opens_chapter_start() {
        let mut database = Database::open_in_memory().unwrap();
        let media_id = database
            .upsert_media(&NewMediaItem {
                source_kind: "youtube".to_string(),
                source_id: Some("abc123".to_string()),
                source_url: Some("https://www.youtube.com/watch?v=abc123".to_string()),
                canonical_url: Some("https://www.youtube.com/watch?v=abc123".to_string()),
                local_path: None,
                content_hash: None,
                title: "Chaptered Talk".to_string(),
                author: None,
                duration_ms: Some(TimeMs(90_000)),
                thumbnail_url: None,
                metadata_json: serde_json::json!({
                    "chapters": [
                        {"start_time": 0.0, "end_time": 20.0, "title": "Intro"},
                        {"start_time": 20.0, "end_time": 60.0, "title": "Scott chapter"}
                    ]
                })
                .to_string(),
            })
            .unwrap();
        let cues = vec![CueDraft {
            start_ms: TimeMs(31_000),
            end_ms: TimeMs(35_000),
            text: "you mean Scott M no".to_string(),
            raw_text: "you mean\nScott<00:00:32.000><c> M</c><00:00:33.000><c> no</c>".to_string(),
        }];
        let (track_id, persisted) = database
            .insert_track_with_cues(
                &NewTextTrack {
                    media_id,
                    kind: "auto_captions".to_string(),
                    language: Some("en".to_string()),
                    format: "vtt".to_string(),
                    source_path: None,
                    is_preferred: true,
                    metadata_json: "{}".to_string(),
                },
                &cues,
            )
            .unwrap();
        let segment_text = "lead in you mean Scott M no";
        let segments = vec![SegmentDraft {
            position: 0,
            start_ms: TimeMs(10_000),
            end_ms: TimeMs(35_000),
            text: segment_text.to_string(),
            normalized_text: normalize_search_text(segment_text),
            cue_start_id: persisted[0].id,
            cue_end_id: persisted[0].id,
            segmenter_version: "test".to_string(),
        }];
        database
            .replace_segments(media_id, track_id, &segments)
            .unwrap();

        let results = database
            .search(&SearchOptions {
                query: "scott".to_string(),
                mode: QueryMode::Auto,
                semantic_profile: None,
                explain: false,
                offline: true,
                media_id: None,
                collection_id: None,
                limit: 10,
            })
            .unwrap();

        assert_eq!(results.len(), 1);
        assert_eq!(results[0].timestamp, "00:32");
        assert_eq!(
            results[0].open_url.as_deref(),
            Some("https://www.youtube.com/watch?v=abc123&t=32s")
        );
        assert_eq!(results[0].chapter_title.as_deref(), Some("Scott chapter"));
        assert_eq!(results[0].chapter_start_ms, Some(TimeMs(20_000)));
        assert_eq!(
            results[0].chapter_open_url.as_deref(),
            Some("https://www.youtube.com/watch?v=abc123&t=20s")
        );
    }

    #[test]
    fn search_result_without_containing_chapter_has_no_chapter_action_data() {
        let mut database = Database::open_in_memory().unwrap();
        let chaptered_media = insert_searchable_youtube_with_metadata(
            &mut database,
            "chaptered-outside",
            "outside chapter",
            serde_json::json!({
                "chapters": [
                    {"start_time": 20.0, "end_time": 30.0, "title": "Later"}
                ]
            })
            .to_string(),
        );
        let unchaptered_media = insert_searchable_youtube_with_metadata(
            &mut database,
            "unchaptered",
            "no chapter",
            "{}".to_string(),
        );

        let outside = database
            .search(&SearchOptions {
                query: "outside".to_string(),
                mode: QueryMode::Auto,
                semantic_profile: None,
                explain: false,
                offline: true,
                media_id: Some(chaptered_media),
                collection_id: None,
                limit: 10,
            })
            .unwrap();
        let unchaptered = database
            .search(&SearchOptions {
                query: "chapter".to_string(),
                mode: QueryMode::Auto,
                semantic_profile: None,
                explain: false,
                offline: true,
                media_id: Some(unchaptered_media),
                collection_id: None,
                limit: 10,
            })
            .unwrap();

        assert_eq!(outside.len(), 1);
        assert_eq!(outside[0].chapter_title, None);
        assert_eq!(outside[0].chapter_start_ms, None);
        assert_eq!(outside[0].chapter_open_url, None);
        assert_eq!(unchaptered.len(), 1);
        assert_eq!(unchaptered[0].chapter_title, None);
        assert_eq!(unchaptered[0].chapter_start_ms, None);
        assert_eq!(unchaptered[0].chapter_open_url, None);
    }

    #[test]
    fn creates_current_schema_without_feature_runtime() {
        let database = Database::open_in_memory().unwrap();
        let user_version: i64 = database
            .conn
            .query_row("PRAGMA user_version", [], |row| row.get(0))
            .unwrap();
        let semantic_profile_table_count: i64 = database
            .conn
            .query_row(
                "SELECT COUNT(*)
                 FROM sqlite_master
                 WHERE type = 'table' AND name = 'semantic_profile'",
                [],
                |row| row.get(0),
            )
            .unwrap();
        let vector_table_count: i64 = database
            .conn
            .query_row(
                "SELECT COUNT(*)
                 FROM sqlite_master
                 WHERE type = 'table' AND name = 'semantic_vector_index'",
                [],
                |row| row.get(0),
            )
            .unwrap();
        let chapter_table_count: i64 = database
            .conn
            .query_row(
                "SELECT COUNT(*)
                 FROM sqlite_master
                 WHERE type = 'table' AND name = 'media_chapter'",
                [],
                |row| row.get(0),
            )
            .unwrap();
        let feedback_table_count: i64 = database
            .conn
            .query_row(
                "SELECT COUNT(*)
                 FROM sqlite_master
                 WHERE type = 'table' AND name = 'search_feedback'",
                [],
                |row| row.get(0),
            )
            .unwrap();
        let reranker_table_count: i64 = database
            .conn
            .query_row(
                "SELECT COUNT(*)
                 FROM sqlite_master
                 WHERE type = 'table' AND name = 'reranker_model'",
                [],
                |row| row.get(0),
            )
            .unwrap();
        let speaker_tables = [
            "speaker",
            "speaker_alias",
            "media_speaker_hint",
            "collection_speaker_hint",
            "speaker_turn",
            "cue_speaker_assignment",
            "segment_speaker_summary",
        ];
        for table_name in speaker_tables {
            let table_count: i64 = database
                .conn
                .query_row(
                    "SELECT COUNT(*)
                     FROM sqlite_master
                     WHERE type = 'table' AND name = ?1",
                    params![table_name],
                    |row| row.get(0),
                )
                .unwrap();
            assert_eq!(table_count, 1, "missing {table_name}");
        }
        let null_safe_alias_index_count: i64 = database
            .conn
            .query_row(
                "SELECT COUNT(*)
                 FROM sqlite_master
                 WHERE type = 'index'
                   AND name = 'idx_speaker_alias_scope_unique'",
                [],
                |row| row.get(0),
            )
            .unwrap();

        assert_eq!(user_version, 1);
        assert_eq!(semantic_profile_table_count, 1);
        assert_eq!(vector_table_count, 1);
        assert_eq!(chapter_table_count, 1);
        assert_eq!(feedback_table_count, 1);
        assert_eq!(reranker_table_count, 1);
        assert_eq!(null_safe_alias_index_count, 1);
    }

    #[test]
    fn records_search_feedback() {
        let database = Database::open_in_memory().unwrap();
        let id = database
            .record_search_feedback(&SearchFeedback {
                query: "rollback networking".to_string(),
                segment_id: None,
                media_id: None,
                action: "opened".to_string(),
                source: "cli".to_string(),
                metadata_json: "{}".to_string(),
            })
            .unwrap();
        let action: String = database
            .conn
            .query_row(
                "SELECT action FROM search_feedback WHERE id = ?1",
                params![id],
                |row| row.get(0),
            )
            .unwrap();

        assert_eq!(action, "opened");
    }

    #[test]
    fn clears_only_tracks_matching_kind() {
        let mut database = Database::open_in_memory().unwrap();
        let media_id = database
            .upsert_media(&NewMediaItem {
                source_kind: "local_file".to_string(),
                source_id: Some("local-file".to_string()),
                source_url: None,
                canonical_url: None,
                local_path: Some("/tmp/local-file.mp4".to_string()),
                content_hash: Some("local-file".to_string()),
                title: "Local File".to_string(),
                author: None,
                duration_ms: Some(TimeMs(2_000)),
                thumbnail_url: None,
                metadata_json: "{}".to_string(),
            })
            .unwrap();
        let cues = vec![CueDraft {
            start_ms: TimeMs(0),
            end_ms: TimeMs(2_000),
            text: "rollback networking".to_string(),
            raw_text: "rollback networking".to_string(),
        }];

        for kind in ["manual_captions", "asr"] {
            database
                .insert_track_with_cues(
                    &NewTextTrack {
                        media_id,
                        kind: kind.to_string(),
                        language: Some("en".to_string()),
                        format: "vtt".to_string(),
                        source_path: None,
                        is_preferred: kind == "manual_captions",
                        metadata_json: "{}".to_string(),
                    },
                    &cues,
                )
                .unwrap();
        }

        database
            .clear_media_tracks_by_kind(media_id, "asr")
            .unwrap();

        let remaining_kinds = database
            .conn
            .prepare("SELECT kind FROM text_track WHERE media_id = ?1 ORDER BY kind")
            .unwrap()
            .query_map(params![media_id.0], |row| row.get::<_, String>(0))
            .unwrap()
            .collect::<rusqlite::Result<Vec<_>>>()
            .unwrap();
        assert_eq!(remaining_kinds, vec!["manual_captions"]);
    }

    #[test]
    fn resolves_youtube_segment_open_target() {
        let mut database = Database::open_in_memory().unwrap();
        let media_id = database
            .upsert_media(&NewMediaItem {
                source_kind: "youtube".to_string(),
                source_id: Some("abc123".to_string()),
                source_url: Some("https://www.youtube.com/watch?v=abc123".to_string()),
                canonical_url: None,
                local_path: None,
                content_hash: None,
                title: "Demo Video".to_string(),
                author: None,
                duration_ms: Some(TimeMs(6_000)),
                thumbnail_url: None,
                metadata_json: "{}".to_string(),
            })
            .unwrap();
        let cues = vec![CueDraft {
            start_ms: TimeMs(1_234),
            end_ms: TimeMs(3_000),
            text: "Rollback networking.".to_string(),
            raw_text: "Rollback networking.".to_string(),
        }];
        let (track_id, persisted) = database
            .insert_track_with_cues(
                &NewTextTrack {
                    media_id,
                    kind: "manual_captions".to_string(),
                    language: Some("en".to_string()),
                    format: "vtt".to_string(),
                    source_path: None,
                    is_preferred: true,
                    metadata_json: "{}".to_string(),
                },
                &cues,
            )
            .unwrap();
        let segments = build_segments(&persisted, SegmentOptions::default());
        database
            .replace_segments(media_id, track_id, &segments)
            .unwrap();

        let target = database.open_target_for_segment(SegmentId(1)).unwrap();

        assert_eq!(target.media_id, media_id);
        assert_eq!(target.target, "https://www.youtube.com/watch?v=abc123&t=1s");
        assert!(target.is_url);
    }

    #[test]
    fn links_collection_items_and_filters_search_results() {
        let mut database = Database::open_in_memory().unwrap();
        let collection_id = database
            .upsert_collection(&NewCollection {
                kind: "youtube_playlist".to_string(),
                source_id: Some("PL123".to_string()),
                source_url: Some("https://www.youtube.com/playlist?list=PL123".to_string()),
                title: "Playlist".to_string(),
                author: None,
                metadata_json: "{}".to_string(),
            })
            .unwrap();

        let first_media = insert_searchable_fixture_media(&mut database, "first", "Rollback");
        let second_media = insert_searchable_fixture_media(&mut database, "second", "Prediction");
        database
            .link_collection_item(collection_id, first_media, Some(0))
            .unwrap();

        let scoped = database
            .search(&SearchOptions {
                query: "rollback".to_string(),
                mode: QueryMode::Auto,
                semantic_profile: None,
                explain: false,
                offline: true,
                media_id: None,
                collection_id: Some(collection_id.0),
                limit: 10,
            })
            .unwrap();
        let unscoped = database
            .search(&SearchOptions {
                query: "prediction".to_string(),
                mode: QueryMode::Auto,
                semantic_profile: None,
                explain: false,
                offline: true,
                media_id: None,
                collection_id: Some(collection_id.0),
                limit: 10,
            })
            .unwrap();

        assert_eq!(scoped.len(), 1);
        assert_eq!(scoped[0].media_id, first_media);
        assert!(scoped[0]
            .collection_titles
            .contains(&"Playlist".to_string()));
        assert!(unscoped.is_empty());
        assert_eq!(database.list_collections().unwrap()[0].id, collection_id);
        assert_ne!(first_media, second_media);
    }

    #[cfg(not(feature = "semantic"))]
    #[test]
    fn semantic_search_is_not_silently_handled_before_vector_phase() {
        let database = Database::open_in_memory().unwrap();
        let error = database
            .search(&SearchOptions {
                query: "prediction client".to_string(),
                mode: QueryMode::Semantic,
                semantic_profile: None,
                explain: false,
                offline: true,
                media_id: None,
                collection_id: None,
                limit: 10,
            })
            .unwrap_err()
            .to_string();

        assert!(error.contains("not compiled"));
    }

    #[cfg(feature = "semantic")]
    #[test]
    fn creates_profile_builds_retrieval_docs_and_writes_embeddings() {
        let mut database = Database::open_in_memory().unwrap();
        let media_id =
            insert_searchable_fixture_media(&mut database, "semantic-docs", "Rollback networking");

        let model_id = database
            .import_semantic_embedding_model(&SemanticModelImportOptions {
                model_key: "fake-embedding".to_string(),
                provider: "fake-local".to_string(),
                dims: 64,
                distance_metric: "cosine".to_string(),
                model_path: "/tmp/fake-embedding".to_string(),
                model_sha256: Some("abc123".to_string()),
                license: Some("test-only".to_string()),
                quantization: None,
                document_instruction: Some("embed for semantic recall".to_string()),
                query_instruction: None,
                metadata_json: Some(
                    serde_json::json!({"onnx_file": "model_optimized.onnx"}).to_string(),
                ),
            })
            .unwrap();
        let reranker_model_id = database
            .import_semantic_reranker_model(&SemanticRerankerModelImportOptions {
                model_key: "fake-reranker".to_string(),
                provider: "fake-local".to_string(),
                model_path: "/tmp/fake-reranker".to_string(),
                model_sha256: Some("def456".to_string()),
                license: Some("test-only".to_string()),
                quantization: None,
                metadata_json: None,
            })
            .unwrap();
        let profile_id = database
            .create_semantic_profile(&SemanticProfileCreateOptions {
                profile_key: "default-local-v1".to_string(),
                embedding_model_key: "fake-embedding".to_string(),
                embedding_provider: "fake-local".to_string(),
                dims: 64,
                distance_metric: "cosine".to_string(),
                reranker_model_key: Some("fake-reranker".to_string()),
                vector_backend: "sqlite-blob".to_string(),
                retrieval_doc_version: fim_semantic::RETRIEVAL_DOC_VERSION.to_string(),
                document_instruction: Some("embed for semantic recall".to_string()),
                query_instruction: None,
            })
            .unwrap();

        let summary = database
            .build_retrieval_docs("default-local-v1", None)
            .unwrap();
        let second_summary = database
            .build_retrieval_docs("default-local-v1", Some(media_id))
            .unwrap();
        let mut provider = fim_semantic::FakeEmbeddingProvider::new("fake-embedding", 64);
        let mut embedding_progress = Vec::new();
        let embedding_summary = database
            .write_semantic_embeddings_with_progress(
                "default-local-v1",
                None,
                &mut provider,
                &mut |progress| embedding_progress.push(progress),
            )
            .unwrap();
        let vector_summary = database
            .rebuild_semantic_vector_index("default-local-v1")
            .unwrap();
        let second_embedding_summary = database
            .write_semantic_embeddings("default-local-v1", Some(media_id), &mut provider)
            .unwrap();
        let profiles = database.list_semantic_profiles().unwrap();
        let models = database.list_semantic_embedding_models().unwrap();
        let reranker_models = database.list_semantic_reranker_models().unwrap();
        let retrieval_text: String = database
            .conn
            .query_row(
                "SELECT retrieval_text
                 FROM segment_retrieval_doc
                 WHERE profile_id = ?1",
                params![profile_id],
                |row| row.get(0),
            )
            .unwrap();
        let (embedding_count, dims, vector): (i64, i64, Vec<u8>) = database
            .conn
            .query_row(
                "SELECT COUNT(*), MAX(dims), MAX(vector)
                 FROM segment_embedding
                 WHERE profile_id = ?1",
                params![profile_id],
                |row| Ok((row.get(0)?, row.get(1)?, row.get(2)?)),
            )
            .unwrap();
        let semantic_results = database
            .search(&SearchOptions {
                query: "rollback networking".to_string(),
                mode: QueryMode::Semantic,
                semantic_profile: Some("default-local-v1".to_string()),
                explain: true,
                offline: true,
                media_id: None,
                collection_id: None,
                limit: 10,
            })
            .unwrap();
        let hybrid_results = database
            .search(&SearchOptions {
                query: "rollback networking".to_string(),
                mode: QueryMode::Hybrid,
                semantic_profile: Some("default-local-v1".to_string()),
                explain: true,
                offline: true,
                media_id: None,
                collection_id: None,
                limit: 10,
            })
            .unwrap();
        let generated_summary = database
            .update_semantic_generated_fields(
                "default-local-v1",
                &[SemanticGeneratedFieldsUpdate {
                    segment_id: SegmentId(1),
                    generated_keywords: Some("prediction reconciliation netcode".to_string()),
                    generated_summary: Some(
                        "generated summary: rollback networking concept".to_string(),
                    ),
                    generator_model_key: "fake-keywords".to_string(),
                    generator_prompt_version: "fake-keywords-v1".to_string(),
                }],
            )
            .unwrap();
        let generated_keyword_results = database
            .search(&SearchOptions {
                query: "reconciliation".to_string(),
                mode: QueryMode::Hybrid,
                semantic_profile: Some("default-local-v1".to_string()),
                explain: true,
                offline: true,
                media_id: None,
                collection_id: None,
                limit: 10,
            })
            .unwrap();
        let noisy_results = database
            .search(&SearchOptions {
                query: "rollback??? networking!!!".to_string(),
                mode: QueryMode::Hybrid,
                semantic_profile: Some("default-local-v1".to_string()),
                explain: true,
                offline: true,
                media_id: None,
                collection_id: None,
                limit: 10,
            })
            .unwrap();
        let eval_case_id = database
            .create_search_eval_case(&SearchEvalCaseCreate {
                query: "rollback networking".to_string(),
                kind: "exact".to_string(),
                expected_media_id: Some(media_id),
                expected_segment_id: Some(SegmentId(1)),
                expected_start_ms: Some(TimeMs(0)),
                tolerance_ms: 1_000,
                notes: Some("hybrid exact fixture".to_string()),
            })
            .unwrap();
        let eval_run = database
            .run_search_eval(QueryMode::Hybrid, Some("default-local-v1".to_string()), 10)
            .unwrap();

        assert_eq!(model_id, 1);
        assert_eq!(reranker_model_id, 1);
        assert_eq!(summary.profile_id, profile_id);
        assert_eq!(summary.segments_seen, 1);
        assert_eq!(summary.docs_written, 1);
        assert_eq!(second_summary.docs_skipped, 1);
        assert_eq!(embedding_summary.docs_seen, 1);
        assert_eq!(embedding_summary.embeddings_written, 1);
        assert_eq!(embedding_summary.embeddings_failed, 0);
        assert_eq!(
            embedding_progress
                .first()
                .map(|progress| progress.docs_processed),
            Some(0)
        );
        assert_eq!(
            embedding_progress
                .last()
                .map(|progress| progress.docs_processed),
            Some(1)
        );
        assert_eq!(
            embedding_progress.last().map(|progress| progress.docs_seen),
            Some(1)
        );
        assert_eq!(vector_summary.vector_rows_indexed, 1);
        assert_eq!(second_embedding_summary.embeddings_skipped, 1);
        assert_eq!(profiles[0].retrieval_doc_count, 1);
        assert_eq!(models[0].model_sha256.as_deref(), Some("abc123"));
        assert_eq!(
            models[0].metadata_json,
            serde_json::json!({"onnx_file": "model_optimized.onnx"}).to_string()
        );
        assert_eq!(reranker_models[0].model_sha256.as_deref(), Some("def456"));
        assert!(profiles[0].is_default);
        assert_eq!(
            profiles[0].reranker_model_key.as_deref(),
            Some("fake-reranker")
        );
        assert!(retrieval_text.contains("title: semantic-docs"));
        assert!(retrieval_text.contains("transcript: Rollback networking networking."));
        assert_eq!(embedding_count, 1);
        assert_eq!(dims, 64);
        assert_eq!(fim_semantic::decode_vector(&vector, 64).unwrap().len(), 64);
        assert_eq!(semantic_results.len(), 1);
        assert_eq!(semantic_results[0].media_id, media_id);
        assert_eq!(semantic_results[0].timestamp, "00:00");
        assert_eq!(
            semantic_results[0]
                .scores
                .as_ref()
                .and_then(|scores| scores.vector_rank),
            Some(1)
        );
        assert_eq!(
            semantic_results[0].semantic_profile.as_deref(),
            Some("default-local-v1")
        );
        assert_eq!(hybrid_results.len(), 1);
        let hybrid_scores = hybrid_results[0].scores.as_ref().unwrap();
        assert_eq!(hybrid_scores.fts_phrase_rank, Some(1));
        assert_eq!(hybrid_scores.fts_terms_rank, Some(1));
        assert_eq!(hybrid_scores.retrieval_doc_fts_rank, Some(1));
        assert_eq!(hybrid_scores.vector_rank, Some(1));
        assert!(hybrid_scores.fusion_score.unwrap() > 0.0);
        assert_eq!(hybrid_scores.reranker_score, Some(1.0));
        assert!(hybrid_scores.final_score > hybrid_scores.fusion_score.unwrap());
        assert_eq!(
            hybrid_results[0].semantic_profile.as_deref(),
            Some("default-local-v1")
        );
        assert_eq!(
            hybrid_results[0].matched_terms,
            vec!["rollback".to_string(), "networking".to_string()]
        );
        assert_eq!(generated_summary.docs_seen, 1);
        assert_eq!(generated_summary.docs_updated, 1);
        let generated_scores = generated_keyword_results[0].scores.as_ref().unwrap();
        assert_eq!(generated_scores.retrieval_doc_fts_rank, Some(1));
        assert!(!generated_keyword_results[0]
            .snippet
            .contains("reconciliation"));
        assert!(generated_keyword_results[0].matched_terms.is_empty());
        assert_eq!(noisy_results.len(), 1);
        let noisy_scores = noisy_results[0].scores.as_ref().unwrap();
        assert_eq!(noisy_scores.fts_terms_rank, Some(1));
        assert_eq!(noisy_scores.vector_rank, Some(1));
        assert_eq!(eval_case_id, 1);
        assert_eq!(eval_run.metrics.case_count, 1);
        assert_eq!(eval_run.metrics.recall_at_5, 1.0);
        assert_eq!(eval_run.metrics.mrr_at_10, 1.0);
        let clear_summary = database
            .clear_semantic_derived_data("default-local-v1")
            .unwrap();
        assert_eq!(clear_summary.retrieval_docs_deleted, 1);
        assert_eq!(clear_summary.embeddings_deleted, 1);
        assert_eq!(clear_summary.vector_rows_deleted, 1);
        assert_eq!(clear_summary.index_states_deleted, 1);
        assert_eq!(database.list_media().unwrap().len(), 1);
    }

    #[cfg(feature = "semantic")]
    #[test]
    fn semantic_embedding_writes_commit_incrementally_and_resume_skips_done_rows() {
        let temp_dir = tempfile::tempdir().unwrap();
        let db_path = temp_dir.path().join("semantic.sqlite3");
        let mut database = Database::open(&db_path).unwrap();
        insert_searchable_fixture_media(&mut database, "semantic-resume-a", "Rollback networking");
        insert_searchable_fixture_media(&mut database, "semantic-resume-b", "Prediction replay");
        create_fake_semantic_profile(&database, "default-local-v1", "fake-embedding");
        database
            .build_retrieval_docs("default-local-v1", None)
            .unwrap();

        let mut provider = fim_semantic::FakeEmbeddingProvider::new("fake-embedding", 64);
        let mut visible_counts = Vec::new();
        let summary = database
            .write_semantic_embeddings_with_progress(
                "default-local-v1",
                None,
                &mut provider,
                &mut |progress| {
                    if progress.docs_processed > 0 {
                        let second_connection = Database::open(&db_path).unwrap();
                        let visible_count: i64 = second_connection
                            .conn
                            .query_row("SELECT COUNT(*) FROM segment_embedding", [], |row| {
                                row.get(0)
                            })
                            .unwrap();
                        visible_counts.push(visible_count);
                    }
                },
            )
            .unwrap();

        assert_eq!(summary.docs_seen, 2);
        assert_eq!(summary.embeddings_written, 2);
        assert_eq!(visible_counts.first().copied(), Some(1));
        assert_eq!(visible_counts.last().copied(), Some(2));

        let mut resumed_provider = fim_semantic::FakeEmbeddingProvider::new("fake-embedding", 64);
        let resumed_summary = database
            .write_semantic_embeddings("default-local-v1", None, &mut resumed_provider)
            .unwrap();

        assert_eq!(resumed_summary.docs_seen, 2);
        assert_eq!(resumed_summary.embeddings_written, 0);
        assert_eq!(resumed_summary.embeddings_skipped, 2);
    }

    #[cfg(feature = "semantic")]
    #[test]
    fn semantic_index_status_marks_missing_retrieval_docs_stale() {
        let mut database = Database::open_in_memory().unwrap();
        insert_searchable_fixture_media(&mut database, "semantic-status-a", "Rollback networking");
        create_fake_semantic_profile(&database, "default-local-v1", "fake-embedding");
        database
            .build_retrieval_docs("default-local-v1", None)
            .unwrap();
        let mut provider = fim_semantic::FakeEmbeddingProvider::new("fake-embedding", 64);
        database
            .write_semantic_embeddings("default-local-v1", None, &mut provider)
            .unwrap();
        database
            .rebuild_semantic_vector_index("default-local-v1")
            .unwrap();

        let current = database.semantic_index_status(None).unwrap();
        assert_eq!(current.retrieval_doc_count, 1);
        assert_eq!(current.stale, Some(false));

        insert_searchable_fixture_media(&mut database, "semantic-status-b", "Prediction replay");
        let stale = database.semantic_index_status(None).unwrap();

        assert_eq!(stale.retrieval_doc_count, 1);
        assert_eq!(stale.stale, Some(true));
    }

    #[cfg(feature = "semantic")]
    #[test]
    fn semantic_vector_sync_updates_only_missing_or_stale_rows() {
        let mut database = Database::open_in_memory().unwrap();
        insert_searchable_fixture_media(&mut database, "semantic-vector-a", "Rollback networking");
        insert_searchable_fixture_media(&mut database, "semantic-vector-b", "Prediction replay");
        insert_searchable_fixture_media(&mut database, "semantic-vector-c", "Client authority");
        let profile_id =
            create_fake_semantic_profile(&database, "default-local-v1", "fake-embedding");
        database
            .build_retrieval_docs("default-local-v1", None)
            .unwrap();
        let mut provider = fim_semantic::FakeEmbeddingProvider::new("fake-embedding", 64);
        database
            .write_semantic_embeddings("default-local-v1", None, &mut provider)
            .unwrap();
        let initial_summary = database
            .rebuild_semantic_vector_index("default-local-v1")
            .unwrap();
        assert_eq!(initial_summary.vector_rows_indexed, 3);

        let segment_ids = database
            .conn
            .prepare(
                "SELECT segment_id
                 FROM semantic_vector_index
                 WHERE profile_id = ?1
                 ORDER BY segment_id",
            )
            .unwrap()
            .query_map(params![profile_id], |row| row.get::<_, i64>(0))
            .unwrap()
            .collect::<rusqlite::Result<Vec<_>>>()
            .unwrap();
        assert_eq!(segment_ids.len(), 3);
        let valid_indexed_at: String = database
            .conn
            .query_row(
                "SELECT indexed_at
                 FROM semantic_vector_index
                 WHERE profile_id = ?1 AND segment_id = ?2",
                params![profile_id, segment_ids[2]],
                |row| row.get(0),
            )
            .unwrap();

        database
            .conn
            .execute(
                "DELETE FROM semantic_vector_index
                 WHERE profile_id = ?1 AND segment_id = ?2",
                params![profile_id, segment_ids[0]],
            )
            .unwrap();
        database
            .conn
            .execute(
                "UPDATE semantic_vector_index
                 SET retrieval_text_sha256 = 'stale-vector-hash'
                 WHERE profile_id = ?1 AND segment_id = ?2",
                params![profile_id, segment_ids[1]],
            )
            .unwrap();
        database
            .conn
            .execute(
                "UPDATE semantic_index_state
                 SET vector_status = CASE
                   WHEN segment_id IN (?2, ?3) THEN 'pending'
                   ELSE vector_status
                 END
                 WHERE profile_id = ?1",
                params![profile_id, segment_ids[0], segment_ids[1]],
            )
            .unwrap();

        let mut progress = Vec::new();
        let sync_summary = database
            .rebuild_semantic_vector_index_with_progress("default-local-v1", &mut |update| {
                progress.push(update)
            })
            .unwrap();
        let final_progress = progress.last().unwrap();

        assert_eq!(sync_summary.embeddings_seen, 3);
        assert_eq!(sync_summary.vector_rows_indexed, 2);
        assert_eq!(final_progress.embeddings_processed, 3);
        assert_eq!(final_progress.vector_rows_indexed, 2);
        assert_eq!(final_progress.vector_rows_skipped, 1);

        let vector_count: i64 = database
            .conn
            .query_row(
                "SELECT COUNT(*) FROM semantic_vector_index WHERE profile_id = ?1",
                params![profile_id],
                |row| row.get(0),
            )
            .unwrap();
        let stale_count: i64 = database
            .conn
            .query_row(
                "SELECT COUNT(*)
                 FROM semantic_vector_index
                 WHERE profile_id = ?1 AND retrieval_text_sha256 = 'stale-vector-hash'",
                params![profile_id],
                |row| row.get(0),
            )
            .unwrap();
        let preserved_indexed_at: String = database
            .conn
            .query_row(
                "SELECT indexed_at
                 FROM semantic_vector_index
                 WHERE profile_id = ?1 AND segment_id = ?2",
                params![profile_id, segment_ids[2]],
                |row| row.get(0),
            )
            .unwrap();

        assert_eq!(vector_count, 3);
        assert_eq!(stale_count, 0);
        assert_eq!(preserved_indexed_at, valid_indexed_at);

        let mut resumed_progress = Vec::new();
        let resumed_summary = database
            .rebuild_semantic_vector_index_with_progress("default-local-v1", &mut |update| {
                resumed_progress.push(update)
            })
            .unwrap();
        let resumed_final = resumed_progress.last().unwrap();

        assert_eq!(resumed_summary.vector_rows_indexed, 0);
        assert_eq!(resumed_final.vector_rows_skipped, 3);
    }

    #[cfg(feature = "semantic")]
    #[test]
    fn default_profile_switching_changes_unspecified_semantic_selection() {
        let mut database = Database::open_in_memory().unwrap();
        insert_searchable_fixture_media(&mut database, "semantic-default", "Rollback networking");

        for suffix in ["a", "b"] {
            let model_key = format!("fake-embedding-{suffix}");
            let profile_key = format!("profile-{suffix}");
            database
                .import_semantic_embedding_model(&SemanticModelImportOptions {
                    model_key: model_key.clone(),
                    provider: "fake-local".to_string(),
                    dims: 64,
                    distance_metric: "cosine".to_string(),
                    model_path: format!("/tmp/{model_key}"),
                    model_sha256: None,
                    license: None,
                    quantization: None,
                    document_instruction: None,
                    query_instruction: None,
                    metadata_json: Some(
                        serde_json::json!({"onnx_file": "model_optimized.onnx"}).to_string(),
                    ),
                })
                .unwrap();
            database
                .create_semantic_profile(&SemanticProfileCreateOptions {
                    profile_key: profile_key.clone(),
                    embedding_model_key: model_key.clone(),
                    embedding_provider: "fake-local".to_string(),
                    dims: 64,
                    distance_metric: "cosine".to_string(),
                    reranker_model_key: None,
                    vector_backend: "sqlite-blob".to_string(),
                    retrieval_doc_version: fim_semantic::RETRIEVAL_DOC_VERSION.to_string(),
                    document_instruction: None,
                    query_instruction: None,
                })
                .unwrap();
            database.build_retrieval_docs(&profile_key, None).unwrap();
            let mut provider = fim_semantic::FakeEmbeddingProvider::new(model_key, 64);
            database
                .write_semantic_embeddings(&profile_key, None, &mut provider)
                .unwrap();
            database
                .rebuild_semantic_vector_index(&profile_key)
                .unwrap();
        }

        database.set_default_semantic_profile("profile-b").unwrap();

        let status = database.semantic_index_status(None).unwrap();
        let results = database
            .search(&SearchOptions {
                query: "rollback networking".to_string(),
                mode: QueryMode::Semantic,
                semantic_profile: None,
                explain: true,
                offline: true,
                media_id: None,
                collection_id: None,
                limit: 5,
            })
            .unwrap();

        assert_eq!(status.profile_key.as_deref(), Some("profile-b"));
        assert_eq!(results[0].semantic_profile.as_deref(), Some("profile-b"));
    }

    #[cfg(feature = "semantic")]
    #[test]
    fn hybrid_search_with_semantic_profile_uses_query_plan_for_natural_language_query() {
        let mut database = Database::open_in_memory().unwrap();
        let media_id = insert_searchable_youtube_with_metadata(
            &mut database,
            "hybrid-bjarne",
            "for example bjarne and people tried for example bjarne",
            "{}".to_string(),
        );
        database
            .import_semantic_embedding_model(&SemanticModelImportOptions {
                model_key: "fake-embedding".to_string(),
                provider: "fake-local".to_string(),
                dims: 64,
                distance_metric: "cosine".to_string(),
                model_path: "/tmp/fake-embedding".to_string(),
                model_sha256: None,
                license: None,
                quantization: None,
                document_instruction: None,
                query_instruction: None,
                metadata_json: None,
            })
            .unwrap();
        database
            .create_semantic_profile(&SemanticProfileCreateOptions {
                profile_key: "default-local-v1".to_string(),
                embedding_model_key: "fake-embedding".to_string(),
                embedding_provider: "fake-local".to_string(),
                dims: 64,
                distance_metric: "cosine".to_string(),
                reranker_model_key: None,
                vector_backend: "sqlite-blob".to_string(),
                retrieval_doc_version: fim_semantic::RETRIEVAL_DOC_VERSION.to_string(),
                document_instruction: None,
                query_instruction: None,
            })
            .unwrap();
        database
            .build_retrieval_docs("default-local-v1", None)
            .unwrap();
        let mut provider = fim_semantic::FakeEmbeddingProvider::new("fake-embedding", 64);
        database
            .write_semantic_embeddings("default-local-v1", None, &mut provider)
            .unwrap();
        database
            .rebuild_semantic_vector_index("default-local-v1")
            .unwrap();

        let results = database
            .search(&SearchOptions {
                query: "There was a video where Alex talks about Bjarne".to_string(),
                mode: QueryMode::Hybrid,
                semantic_profile: Some("default-local-v1".to_string()),
                explain: true,
                offline: true,
                media_id: None,
                collection_id: None,
                limit: 10,
            })
            .unwrap();

        assert_eq!(results.len(), 1);
        assert_eq!(results[0].media_id, media_id);
        assert_eq!(
            results[0].semantic_profile.as_deref(),
            Some("default-local-v1")
        );
        assert_eq!(results[0].matched_terms, vec!["bjarne".to_string()]);
        let scores = results[0].scores.as_ref().unwrap();
        assert_eq!(scores.fts_terms_rank, Some(1));
        assert_eq!(scores.vector_rank, Some(1));
        assert!(scores
            .warnings
            .iter()
            .any(|warning| warning.contains("focus_fts_any=\"bjarne\"")));
        assert!(!scores
            .warnings
            .iter()
            .any(|warning| warning.contains("focus_fts_any=\"alex\"")));
    }

    #[cfg(feature = "semantic")]
    #[test]
    fn hybrid_search_role_query_filters_vector_speaker_only_candidates() {
        let mut database = Database::open_in_memory().unwrap();
        insert_role_distractor_corpus(&mut database);
        build_fake_semantic_index(&mut database, "role-profile");

        let results = database
            .search(&role_query_options(
                "alex talks about bjarne",
                QueryMode::Hybrid,
                Some("role-profile"),
            ))
            .unwrap();

        assert_bjarne_focus_results(&results, 4);
        assert_eq!(results[0].matched_terms, vec!["bjarne".to_string()]);
        let scores = results[0].scores.as_ref().unwrap();
        assert!(scores.vector_rank.is_some());
        assert!(scores
            .warnings
            .iter()
            .any(|warning| warning.contains("query_plan focus_terms=bjarne")));
        assert!(scores
            .warnings
            .iter()
            .any(|warning| warning.contains("query_plan speaker_constraints=alex")));
        assert!(scores
            .warnings
            .iter()
            .any(|warning| warning.starts_with("query_plan matched_probe=focus")));
        assert!(!results[0].matched_terms.iter().all(|term| term == "alex"));
    }

    #[cfg(feature = "semantic")]
    #[test]
    fn library_ask_degrades_to_planned_lexical_with_db_backed_citations() {
        let mut database = Database::open_in_memory().unwrap();
        let media_id = insert_searchable_youtube_with_metadata(
            &mut database,
            "ask-bjarne",
            "for example bjarne and people tried for example bjarne",
            "{}".to_string(),
        );

        let response = database
            .ask_library(LibraryAskRequest {
                question: "There was a video where Alex talks about Bjarne".to_string(),
                profile: None,
                media_id: None,
                collection_id: None,
                limit: 5,
                offline: true,
                allow_degraded: true,
                use_local_llm: false,
                context_before_ms: 30_000,
                context_after_ms: 30_000,
                evidence_limit: 3,
            })
            .unwrap();

        assert!(response.degraded);
        assert_eq!(response.model_key, "evidence-only");
        assert_eq!(response.citations.len(), 1);
        assert_eq!(response.citations[0].media_id, media_id);
        assert_eq!(response.citations[0].segment_id, SegmentId(1));
        assert!(response.citations[0].context_start_ms <= response.citations[0].start_ms);
        assert_eq!(
            response.citations[0].context_start_ms,
            response.evidence[0].context_start_ms
        );
        assert_eq!(
            response.citations[0].open_url.as_deref(),
            Some("https://www.youtube.com/watch?v=ask-bjarne&t=10s")
        );
        assert!(response.evidence[0].snippet.contains("[00:10] selected"));
        assert!(!response.evidence[0].snippet.contains("[["));
        assert!(response
            .search_warnings
            .iter()
            .any(|warning| warning.contains("using lexical retrieval")));
    }

    #[cfg(feature = "semantic")]
    #[test]
    fn library_ask_provider_failure_falls_back_without_raw_error_in_answer() {
        struct FailingProvider;

        impl fim_semantic::AnswerSynthesizerProvider for FailingProvider {
            fn model_key(&self) -> &str {
                "failing-provider"
            }

            fn synthesize(
                &mut self,
                _input: &fim_semantic::AnswerSynthesisInput,
            ) -> anyhow::Result<fim_semantic::AnswerSynthesisOutput> {
                Err(anyhow::anyhow!("connection refused"))
            }
        }

        let mut database = Database::open_in_memory().unwrap();
        insert_searchable_youtube_with_metadata(
            &mut database,
            "ask-failure",
            "for example bjarne",
            "{}".to_string(),
        );
        let mut provider = FailingProvider;
        let response = database
            .ask_library_with_provider(
                LibraryAskRequest {
                    question: "bjarne".to_string(),
                    profile: None,
                    media_id: None,
                    collection_id: None,
                    limit: 5,
                    offline: true,
                    allow_degraded: true,
                    use_local_llm: true,
                    context_before_ms: 30_000,
                    context_after_ms: 30_000,
                    evidence_limit: 2,
                },
                &mut provider,
                "failing-provider",
            )
            .unwrap();

        assert_eq!(response.model_key, "evidence-only");
        assert!(response.answer.contains("ask-failure"));
        assert!(!response.answer.contains("connection refused"));
        assert!(response
            .search_warnings
            .iter()
            .any(|warning| warning.contains("answer provider unavailable")));
    }

    #[cfg(feature = "semantic")]
    #[test]
    fn unavailable_reranker_preserves_fused_result_with_warning() {
        let profile = SemanticProfileForBuild {
            id: 1,
            profile_key: "degraded".to_string(),
            embedding_model_key: "fake-embedding".to_string(),
            embedding_provider: "fake-local".to_string(),
            embedding_model_path: None,
            embedding_model_metadata_json: "{}".to_string(),
            dims: 64,
            distance_metric: "cosine".to_string(),
            reranker_model_key: Some("offline-reranker".to_string()),
            reranker_provider: Some("unsupported-local".to_string()),
            reranker_model_path: None,
            reranker_model_metadata_json: None,
            vector_backend: "sqlite-blob".to_string(),
            document_instruction: None,
            retrieval_doc_version: fim_semantic::RETRIEVAL_DOC_VERSION.to_string(),
        };
        let scores = SearchScoreBreakdown {
            fts_phrase_rank: Some(1),
            fts_terms_rank: None,
            retrieval_doc_fts_rank: None,
            vector_rank: Some(2),
            fusion_score: Some(0.04),
            reranker_score: None,
            final_score: 0.04,
            semantic_profile: Some("degraded".to_string()),
            warnings: Vec::new(),
        };
        let mut candidates = vec![HybridSearchCandidate {
            result: SearchResult {
                segment_id: SegmentId(1),
                media_id: MediaId(1),
                track_id: TrackId(1),
                title: "Demo".to_string(),
                author: None,
                start_ms: TimeMs(0),
                end_ms: TimeMs(1_000),
                context_start_ms: TimeMs(0),
                timestamp: "00:00".to_string(),
                snippet: "rollback networking".to_string(),
                score: 0.04,
                source_url: None,
                open_url: None,
                chapter_title: None,
                chapter_start_ms: None,
                chapter_open_url: None,
                collection_titles: Vec::new(),
                scores: Some(scores),
                matched_terms: Vec::new(),
                semantic_profile: Some("degraded".to_string()),
                collapsed_segment_ids: Vec::new(),
            },
            ranks: CandidateRanks {
                fts_phrase_rank: Some(1),
                fts_terms_rank: None,
                fts_focus_rank: None,
                fts_context_rank: None,
                retrieval_doc_fts_rank: None,
                retrieval_doc_focus_rank: None,
                retrieval_doc_context_rank: None,
                vector_rank: Some(2),
                matched_probe: None,
            },
            vector_similarity: Some(0.5),
            fusion_score: 0.04,
        }];

        apply_hybrid_rerank(&profile, "rollback", &mut candidates);

        let scores = candidates[0].result.scores.as_ref().unwrap();
        assert_eq!(candidates[0].result.score, 0.04);
        assert_eq!(scores.reranker_score, None);
        assert_eq!(scores.final_score, 0.04);
        assert!(scores.warnings[0].contains("unsupported-local"));
    }

    fn insert_searchable_youtube_with_metadata(
        database: &mut Database,
        source_id: &str,
        text: &str,
        metadata_json: String,
    ) -> MediaId {
        let media_id = database
            .upsert_media(&NewMediaItem {
                source_kind: "youtube".to_string(),
                source_id: Some(source_id.to_string()),
                source_url: Some(format!("https://www.youtube.com/watch?v={source_id}")),
                canonical_url: Some(format!("https://www.youtube.com/watch?v={source_id}")),
                local_path: None,
                content_hash: None,
                title: source_id.to_string(),
                author: None,
                duration_ms: Some(TimeMs(60_000)),
                thumbnail_url: None,
                metadata_json,
            })
            .unwrap();
        let cues = vec![CueDraft {
            start_ms: TimeMs(10_000),
            end_ms: TimeMs(12_000),
            text: text.to_string(),
            raw_text: text.to_string(),
        }];
        let (track_id, persisted) = database
            .insert_track_with_cues(
                &NewTextTrack {
                    media_id,
                    kind: "auto_captions".to_string(),
                    language: Some("en".to_string()),
                    format: "vtt".to_string(),
                    source_path: None,
                    is_preferred: true,
                    metadata_json: "{}".to_string(),
                },
                &cues,
            )
            .unwrap();
        let segments = build_segments(&persisted, SegmentOptions::default());
        database
            .replace_segments(media_id, track_id, &segments)
            .unwrap();
        media_id
    }

    fn insert_role_distractor_corpus(database: &mut Database) -> MediaId {
        let media_id = database
            .upsert_media(&NewMediaItem {
                source_kind: "youtube".to_string(),
                source_id: Some("role-distractors".to_string()),
                source_url: Some("https://www.youtube.com/watch?v=role-distractors".to_string()),
                canonical_url: Some("https://www.youtube.com/watch?v=role-distractors".to_string()),
                local_path: None,
                content_hash: None,
                title: "Alex Programming Archive".to_string(),
                author: Some("Alex".to_string()),
                duration_ms: Some(TimeMs(1_200_000)),
                thumbnail_url: None,
                metadata_json: serde_json::json!({
                    "channel": "Alex",
                    "speakers": ["Alex"]
                })
                .to_string(),
            })
            .unwrap();
        let mut cues = Vec::new();
        for index in 0..100 {
            let start_ms = TimeMs(index * 10_000);
            cues.push(CueDraft {
                start_ms,
                end_ms: TimeMs(start_ms.0 + 2_000),
                text: format!("Alex discusses templates and compilers number {index}"),
                raw_text: format!(
                    "<v Alex>Alex discusses templates and compilers number {index}</v>"
                ),
            });
        }
        for index in 0..3 {
            let start_ms = TimeMs((100 + index) * 10_000);
            cues.push(CueDraft {
                start_ms,
                end_ms: TimeMs(start_ms.0 + 2_000),
                text: format!("Bjarne explains C++ language design tradeoff {index}"),
                raw_text: format!("Bjarne explains C++ language design tradeoff {index}"),
            });
        }
        cues.push(CueDraft {
            start_ms: TimeMs(1_030_000),
            end_ms: TimeMs(1_032_000),
            text: "Alex asks Bjarne about language evolution".to_string(),
            raw_text: "<v Alex>Alex asks Bjarne about language evolution</v>".to_string(),
        });

        let (track_id, persisted) = database
            .insert_track_with_cues(
                &NewTextTrack {
                    media_id,
                    kind: "auto_captions".to_string(),
                    language: Some("en".to_string()),
                    format: "vtt".to_string(),
                    source_path: None,
                    is_preferred: true,
                    metadata_json: "{}".to_string(),
                },
                &cues,
            )
            .unwrap();
        let segments = persisted
            .iter()
            .enumerate()
            .map(|(index, cue)| SegmentDraft {
                position: index as i64,
                start_ms: cue.start_ms,
                end_ms: cue.end_ms,
                text: cue.text.clone(),
                normalized_text: normalize_search_text(&cue.text),
                cue_start_id: cue.id,
                cue_end_id: cue.id,
                segmenter_version: "test".to_string(),
            })
            .collect::<Vec<_>>();
        database
            .replace_segments(media_id, track_id, &segments)
            .unwrap();
        media_id
    }

    fn role_query_options(
        query: &str,
        mode: QueryMode,
        semantic_profile: Option<&str>,
    ) -> SearchOptions {
        SearchOptions {
            query: query.to_string(),
            mode,
            semantic_profile: semantic_profile.map(str::to_string),
            explain: true,
            offline: true,
            media_id: None,
            collection_id: None,
            limit: 30,
        }
    }

    #[cfg(feature = "semantic")]
    fn build_fake_semantic_index(database: &mut Database, profile_key: &str) {
        create_fake_semantic_profile(database, profile_key, "fake-embedding");
        database.build_retrieval_docs(profile_key, None).unwrap();
        let mut provider = fim_semantic::FakeEmbeddingProvider::new("fake-embedding", 64);
        database
            .write_semantic_embeddings(profile_key, None, &mut provider)
            .unwrap();
        database.rebuild_semantic_vector_index(profile_key).unwrap();
    }

    #[cfg(feature = "semantic")]
    fn create_fake_semantic_profile(
        database: &Database,
        profile_key: &str,
        model_key: &str,
    ) -> i64 {
        database
            .import_semantic_embedding_model(&SemanticModelImportOptions {
                model_key: model_key.to_string(),
                provider: "fake-local".to_string(),
                dims: 64,
                distance_metric: "cosine".to_string(),
                model_path: format!("/tmp/{model_key}"),
                model_sha256: None,
                license: None,
                quantization: None,
                document_instruction: None,
                query_instruction: None,
                metadata_json: None,
            })
            .unwrap();
        database
            .create_semantic_profile(&SemanticProfileCreateOptions {
                profile_key: profile_key.to_string(),
                embedding_model_key: model_key.to_string(),
                embedding_provider: "fake-local".to_string(),
                dims: 64,
                distance_metric: "cosine".to_string(),
                reranker_model_key: None,
                vector_backend: "sqlite-blob".to_string(),
                retrieval_doc_version: fim_semantic::RETRIEVAL_DOC_VERSION.to_string(),
                document_instruction: None,
                query_instruction: None,
            })
            .unwrap()
    }

    fn assert_bjarne_focus_results(results: &[SearchResult], expected_len: usize) {
        assert_eq!(results.len(), expected_len);
        assert!(clean_result_snippet(&results[0]).contains("bjarne"));
        assert!(results
            .iter()
            .all(|result| clean_result_snippet(result).contains("bjarne")));
        assert!(!results
            .iter()
            .any(|result| clean_result_snippet(result).contains("alex discusses templates")));
    }

    fn clean_result_snippet(result: &SearchResult) -> String {
        result
            .snippet
            .replace("[[", "")
            .replace("]]", "")
            .to_ascii_lowercase()
    }

    fn insert_searchable_fixture_media(
        database: &mut Database,
        source_id: &str,
        text: &str,
    ) -> MediaId {
        let media_id = database
            .upsert_media(&NewMediaItem {
                source_kind: "manual_caption".to_string(),
                source_id: Some(source_id.to_string()),
                source_url: None,
                canonical_url: None,
                local_path: None,
                content_hash: None,
                title: source_id.to_string(),
                author: None,
                duration_ms: Some(TimeMs(2_000)),
                thumbnail_url: None,
                metadata_json: "{}".to_string(),
            })
            .unwrap();
        let cues = vec![CueDraft {
            start_ms: TimeMs(0),
            end_ms: TimeMs(2_000),
            text: format!("{text} networking."),
            raw_text: format!("{text} networking."),
        }];
        let (track_id, persisted) = database
            .insert_track_with_cues(
                &NewTextTrack {
                    media_id,
                    kind: "manual_captions".to_string(),
                    language: Some("en".to_string()),
                    format: "vtt".to_string(),
                    source_path: None,
                    is_preferred: true,
                    metadata_json: "{}".to_string(),
                },
                &cues,
            )
            .unwrap();
        let segments = build_segments(&persisted, SegmentOptions::default());
        database
            .replace_segments(media_id, track_id, &segments)
            .unwrap();
        media_id
    }
}
