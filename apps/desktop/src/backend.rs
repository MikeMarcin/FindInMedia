use anyhow::{bail, Context, Result};
use directories::ProjectDirs;
#[cfg(any(feature = "local-llm", test))]
use fim_core::PersistedCue;
use fim_core::{CollectionSummary, MediaId, MediaSummary, SearchResult, SegmentId, TimeMs};
use fim_db::{Database, SearchFeedback};
use fim_export::{
    render_transcript, render_transcript_with_cleanup, CommandTranscriptCleanupProvider,
    TranscriptFormat,
};
use fim_ingest::{
    import_local_caption, import_local_media, import_youtube_playlist, import_youtube_video,
    is_supported_media_path, is_supported_youtube_playlist_url, is_supported_youtube_url,
    resolve_tool_program, ImportCaptionOptions, ImportLocalMediaOptions, YoutubeImportOptions,
    YoutubeImportSummary, YoutubePlaylistImportOptions, YoutubePlaylistImportSummary,
};
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

#[derive(Debug, Clone)]
pub struct AppStatus {
    pub data_dir: String,
    pub db_path: String,
    pub ytdlp_available: bool,
    pub ytdlp_version: Option<String>,
    pub ffmpeg_available: bool,
    pub ffmpeg_version: Option<String>,
}

#[allow(dead_code)]
#[derive(Debug, Clone)]
pub struct SemanticStatusResponse {
    pub compiled: bool,
    pub profile_count: usize,
    pub embedding_model_count: usize,
    pub reranker_model_count: usize,
    pub retrieval_doc_count: i64,
    pub profiles: Vec<SemanticProfileDto>,
}

#[allow(dead_code)]
#[derive(Debug, Clone)]
pub struct SemanticProfileDto {
    pub profile_key: String,
    pub embedding_model_key: String,
    pub reranker_model_key: Option<String>,
    pub is_default: bool,
    pub retrieval_doc_count: i64,
}

#[derive(Debug, Clone)]
pub struct LocalLlmStatusResponse {
    pub compiled: bool,
    pub trained: bool,
    pub current: bool,
    pub summary: String,
}

#[derive(Debug, Clone)]
pub struct LocalLlmTrainingExportResponse {
    pub path: String,
    pub media_count: usize,
    pub example_count: usize,
    pub fingerprint_sha256: String,
}

#[derive(Debug, Clone)]
pub struct ImportRequest {
    pub input: String,
    pub title: Option<String>,
    pub source_kind: Option<String>,
    pub source_url: Option<String>,
    pub language: Option<String>,
    pub refresh: Option<bool>,
    pub limit: Option<usize>,
    pub transcribe: Option<bool>,
    pub whisper_model: Option<String>,
    pub whisper_command: Option<String>,
    pub ffmpeg_command: Option<String>,
}

#[allow(dead_code)]
#[derive(Debug, Clone)]
pub enum ImportResponse {
    Media {
        media_id: i64,
        track_id: Option<i64>,
        cue_count: usize,
        segment_count: usize,
        indexed: bool,
        artifact_path: Option<String>,
        metadata_artifact_path: Option<String>,
    },
    Playlist {
        collection_id: i64,
        title: String,
        imported_count: usize,
        skipped_count: usize,
        failed_count: usize,
        metadata_artifact_path: String,
        videos: Vec<PlaylistVideoDto>,
    },
}

#[allow(dead_code)]
#[derive(Debug, Clone)]
pub struct PlaylistVideoDto {
    pub position: usize,
    pub url: String,
    pub media_id: Option<i64>,
    pub indexed: bool,
    pub skipped: bool,
    pub error: Option<String>,
}

#[derive(Debug, Clone)]
pub struct SearchRequest {
    pub query: String,
    pub mode: String,
    pub profile: Option<String>,
    pub explain: bool,
    pub offline: bool,
    pub media_id: Option<i64>,
    pub collection_id: Option<i64>,
    pub limit: usize,
}

#[derive(Debug, Clone)]
pub struct LibraryAskRequest {
    pub question: String,
    pub profile: Option<String>,
    pub offline: bool,
    pub media_id: Option<i64>,
    pub collection_id: Option<i64>,
    pub limit: usize,
    pub allow_degraded: bool,
    pub use_local_llm: bool,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct LibraryAskResponse {
    pub answer: String,
    pub model_key: String,
    pub weak_evidence: bool,
    pub citations: Vec<LibraryAnswerCitation>,
    pub citation_summary: String,
    pub search_warnings: Vec<String>,
    pub degraded: bool,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct LibraryAnswerCitation {
    pub evidence_id: String,
    pub segment_id: i64,
    pub media_id: i64,
    pub title: String,
    pub timestamp: String,
    pub start_ms: i64,
    pub end_ms: i64,
    pub open_url: Option<String>,
}

#[derive(Debug, Clone)]
pub struct SearchFeedbackRequest {
    pub query: String,
    pub segment_id: Option<i64>,
    pub media_id: Option<i64>,
    pub action: String,
    pub metadata_json: Option<String>,
}

#[cfg(feature = "local-llm")]
type AnswerProviderSelection = (
    Box<dyn fim_semantic::AnswerSynthesizerProvider>,
    String,
    Vec<String>,
);

#[derive(Debug, Clone)]
pub struct LibraryResponse {
    pub media: Vec<MediaSummary>,
    pub collections: Vec<CollectionSummary>,
}

#[allow(dead_code)]
#[derive(Debug, Clone)]
pub struct TranscriptResponse {
    pub media_id: i64,
    pub title: String,
    pub cues: Vec<TranscriptCueDto>,
}

#[derive(Debug, Clone)]
pub struct TranscriptCueDto {
    pub start_ms: i64,
    pub end_ms: i64,
    pub timestamp: String,
    pub text: String,
}

#[derive(Debug, Clone)]
pub struct OpenResponse {
    pub target: String,
    pub timestamp: String,
}

#[derive(Debug, Clone)]
#[cfg_attr(not(feature = "local-llm"), allow(dead_code))]
pub struct ClipContextRequest {
    pub query: String,
    pub segment_id: i64,
    pub media_id: i64,
    pub start_ms: i64,
    pub end_ms: i64,
    pub title: String,
    pub timestamp: String,
    pub snippet: String,
}

#[derive(Debug, Clone)]
#[cfg_attr(not(feature = "local-llm"), allow(dead_code))]
pub struct ClipContextResponse {
    pub answer: String,
    pub model_key: String,
    pub weak_evidence: bool,
    pub diagnostic: Option<String>,
}

pub fn app_status() -> Result<AppStatus> {
    let data_dir = resolve_data_dir()?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    let db_path = db_path(&data_dir);
    Database::open(&db_path)?;
    let (ytdlp_available, ytdlp_version) = tool_status("yt-dlp", &["--version"]);
    let (ffmpeg_available, ffmpeg_version) = tool_status("ffmpeg", &["-version"]);

    Ok(AppStatus {
        data_dir: data_dir.to_string_lossy().into_owned(),
        db_path: db_path.to_string_lossy().into_owned(),
        ytdlp_available,
        ytdlp_version,
        ffmpeg_available,
        ffmpeg_version,
    })
}

pub fn list_library() -> Result<LibraryResponse> {
    let database = open_database()?;
    Ok(LibraryResponse {
        media: database.list_media()?,
        collections: database.list_collections()?,
    })
}

pub fn semantic_status() -> Result<SemanticStatusResponse> {
    #[cfg(feature = "semantic")]
    {
        let database = open_database()?;
        let profiles = database.list_semantic_profiles()?;
        let embedding_model_count = database.list_semantic_embedding_models()?.len();
        let reranker_model_count = database.list_semantic_reranker_models()?.len();
        let retrieval_doc_count = profiles
            .iter()
            .map(|profile| profile.retrieval_doc_count)
            .sum();
        let profile_count = profiles.len();
        let profiles = profiles
            .into_iter()
            .map(|profile| SemanticProfileDto {
                profile_key: profile.profile_key,
                embedding_model_key: profile.embedding_model_key,
                reranker_model_key: profile.reranker_model_key,
                is_default: profile.is_default,
                retrieval_doc_count: profile.retrieval_doc_count,
            })
            .collect();

        Ok(SemanticStatusResponse {
            compiled: true,
            profile_count,
            embedding_model_count,
            reranker_model_count,
            retrieval_doc_count,
            profiles,
        })
    }

    #[cfg(not(feature = "semantic"))]
    {
        Ok(SemanticStatusResponse {
            compiled: false,
            profile_count: 0,
            embedding_model_count: 0,
            reranker_model_count: 0,
            retrieval_doc_count: 0,
            profiles: Vec::new(),
        })
    }
}

pub fn local_llm_status() -> Result<LocalLlmStatusResponse> {
    #[cfg(feature = "local-llm")]
    {
        use fim_semantic::{LocalLlmTrainingManifest, LOCAL_LLM_TRAINING_MANIFEST_RELATIVE_PATH};

        let path = resolve_data_dir()?.join(LOCAL_LLM_TRAINING_MANIFEST_RELATIVE_PATH);
        if !path.is_file() {
            return Ok(LocalLlmStatusResponse {
                compiled: true,
                trained: false,
                current: false,
                summary: format!("compiled; no trained model manifest at {}", path.display()),
            });
        }

        let text = fs::read_to_string(&path)
            .with_context(|| format!("reading local LLM training manifest {}", path.display()))?;
        let manifest: LocalLlmTrainingManifest = serde_json::from_str(&text)
            .with_context(|| format!("parsing local LLM training manifest {}", path.display()))?;

        let database = open_database()?;
        let current_fingerprint = current_library_training_fingerprint(&database).ok();
        let current = manifest
            .library_fingerprint_sha256
            .as_ref()
            .zip(current_fingerprint.as_ref())
            .map(|(manifest_sha, current_fingerprint)| manifest_sha == &current_fingerprint.sha256)
            .unwrap_or(false);

        Ok(LocalLlmStatusResponse {
            compiled: true,
            trained: true,
            current,
            summary: local_llm_status_summary(&manifest, current_fingerprint.as_ref()),
        })
    }

    #[cfg(not(feature = "local-llm"))]
    {
        Ok(LocalLlmStatusResponse {
            compiled: false,
            trained: false,
            current: false,
            summary: "not compiled; rebuild desktop with --features local-llm".to_string(),
        })
    }
}

pub fn export_local_llm_training_data() -> Result<LocalLlmTrainingExportResponse> {
    #[cfg(feature = "local-llm")]
    {
        let data_dir = resolve_data_dir()?;
        fs::create_dir_all(&data_dir)
            .with_context(|| format!("creating data directory {}", data_dir.display()))?;
        let database = Database::open(&db_path(&data_dir))?;
        let documents = load_library_training_documents(&database)?;
        if documents.is_empty() {
            bail!("no indexed transcripts are available for local LLM training export");
        }
        let examples = fim_semantic::chat_training_examples_from_documents(
            &documents,
            &fim_semantic::LibraryTrainingOptions::default(),
        );
        if examples.is_empty() {
            bail!("no local LLM training examples were generated from indexed transcripts");
        }

        let fingerprint =
            fim_semantic::fingerprint_library_chat_training_examples(&examples, documents.len())?;
        let rendered = fim_semantic::render_chat_training_jsonl(&examples)?;
        let path = data_dir.join("local-llm/training.jsonl");
        if let Some(parent) = path.parent() {
            fs::create_dir_all(parent)
                .with_context(|| format!("creating local LLM directory {}", parent.display()))?;
        }
        fs::write(&path, rendered)
            .with_context(|| format!("writing local LLM training data {}", path.display()))?;

        Ok(LocalLlmTrainingExportResponse {
            path: path.to_string_lossy().into_owned(),
            media_count: documents.len(),
            example_count: examples.len(),
            fingerprint_sha256: fingerprint.sha256,
        })
    }

    #[cfg(not(feature = "local-llm"))]
    {
        bail!("local LLM training export not compiled; rebuild desktop with `--features local-llm`")
    }
}

#[cfg(feature = "local-llm")]
fn local_llm_status_summary(
    manifest: &fim_semantic::LocalLlmTrainingManifest,
    current_fingerprint: Option<&fim_semantic::LibraryTrainingFingerprint>,
) -> String {
    let examples = if manifest.training_examples > 0 {
        format!(" · {} examples", manifest.training_examples)
    } else {
        String::new()
    };
    let endpoint = manifest
        .endpoint
        .as_deref()
        .map(|endpoint| format!(" · {endpoint}"))
        .unwrap_or_default();
    let freshness = match (
        manifest.library_fingerprint_sha256.as_ref(),
        current_fingerprint,
    ) {
        (Some(manifest_sha), Some(current)) if manifest_sha == &current.sha256 => {
            " · current library".to_string()
        }
        (Some(_), Some(current)) => {
            format!(
                " · stale; current library {}",
                short_sha256(&current.sha256)
            )
        }
        (Some(_), None) => " · cannot inspect current library".to_string(),
        (None, _) => " · library fingerprint unknown".to_string(),
    };
    format!(
        "library-trained: {} · dataset {}{}{}{}",
        manifest.model_key,
        short_sha256(&manifest.dataset_sha256),
        examples,
        endpoint,
        freshness
    )
}

#[cfg(feature = "local-llm")]
fn current_library_training_fingerprint(
    database: &Database,
) -> Result<fim_semantic::LibraryTrainingFingerprint> {
    let documents = load_library_training_documents(database)?;
    let examples = fim_semantic::chat_training_examples_from_documents(
        &documents,
        &fim_semantic::LibraryTrainingOptions::default(),
    );
    fim_semantic::fingerprint_library_chat_training_examples(&examples, documents.len())
}

#[cfg(feature = "local-llm")]
fn load_library_training_documents(
    database: &Database,
) -> Result<Vec<fim_core::TranscriptDocument>> {
    let mut documents = Vec::new();
    for media in database.list_media()? {
        if let Ok(document) = database.load_transcript(media.id) {
            documents.push(document);
        }
    }
    Ok(documents)
}

pub fn import_source(request: ImportRequest) -> Result<ImportResponse> {
    let data_dir = resolve_data_dir()?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    let mut database = Database::open(&db_path(&data_dir))?;
    let language = request.language.unwrap_or_else(|| "en".to_string());
    let refresh = request.refresh.unwrap_or(false);

    if is_supported_youtube_playlist_url(&request.input) {
        return playlist_response(import_youtube_playlist(
            &mut database,
            &data_dir,
            YoutubePlaylistImportOptions {
                url: request.input,
                language,
                refresh,
                limit: request.limit,
            },
        )?);
    }

    if is_supported_youtube_url(&request.input) {
        return media_response(import_youtube_video(
            &mut database,
            &data_dir,
            YoutubeImportOptions {
                url: request.input,
                language,
                refresh,
            },
        )?);
    }

    let path = PathBuf::from(&request.input);
    if request.transcribe.unwrap_or(false) && is_supported_media_path(&path) {
        let whisper_model = request
            .whisper_model
            .filter(|value| !value.trim().is_empty())
            .map(PathBuf::from)
            .context("local media transcription needs a whisper model path")?;
        let summary = import_local_media(
            &mut database,
            &data_dir,
            ImportLocalMediaOptions {
                path,
                title: request.title,
                language: Some(language),
                ffmpeg_command: request
                    .ffmpeg_command
                    .unwrap_or_else(|| "ffmpeg".to_string()),
                whisper_command: request
                    .whisper_command
                    .unwrap_or_else(|| "whisper-cli".to_string()),
                whisper_model,
            },
        )?;

        return Ok(ImportResponse::Media {
            media_id: summary.media_id.0,
            track_id: Some(summary.track_id.0),
            cue_count: summary.cue_count,
            segment_count: summary.segment_count,
            indexed: summary.indexed,
            artifact_path: Some(summary.artifact_path),
            metadata_artifact_path: None,
        });
    }

    let title = request
        .title
        .or_else(|| infer_title_from_path(&path))
        .context("local caption import needs a title or filename stem")?;
    let summary = import_local_caption(
        &mut database,
        &data_dir,
        ImportCaptionOptions {
            path,
            title,
            source_kind: request.source_kind,
            source_url: request.source_url,
            language: Some(language),
        },
    )?;

    Ok(ImportResponse::Media {
        media_id: summary.media_id.0,
        track_id: Some(summary.track_id.0),
        cue_count: summary.cue_count,
        segment_count: summary.segment_count,
        indexed: summary.indexed,
        artifact_path: Some(summary.artifact_path),
        metadata_artifact_path: None,
    })
}

pub fn search(request: SearchRequest) -> Result<Vec<SearchResult>> {
    let database = open_database()?;
    database.search(&fim_query::SearchOptions {
        query: request.query,
        mode: parse_query_mode(&request.mode)?,
        semantic_profile: request.profile,
        explain: request.explain,
        offline: request.offline,
        media_id: request.media_id.map(MediaId),
        collection_id: request.collection_id,
        limit: request.limit,
    })
}

#[cfg(feature = "local-llm")]
pub fn ask_library(request: LibraryAskRequest) -> Result<LibraryAskResponse> {
    use fim_semantic::{
        AnswerSynthesisInput, AnswerSynthesizerProvider, EvidenceOnlyAnswerSynthesizerProvider,
    };

    let database = open_database()?;
    let search_options = fim_query::SearchOptions {
        query: request.question.clone(),
        mode: fim_query::QueryMode::Hybrid,
        semantic_profile: request.profile.clone(),
        explain: true,
        offline: request.offline,
        media_id: request.media_id.map(MediaId),
        collection_id: request.collection_id,
        limit: request.limit,
    };
    let mut degraded = false;
    let mut search_warnings = Vec::new();
    let results = match database.search(&search_options) {
        Ok(results) => results,
        Err(error) if request.allow_degraded => {
            degraded = true;
            search_warnings.push(format!(
                "hybrid retrieval unavailable ({error}); fell back to lexical retrieval"
            ));
            database.search(&fim_query::SearchOptions {
                mode: fim_query::QueryMode::Lexical,
                semantic_profile: None,
                ..search_options
            })?
        }
        Err(error) => return Err(error),
    };
    collect_search_warnings(&results, &mut search_warnings);
    let evidence = answer_evidence_from_results(results);
    let input = AnswerSynthesisInput {
        question: request.question,
        evidence,
    };
    let (mut provider, mut model_key, provider_warnings) =
        answer_provider_for_library(request.use_local_llm);
    search_warnings.extend(provider_warnings);
    let mut output = match provider.synthesize(&input) {
        Ok(output) => output,
        Err(error) => {
            search_warnings.push(format!(
                "answer model {model_key} unavailable ({error}); used evidence-only context"
            ));
            let mut provider = EvidenceOnlyAnswerSynthesizerProvider::default();
            model_key = "Evidence-only context".to_string();
            provider.synthesize(&input)?
        }
    };
    output.search_warnings = search_warnings;
    let citations = output
        .citations
        .iter()
        .map(library_citation_from_answer)
        .collect::<Vec<_>>();
    let citation_summary = render_citation_summary(&citations);

    Ok(LibraryAskResponse {
        answer: output.answer,
        model_key,
        weak_evidence: output.weak_evidence,
        citations,
        citation_summary,
        search_warnings: output.search_warnings,
        degraded,
    })
}

#[cfg(not(feature = "local-llm"))]
pub fn ask_library(_request: LibraryAskRequest) -> Result<LibraryAskResponse> {
    bail!("library ask support not compiled; rebuild desktop with `--features local-llm`")
}

#[cfg(feature = "local-llm")]
fn answer_evidence_from_results(results: Vec<SearchResult>) -> Vec<fim_semantic::AnswerEvidence> {
    results
        .into_iter()
        .enumerate()
        .map(|(index, result)| fim_semantic::AnswerEvidence {
            evidence_id: format!("E{}", index + 1),
            segment_id: result.segment_id,
            media_id: result.media_id,
            title: result.title,
            timestamp: result.timestamp,
            start_ms: result.start_ms.0,
            end_ms: result.end_ms.0,
            open_url: result.open_url,
            source_url: result.source_url,
            collection_titles: result.collection_titles,
            snippet: result.snippet,
        })
        .collect()
}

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

#[cfg(feature = "local-llm")]
fn answer_provider_for_library(use_local_llm: bool) -> AnswerProviderSelection {
    if !use_local_llm || !http_local_llm_enabled() {
        return (
            Box::new(fim_semantic::EvidenceOnlyAnswerSynthesizerProvider::default()),
            "Evidence-only context".to_string(),
            Vec::new(),
        );
    }

    match local_llm_answer_provider() {
        Ok(Some(provider)) => provider,
        Ok(None) => (
            Box::new(fim_semantic::EvidenceOnlyAnswerSynthesizerProvider::default()),
            "No configured embedded model".to_string(),
            vec!["no local LLM model configured; used evidence-only context".to_string()],
        ),
        Err(error) => (
            Box::new(fim_semantic::EvidenceOnlyAnswerSynthesizerProvider::default()),
            "External local LLM endpoint unavailable".to_string(),
            vec![format!(
                "external local LLM endpoint unavailable ({error}); used evidence-only context"
            )],
        ),
    }
}

#[cfg(feature = "local-llm")]
fn http_local_llm_enabled() -> bool {
    std::env::var("FINDINMEDIA_ENABLE_HTTP_LOCAL_LLM")
        .map(|value| value.trim() == "1")
        .unwrap_or(false)
}

#[cfg(feature = "local-llm")]
fn local_llm_answer_provider() -> Result<Option<AnswerProviderSelection>> {
    use fim_semantic::{
        LocalHttpAnswerSynthesizerProvider, LocalLlmEndpointKind, LocalLlmTrainingManifest,
        DEFAULT_OLLAMA_GENERATE_ENDPOINT,
    };

    let manifest = load_local_llm_training_manifest::<LocalLlmTrainingManifest>()?;
    let model_key = std::env::var("FINDINMEDIA_LOCAL_LLM_MODEL")
        .ok()
        .filter(|value| !value.trim().is_empty())
        .or_else(|| manifest.as_ref().map(|manifest| manifest.model_key.clone()));
    let Some(model_key) = model_key else {
        return Ok(None);
    };
    let endpoint_kind = std::env::var("FINDINMEDIA_LOCAL_LLM_ENDPOINT_KIND")
        .ok()
        .and_then(|value| parse_endpoint_kind(&value))
        .or_else(|| manifest.as_ref().map(|manifest| manifest.endpoint_kind))
        .unwrap_or(LocalLlmEndpointKind::OllamaGenerate);
    let endpoint = std::env::var("FINDINMEDIA_LOCAL_LLM_ENDPOINT")
        .ok()
        .filter(|value| !value.trim().is_empty())
        .or_else(|| {
            manifest
                .as_ref()
                .and_then(|manifest| manifest.endpoint.clone())
        })
        .unwrap_or_else(|| {
            if endpoint_kind == LocalLlmEndpointKind::OpenAiChat {
                "http://127.0.0.1:8080/v1/chat/completions".to_string()
            } else {
                DEFAULT_OLLAMA_GENERATE_ENDPOINT.to_string()
            }
        });
    let request_model_key = manifest
        .as_ref()
        .filter(|_| endpoint_kind == LocalLlmEndpointKind::OpenAiChat)
        .and_then(|manifest| manifest.base_model.clone())
        .unwrap_or_else(|| model_key.clone());
    let adapter_path = manifest
        .as_ref()
        .filter(|_| endpoint_kind == LocalLlmEndpointKind::OpenAiChat)
        .and_then(|manifest| manifest.adapter_path.clone());
    let model_label = manifest
        .as_ref()
        .map(|manifest| {
            format!(
                "{} · library-trained · dataset {}",
                model_key,
                short_sha256(&manifest.dataset_sha256)
            )
        })
        .unwrap_or_else(|| model_key.clone());
    let provider = LocalHttpAnswerSynthesizerProvider::with_endpoint_kind(
        request_model_key,
        endpoint,
        endpoint_kind,
    )
    .with_adapter_path(adapter_path);
    provider.health_check()?;

    Ok(Some((Box::new(provider), model_label, Vec::new())))
}
#[cfg(feature = "local-llm")]
fn library_citation_from_answer(citation: &fim_semantic::AnswerCitation) -> LibraryAnswerCitation {
    LibraryAnswerCitation {
        evidence_id: citation.evidence_id.clone(),
        segment_id: citation.segment_id.0,
        media_id: citation.media_id.0,
        title: citation.title.clone(),
        timestamp: citation.timestamp.clone(),
        start_ms: citation.start_ms,
        end_ms: citation.end_ms,
        open_url: citation.open_url.clone(),
    }
}

fn render_citation_summary(citations: &[LibraryAnswerCitation]) -> String {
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

pub fn get_transcript(media_id: i64) -> Result<TranscriptResponse> {
    let database = open_database()?;
    let document = database.load_transcript(MediaId(media_id))?;
    let cues = document
        .cues
        .iter()
        .map(|cue| TranscriptCueDto {
            start_ms: cue.start_ms.0,
            end_ms: cue.end_ms.0,
            timestamp: cue.start_ms.format_display(),
            text: cue.text.clone(),
        })
        .collect();

    Ok(TranscriptResponse {
        media_id,
        title: document.media.title,
        cues,
    })
}

#[cfg(feature = "local-llm")]
pub fn synthesize_clip_context(request: ClipContextRequest) -> Result<ClipContextResponse> {
    use fim_semantic::{AnswerEvidence, AnswerSynthesisInput};

    let database = open_database()?;
    let snippet = clip_context_evidence_snippet(&database, &request)
        .unwrap_or_else(|_| request.snippet.clone());
    let input = AnswerSynthesisInput {
        question: request.query,
        evidence: vec![AnswerEvidence {
            evidence_id: "E1".to_string(),
            segment_id: fim_core::SegmentId(request.segment_id),
            media_id: MediaId(request.media_id),
            title: request.title,
            timestamp: request.timestamp,
            start_ms: request.start_ms,
            end_ms: request.end_ms,
            open_url: None,
            source_url: None,
            collection_titles: Vec::new(),
            snippet,
        }],
    };

    if !http_local_llm_enabled() {
        return evidence_only_clip_context_response(&input, "Evidence-only context", None);
    }

    clip_context_response_from_provider_result(&input, local_llm_answer_provider())
}

#[cfg(feature = "local-llm")]
fn clip_context_response_from_provider_result(
    input: &fim_semantic::AnswerSynthesisInput,
    provider_result: Result<Option<AnswerProviderSelection>>,
) -> Result<ClipContextResponse> {
    match provider_result {
        Ok(Some((mut provider, model_key, provider_warnings))) => {
            let output = match provider.synthesize(input) {
                Ok(output) => output,
                Err(error) => {
                    let diagnostic = Some(format!(
                        "external local LLM endpoint unavailable ({error}); used evidence-only context"
                    ));
                    return evidence_only_clip_context_response(
                        input,
                        "External local LLM endpoint unavailable",
                        diagnostic,
                    );
                }
            };

            Ok(ClipContextResponse {
                answer: output.answer,
                model_key,
                weak_evidence: output.weak_evidence,
                diagnostic: diagnostic_from_warnings(provider_warnings),
            })
        }
        Ok(None) => evidence_only_clip_context_response(
            input,
            "No configured embedded model",
            Some("no configured local LLM model; used evidence-only context".to_string()),
        ),
        Err(error) => evidence_only_clip_context_response(
            input,
            "External local LLM endpoint unavailable",
            Some(format!(
                "external local LLM endpoint unavailable ({error}); used evidence-only context"
            )),
        ),
    }
}

#[cfg(feature = "local-llm")]
fn evidence_only_clip_context_response(
    input: &fim_semantic::AnswerSynthesisInput,
    model_key: &str,
    diagnostic: Option<String>,
) -> Result<ClipContextResponse> {
    let mut provider = fim_semantic::EvidenceOnlyAnswerSynthesizerProvider::default();
    let output = fim_semantic::AnswerSynthesizerProvider::synthesize(&mut provider, input)?;

    Ok(ClipContextResponse {
        answer: output.answer,
        model_key: model_key.to_string(),
        weak_evidence: output.weak_evidence,
        diagnostic,
    })
}

#[cfg(feature = "local-llm")]
fn diagnostic_from_warnings(warnings: Vec<String>) -> Option<String> {
    (!warnings.is_empty()).then(|| warnings.join("; "))
}

#[cfg(feature = "local-llm")]
fn clip_context_evidence_snippet(
    database: &Database,
    request: &ClipContextRequest,
) -> Result<String> {
    let document = database.load_transcript(MediaId(request.media_id))?;
    Ok(render_clip_context_evidence_snippet(
        &document.cues,
        TimeMs(request.start_ms),
        TimeMs(request.end_ms),
        &request.snippet,
    ))
}

#[cfg(any(feature = "local-llm", test))]
const CLIP_CONTEXT_WINDOW_MS: i64 = 30_000;
#[cfg(any(feature = "local-llm", test))]
const CLIP_CONTEXT_MAX_CHARS: usize = 4_000;

#[cfg(any(feature = "local-llm", test))]
fn render_clip_context_evidence_snippet(
    cues: &[PersistedCue],
    hit_start: TimeMs,
    hit_end: TimeMs,
    fallback_snippet: &str,
) -> String {
    let window_start = hit_start.0.saturating_sub(CLIP_CONTEXT_WINDOW_MS).max(0);
    let window_end = hit_end
        .0
        .saturating_add(CLIP_CONTEXT_WINDOW_MS)
        .max(window_start);
    let mut rendered = String::new();

    for cue in cues
        .iter()
        .filter(|cue| cue.end_ms.0 >= window_start && cue.start_ms.0 <= window_end)
    {
        let text = cue.text.trim();
        if text.is_empty() {
            continue;
        }
        let prefix = if cue.start_ms.0 <= hit_end.0 && cue.end_ms.0 >= hit_start.0 {
            "selected "
        } else {
            ""
        };
        let line = format!("[{}] {prefix}{text}\n", cue.start_ms.format_display());
        if rendered.chars().count() + line.chars().count() > CLIP_CONTEXT_MAX_CHARS {
            break;
        }
        rendered.push_str(&line);
    }

    let rendered = rendered.trim();
    if rendered.is_empty() {
        fallback_snippet.replace("[[", "").replace("]]", "")
    } else {
        rendered.to_string()
    }
}

#[cfg(feature = "local-llm")]
fn short_sha256(value: &str) -> String {
    value.chars().take(12).collect()
}

#[cfg(feature = "local-llm")]
fn parse_endpoint_kind(value: &str) -> Option<fim_semantic::LocalLlmEndpointKind> {
    match value.trim().to_ascii_lowercase().as_str() {
        "ollama" | "ollama-generate" | "ollama_generate" => {
            Some(fim_semantic::LocalLlmEndpointKind::OllamaGenerate)
        }
        "openai" | "openai-chat" | "openai_chat" => {
            Some(fim_semantic::LocalLlmEndpointKind::OpenAiChat)
        }
        _ => None,
    }
}

#[cfg(feature = "local-llm")]
fn load_local_llm_training_manifest<T>() -> Result<Option<T>>
where
    T: serde::de::DeserializeOwned,
{
    use fim_semantic::LOCAL_LLM_TRAINING_MANIFEST_RELATIVE_PATH;

    let path = resolve_data_dir()?.join(LOCAL_LLM_TRAINING_MANIFEST_RELATIVE_PATH);
    if !path.is_file() {
        return Ok(None);
    }
    let text = fs::read_to_string(&path)
        .with_context(|| format!("reading local LLM training manifest {}", path.display()))?;
    serde_json::from_str(&text)
        .with_context(|| format!("parsing local LLM training manifest {}", path.display()))
        .map(Some)
}

#[cfg(not(feature = "local-llm"))]
#[allow(dead_code)]
pub fn synthesize_clip_context(request: ClipContextRequest) -> Result<ClipContextResponse> {
    Ok(ClipContextResponse {
        answer: format!(
            "The strongest retrieved evidence is in {} at {}. See segment {}.",
            request.title, request.timestamp, request.segment_id
        ),
        model_key: "No configured embedded model".to_string(),
        weak_evidence: false,
        diagnostic: None,
    })
}

pub fn render_transcript_format(
    media_id: i64,
    format: &str,
    cleanup_command: Option<String>,
    cleanup_args: Vec<String>,
    cleanup_model: Option<String>,
) -> Result<String> {
    let database = open_database()?;
    let document = database.load_transcript(MediaId(media_id))?;
    let format = parse_transcript_format(format)?;
    let cleanup_command = cleanup_command.filter(|command| !command.trim().is_empty());

    if cleanup_command.is_none() && (!cleanup_args.is_empty() || cleanup_model.is_some()) {
        bail!("cleanup arguments require a cleanup command");
    }

    if let Some(cleanup_command) = cleanup_command {
        let provider =
            CommandTranscriptCleanupProvider::new(cleanup_command, cleanup_args, cleanup_model);
        Ok(render_transcript_with_cleanup(&document, format, &provider)?.text)
    } else {
        render_transcript(&document, format)
    }
}

pub fn record_search_feedback(request: SearchFeedbackRequest) -> Result<i64> {
    let database = open_database()?;
    database.record_search_feedback(&SearchFeedback {
        query: request.query,
        segment_id: request.segment_id.map(SegmentId),
        media_id: request.media_id.map(MediaId),
        action: request.action,
        source: "desktop".to_string(),
        metadata_json: request
            .metadata_json
            .filter(|value| !value.trim().is_empty())
            .unwrap_or_else(|| "{}".to_string()),
    })
}

pub fn open_media(media_id: i64, time: &str) -> Result<OpenResponse> {
    let database = open_database()?;
    let timestamp =
        TimeMs::parse_display(time).with_context(|| format!("parsing time {time:?}"))?;
    let target = database.open_target_for_media(MediaId(media_id), timestamp)?;
    open_platform_target(&target.target)?;
    Ok(OpenResponse {
        target: target.target,
        timestamp: target.timestamp.format_display(),
    })
}

fn open_database() -> Result<Database> {
    let data_dir = resolve_data_dir()?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    Database::open(&db_path(&data_dir))
}

fn resolve_data_dir() -> Result<PathBuf> {
    #[cfg(test)]
    if let Some(path) = std::env::var_os("FINDINMEDIA_TEST_DATA_DIR") {
        return Ok(PathBuf::from(path));
    }

    let project_dirs = ProjectDirs::from("com", "findinmedia", "FindInMedia")
        .context("could not resolve platform data directory")?;
    Ok(project_dirs.data_dir().to_path_buf())
}

fn db_path(data_dir: &Path) -> PathBuf {
    data_dir.join("findinmedia.sqlite3")
}

fn tool_status(program: &str, args: &[&str]) -> (bool, Option<String>) {
    let Some(executable) = resolve_tool_program(program) else {
        return (false, None);
    };
    match Command::new(executable).args(args).output() {
        Ok(output) if output.status.success() => (
            true,
            Some(
                String::from_utf8_lossy(&output.stdout)
                    .lines()
                    .next()
                    .unwrap_or("available")
                    .trim()
                    .to_string(),
            ),
        ),
        _ => (false, None),
    }
}

fn parse_query_mode(mode: &str) -> Result<fim_query::QueryMode> {
    match mode {
        "auto" => Ok(fim_query::QueryMode::Auto),
        "lexical" => Ok(fim_query::QueryMode::Lexical),
        "phrase" => Ok(fim_query::QueryMode::Phrase),
        "terms" => Ok(fim_query::QueryMode::Terms),
        "semantic" => Ok(fim_query::QueryMode::Semantic),
        "hybrid" => Ok(fim_query::QueryMode::Hybrid),
        other => bail!("unsupported search mode: {other}"),
    }
}

fn parse_transcript_format(format: &str) -> Result<TranscriptFormat> {
    match format {
        "markdown" => Ok(TranscriptFormat::Markdown),
        "text" | "txt" => Ok(TranscriptFormat::Text),
        "json" => Ok(TranscriptFormat::Json),
        "vtt" => Ok(TranscriptFormat::Vtt),
        "srt" => Ok(TranscriptFormat::Srt),
        other => bail!("unsupported transcript format: {other}"),
    }
}

fn media_response(summary: YoutubeImportSummary) -> Result<ImportResponse> {
    Ok(ImportResponse::Media {
        media_id: summary.media_id.0,
        track_id: summary.track_id.map(|track_id| track_id.0),
        cue_count: summary.cue_count,
        segment_count: summary.segment_count,
        indexed: summary.indexed,
        artifact_path: summary.caption_artifact_path,
        metadata_artifact_path: Some(summary.metadata_artifact_path),
    })
}

fn playlist_response(summary: YoutubePlaylistImportSummary) -> Result<ImportResponse> {
    Ok(ImportResponse::Playlist {
        collection_id: summary.collection_id.0,
        title: summary.title,
        imported_count: summary.imported_count,
        skipped_count: summary.skipped_count,
        failed_count: summary.failed_count,
        metadata_artifact_path: summary.metadata_artifact_path,
        videos: summary
            .videos
            .into_iter()
            .map(|video| PlaylistVideoDto {
                position: video.position,
                url: video.url,
                media_id: video.media_id.map(|media_id| media_id.0),
                indexed: video.indexed,
                skipped: video.skipped,
                error: video.error,
            })
            .collect(),
    })
}

fn infer_title_from_path(path: &Path) -> Option<String> {
    path.file_stem()
        .and_then(|stem| stem.to_str())
        .map(|stem| stem.replace(['_', '-'], " "))
}

fn open_platform_target(target: &str) -> Result<()> {
    #[cfg(target_os = "macos")]
    let mut command = {
        let mut command = Command::new("open");
        command.arg(target);
        command
    };

    #[cfg(target_os = "windows")]
    let mut command = {
        let mut command = Command::new("rundll32");
        command.args(["url.dll,FileProtocolHandler", target]);
        command
    };

    #[cfg(all(unix, not(target_os = "macos")))]
    let mut command = {
        let mut command = Command::new("xdg-open");
        command.arg(target);
        command
    };

    let status = command
        .status()
        .with_context(|| format!("opening target {target}"))?;
    if !status.success() {
        bail!("platform opener failed for {target} with status {status}");
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use fim_core::{CueDraft, CueId, SegmentDraft, TrackId};
    use fim_db::{NewMediaItem, NewTextTrack};
    use std::sync::{Mutex, MutexGuard};
    use std::time::{SystemTime, UNIX_EPOCH};

    static TEST_BACKEND_ENV_LOCK: Mutex<()> = Mutex::new(());

    struct TestBackendEnv {
        data_dir: PathBuf,
        _guard: MutexGuard<'static, ()>,
    }

    impl TestBackendEnv {
        fn new() -> Self {
            let guard = TEST_BACKEND_ENV_LOCK.lock().unwrap();
            let nanos = SystemTime::now()
                .duration_since(UNIX_EPOCH)
                .unwrap()
                .as_nanos();
            let data_dir = std::env::temp_dir().join(format!(
                "findinmedia-backend-test-{}-{nanos}",
                std::process::id()
            ));
            fs::create_dir_all(&data_dir).unwrap();
            std::env::set_var("FINDINMEDIA_TEST_DATA_DIR", &data_dir);
            clear_local_llm_env();
            Self {
                data_dir,
                _guard: guard,
            }
        }

        fn data_dir(&self) -> &Path {
            &self.data_dir
        }
    }

    impl Drop for TestBackendEnv {
        fn drop(&mut self) {
            clear_local_llm_env();
            std::env::remove_var("FINDINMEDIA_TEST_DATA_DIR");
            let _ = fs::remove_dir_all(&self.data_dir);
        }
    }

    fn clear_local_llm_env() {
        std::env::remove_var("FINDINMEDIA_ENABLE_HTTP_LOCAL_LLM");
        std::env::remove_var("FINDINMEDIA_LOCAL_LLM_MODEL");
        std::env::remove_var("FINDINMEDIA_LOCAL_LLM_ENDPOINT");
        std::env::remove_var("FINDINMEDIA_LOCAL_LLM_ENDPOINT_KIND");
    }

    fn insert_backend_fixture(data_dir: &Path, title: &str, text: &str) -> (i64, i64) {
        let mut database = Database::open(&db_path(data_dir)).unwrap();
        let media_id = database
            .upsert_media(&NewMediaItem {
                source_kind: "manual_caption".to_string(),
                source_id: Some("fixture".to_string()),
                source_url: None,
                canonical_url: None,
                local_path: None,
                content_hash: None,
                title: title.to_string(),
                author: None,
                duration_ms: Some(TimeMs(6_000)),
                thumbnail_url: None,
                metadata_json: "{}".to_string(),
            })
            .unwrap();
        let cues = vec![CueDraft {
            start_ms: TimeMs(1_000),
            end_ms: TimeMs(4_000),
            text: text.to_string(),
            raw_text: text.to_string(),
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
        let segments = vec![SegmentDraft {
            position: 0,
            start_ms: TimeMs(1_000),
            end_ms: TimeMs(4_000),
            text: text.to_string(),
            normalized_text: text.to_ascii_lowercase(),
            cue_start_id: persisted[0].id,
            cue_end_id: persisted[0].id,
            segmenter_version: "test".to_string(),
        }];
        database
            .replace_segments(media_id, track_id, &segments)
            .unwrap();
        (media_id.0, 1)
    }

    #[test]
    fn backend_search_works_independently_of_local_llm_env() {
        let env = TestBackendEnv::new();
        insert_backend_fixture(
            env.data_dir(),
            "Programming Interview",
            "for example bjarne",
        );
        std::env::set_var("FINDINMEDIA_ENABLE_HTTP_LOCAL_LLM", "1");
        std::env::set_var("FINDINMEDIA_LOCAL_LLM_MODEL", "missing-model");
        std::env::set_var(
            "FINDINMEDIA_LOCAL_LLM_ENDPOINT",
            "http://127.0.0.1:1/api/generate",
        );

        let results = search(SearchRequest {
            query: "bjarne".to_string(),
            mode: "auto".to_string(),
            profile: None,
            explain: false,
            offline: true,
            media_id: None,
            collection_id: None,
            limit: 10,
        })
        .unwrap();

        assert_eq!(results.len(), 1);
        assert_eq!(results[0].title, "Programming Interview");
    }

    #[cfg(feature = "local-llm")]
    #[test]
    fn synthesize_clip_context_without_http_enabled_returns_evidence_only() {
        let env = TestBackendEnv::new();
        let (media_id, segment_id) = insert_backend_fixture(
            env.data_dir(),
            "Programming Interview",
            "for example bjarne",
        );

        let response = synthesize_clip_context(ClipContextRequest {
            query: "where was bjarne mentioned?".to_string(),
            segment_id,
            media_id,
            start_ms: 1_000,
            end_ms: 4_000,
            title: "Programming Interview".to_string(),
            timestamp: "00:01".to_string(),
            snippet: "for example [[bjarne]]".to_string(),
        })
        .unwrap();

        assert_eq!(response.model_key, "Evidence-only context");
        assert!(response.answer.contains("Programming Interview at 00:01"));
        assert!(response.diagnostic.is_none());
        assert!(!response.answer.contains("Connection refused"));
    }

    #[cfg(feature = "local-llm")]
    #[test]
    fn clip_context_provider_error_falls_back_to_evidence_only() {
        let input = fim_semantic::AnswerSynthesisInput {
            question: "where was bjarne mentioned?".to_string(),
            evidence: vec![fim_semantic::AnswerEvidence {
                evidence_id: "E1".to_string(),
                segment_id: SegmentId(1),
                media_id: MediaId(1),
                title: "Programming Interview".to_string(),
                timestamp: "00:01".to_string(),
                start_ms: 1_000,
                end_ms: 4_000,
                open_url: None,
                source_url: None,
                collection_titles: Vec::new(),
                snippet: "for example bjarne".to_string(),
            }],
        };

        let response = clip_context_response_from_provider_result(
            &input,
            Err(anyhow::anyhow!("connection refused")),
        )
        .unwrap();

        assert_eq!(
            response.model_key,
            "External local LLM endpoint unavailable"
        );
        assert!(response.answer.contains("Programming Interview at 00:01"));
        assert!(!response.answer.contains("connection refused"));
        assert!(response
            .diagnostic
            .as_deref()
            .unwrap()
            .contains("connection refused"));
    }

    #[test]
    fn clip_context_evidence_includes_timestamped_surrounding_transcript() {
        let cues = vec![
            cue(1, 6_000, 7_000, "intro line"),
            cue(2, 35_000, 36_000, "first hit line"),
            cue(3, 36_000, 37_000, "second hit line"),
            cue(4, 66_000, 67_000, "nearby closing line"),
            cue(5, 120_000, 121_000, "outside context window"),
        ];

        let snippet =
            render_clip_context_evidence_snippet(&cues, TimeMs(35_000), TimeMs(37_000), "");

        assert!(snippet.contains("[00:06] intro line"));
        assert!(snippet.contains("[00:35] selected first hit line"));
        assert!(snippet.contains("[00:36] selected second hit line"));
        assert!(snippet.contains("[01:06] nearby closing line"));
        assert!(!snippet.contains("outside context window"));
    }

    #[test]
    fn clip_context_evidence_falls_back_to_clean_snippet() {
        let snippet = render_clip_context_evidence_snippet(
            &[],
            TimeMs(35_000),
            TimeMs(37_000),
            "before [[hit]] after",
        );

        assert_eq!(snippet, "before hit after");
    }

    fn cue(id: i64, start_ms: i64, end_ms: i64, text: &str) -> PersistedCue {
        PersistedCue {
            id: CueId(id),
            track_id: TrackId(1),
            position: id - 1,
            start_ms: TimeMs(start_ms),
            end_ms: TimeMs(end_ms),
            text: text.to_string(),
            raw_text: text.to_string(),
        }
    }
}
