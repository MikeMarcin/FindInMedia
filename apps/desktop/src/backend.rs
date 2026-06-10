use crate::diagnostics;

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
use fim_ingest::external_tool::{sanitize_args, tool_search_summary};
use fim_ingest::{
    import_local_caption, import_local_media_with_runner,
    import_youtube_playlist_with_runner_and_progress, import_youtube_video_with_runner,
    is_supported_media_path, is_supported_youtube_playlist_url, is_supported_youtube_url,
    resolve_tool_program, ExternalToolError, ExternalToolRunner, ImportCaptionOptions,
    ImportLocalMediaOptions, ToolOutput, ToolRunner, YoutubeImportOptions, YoutubeImportSummary,
    YoutubePlaylistImportOptions, YoutubePlaylistImportProgress, YoutubePlaylistImportSummary,
};
use std::collections::HashMap;
use std::fs;
use std::io::{self, Error, Read};
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::{
    atomic::{AtomicBool, Ordering},
    Arc, Mutex, OnceLock,
};
use std::thread;
use std::time::{Duration, SystemTime, UNIX_EPOCH};

#[cfg(feature = "semantic")]
const CURATED_SEMANTIC_MODEL_KEY: &str = "qdrant-bge-small-en-v1.5-onnx-q";
#[cfg(feature = "semantic")]
const CURATED_SEMANTIC_PROFILE_KEY: &str = "default-local-v1";
#[cfg(feature = "semantic")]
const CURATED_SEMANTIC_MODEL_DIMS: i64 = 384;
#[cfg(feature = "semantic")]
const CURATED_SEMANTIC_MODEL_REVISION: &str = "1f3d275a6ce3ce89dcdd43f3332af99a65d34fd6";
#[cfg(feature = "semantic")]
const CURATED_SEMANTIC_MODEL_REPO: &str = "Qdrant/bge-small-en-v1.5-onnx-Q";
#[cfg(feature = "semantic")]
const CURATED_SEMANTIC_MODEL_DIR: &str = "qdrant-bge-small-en-v1.5-onnx-q-1f3d275";
#[cfg(feature = "semantic")]
const CURATED_SEMANTIC_ONNX_FILE: &str = "model_optimized.onnx";
#[cfg(feature = "semantic")]
const SEMANTIC_MODEL_FILES: &[&str] = &[
    "config.json",
    "model_optimized.onnx",
    "special_tokens_map.json",
    "tokenizer.json",
    "tokenizer_config.json",
    "vocab.txt",
];

#[derive(Debug, Clone)]
pub struct AppStatus {
    pub data_dir: String,
    pub db_path: String,
    pub log_dir: String,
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
    pub embedding_count: i64,
    pub vector_index_count: i64,
    pub default_profile_exists: bool,
    pub index_stale: Option<bool>,
    pub current_embedding_model_key: Option<String>,
    pub current_embedding_provider: Option<String>,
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
    pub provider: String,
    pub model_key: Option<String>,
    pub model_options: Vec<String>,
    pub running: bool,
    pub model_installed: bool,
    pub ready: bool,
    pub summary: String,
    pub diagnostic: Option<String>,
}

#[derive(Debug, Clone, Default, serde::Deserialize, serde::Serialize)]
struct DesktopLocalAiSettings {
    ollama_model: Option<String>,
}

#[derive(Debug, Clone, Default, serde::Deserialize, serde::Serialize)]
pub struct DesktopSettings {
    pub semantic_setup_suggestion_dismissed: bool,
}

#[derive(Debug, Clone)]
pub struct LocalLlmTrainingExportResponse {
    pub path: String,
    pub media_count: usize,
    pub example_count: usize,
    pub fingerprint_sha256: String,
}

#[derive(Debug, Clone)]
pub struct SemanticSetupResponse {
    pub profile_key: String,
    pub model_key: String,
    pub docs_seen: usize,
    pub embeddings_written: usize,
    pub embeddings_skipped: usize,
    pub embeddings_failed: usize,
    pub vector_rows_indexed: usize,
}

#[derive(Debug, Clone)]
pub struct SemanticSetupProgress {
    pub label: String,
    pub completed: usize,
    pub total: usize,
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

#[derive(Debug, Clone)]
pub struct ImportProgress {
    pub label: String,
    pub completed: usize,
    pub total: usize,
}

struct CancellableToolRunner {
    cancel_requested: Arc<AtomicBool>,
}

impl CancellableToolRunner {
    fn canceled(&self, program: &str) -> Result<ToolOutput, ExternalToolError> {
        Err(ExternalToolError::Canceled {
            program: program.to_string(),
        })
    }
}

impl ToolRunner for CancellableToolRunner {
    fn run(
        &self,
        program: &str,
        args: &[String],
        working_dir: Option<&Path>,
    ) -> Result<ToolOutput, ExternalToolError> {
        if self.cancel_requested.load(Ordering::SeqCst) {
            return self.canceled(program);
        }

        let executable =
            resolve_tool_program(program).ok_or_else(|| ExternalToolError::NotFound {
                program: program.to_string(),
                override_env: fim_ingest::external_tool::override_env_name(program),
                searched: tool_search_summary(program),
            })?;
        let mut command = Command::new(&executable);
        command.args(args);
        command.stdout(Stdio::piped());
        command.stderr(Stdio::piped());
        if let Some(working_dir) = working_dir {
            command.current_dir(working_dir);
        }

        let mut child = command.spawn().map_err(|source| ExternalToolError::Start {
            program: program.to_string(),
            source,
        })?;
        let stdout = child
            .stdout
            .take()
            .ok_or_else(|| ExternalToolError::Start {
                program: program.to_string(),
                source: Error::other("missing stdout pipe"),
            })?;
        let stderr = child
            .stderr
            .take()
            .ok_or_else(|| ExternalToolError::Start {
                program: program.to_string(),
                source: Error::other("missing stderr pipe"),
            })?;

        let stdout_handle = thread::spawn(move || read_child_pipe(stdout));
        let stderr_handle = thread::spawn(move || read_child_pipe(stderr));

        let status = loop {
            if self.cancel_requested.load(Ordering::SeqCst) {
                let _ = child.kill();
                let _ = child.wait();
                let _ = join_child_reader(stdout_handle, program, "stdout");
                let _ = join_child_reader(stderr_handle, program, "stderr");
                return self.canceled(program);
            }

            match child
                .try_wait()
                .map_err(|source| ExternalToolError::Start {
                    program: program.to_string(),
                    source,
                })? {
                Some(status) => break status,
                None => thread::sleep(Duration::from_millis(100)),
            }
        };

        let stdout = join_child_reader(stdout_handle, program, "stdout")?;
        let stderr = join_child_reader(stderr_handle, program, "stderr")?;
        let status_code = status.code().unwrap_or(-1);

        if !status.success() {
            return Err(ExternalToolError::Failed {
                program: program.to_string(),
                status: status_code,
                args: sanitize_args(args),
                stderr_excerpt: stderr_excerpt(&stderr),
            });
        }

        Ok(ToolOutput {
            status: status_code,
            stdout,
            stderr,
        })
    }
}

fn read_child_pipe<R: Read>(mut reader: R) -> std::io::Result<String> {
    let mut bytes = Vec::new();
    reader.read_to_end(&mut bytes)?;
    Ok(String::from_utf8_lossy(&bytes).into_owned())
}

fn join_child_reader(
    handle: thread::JoinHandle<std::io::Result<String>>,
    program: &str,
    stream_name: &str,
) -> Result<String, ExternalToolError> {
    handle
        .join()
        .map_err(|_| ExternalToolError::Start {
            program: program.to_string(),
            source: Error::other(format!("{stream_name} reader panicked")),
        })?
        .map_err(|source| ExternalToolError::Start {
            program: program.to_string(),
            source,
        })
}

fn stderr_excerpt(stderr: &str) -> String {
    let excerpt = stderr.lines().take(12).collect::<Vec<_>>().join("\n");
    if excerpt.len() > 1_000 {
        format!("{}...", &excerpt[..1_000])
    } else {
        excerpt
    }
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
    pub context_before_ms: i64,
    pub context_after_ms: i64,
    pub evidence_limit: usize,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct LibraryAskResponse {
    pub answer: String,
    pub answer_sections: Vec<LibraryAnswerSection>,
    pub model_key: String,
    pub weak_evidence: bool,
    pub citations: Vec<LibraryAnswerCitation>,
    pub evidence: Vec<LibraryAnswerEvidence>,
    pub citation_summary: String,
    pub search_warnings: Vec<String>,
    pub degraded: bool,
    pub session_id: Option<String>,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct LibraryAnswerSection {
    pub text: String,
    pub evidence_ids: Vec<String>,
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
    pub context_start_ms: i64,
    pub open_url: Option<String>,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct LibraryAnswerEvidence {
    pub evidence_id: String,
    pub segment_id: i64,
    pub media_id: i64,
    pub title: String,
    pub timestamp: String,
    pub start_ms: i64,
    pub end_ms: i64,
    pub open_url: Option<String>,
    pub snippet: String,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct ChatTurn {
    pub role: String,
    pub content: String,
    pub created_at: String,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct ConversationSession {
    pub session_id: String,
    pub query: String,
    pub turns: Vec<ChatTurn>,
    pub cited_segment_ids: Vec<i64>,
    pub selected_segment_id: Option<i64>,
}

#[derive(Debug, Clone)]
#[allow(dead_code)]
pub struct LibraryAskFollowupRequest {
    pub session_id: String,
    pub question: String,
    pub selected_segment_id: Option<i64>,
    pub profile: Option<String>,
    pub offline: bool,
    pub allow_degraded: bool,
    pub use_local_llm: bool,
    pub context_before_ms: i64,
    pub context_after_ms: i64,
    pub evidence_limit: usize,
}

#[derive(Debug, Clone)]
pub struct SearchFeedbackRequest {
    pub query: String,
    pub segment_id: Option<i64>,
    pub media_id: Option<i64>,
    pub action: String,
    pub metadata_json: Option<String>,
}

#[cfg(feature = "semantic")]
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
    let log_dir = diagnostics::log_dir_for_data_dir(&data_dir);
    Database::open(&db_path)?;
    let (ytdlp_available, ytdlp_version) = tool_status("yt-dlp", &["--version"]);
    let (ffmpeg_available, ffmpeg_version) = tool_status("ffmpeg", &["-version"]);

    Ok(AppStatus {
        data_dir: data_dir.to_string_lossy().into_owned(),
        db_path: db_path.to_string_lossy().into_owned(),
        log_dir: log_dir.to_string_lossy().into_owned(),
        ytdlp_available,
        ytdlp_version,
        ffmpeg_available,
        ffmpeg_version,
    })
}

pub fn setup_dependency_tool(tool: &str) -> Result<AppStatus> {
    let tool = match tool {
        "ffmpeg" => "ffmpeg",
        "yt-dlp" => "yt-dlp",
        other => bail!("unsupported dependency tool {other}"),
    };
    let (available, _) = dependency_tool_status(tool);
    if !available {
        install_dependency_tool(tool)?;
    }
    app_status()
}

pub fn list_library() -> Result<LibraryResponse> {
    let database = open_database()?;
    Ok(LibraryResponse {
        media: database.list_media()?,
        collections: database.list_collections()?,
    })
}

pub fn desktop_settings() -> Result<DesktopSettings> {
    load_desktop_settings()
}

pub fn dismiss_semantic_setup_suggestion() -> Result<DesktopSettings> {
    let mut settings = load_desktop_settings()?;
    settings.semantic_setup_suggestion_dismissed = true;
    save_desktop_settings(&settings)?;
    Ok(settings)
}

pub fn semantic_auto_refresh_needed(status: &SemanticStatusResponse, media_count: usize) -> bool {
    status.compiled
        && media_count > 0
        && status.profile_count > 0
        && (status.retrieval_doc_count == 0
            || status.embedding_count < status.retrieval_doc_count
            || status.vector_index_count < status.retrieval_doc_count
            || status.index_stale == Some(true))
}

pub fn semantic_setup_suggestion_visible(
    status: &SemanticStatusResponse,
    settings: &DesktopSettings,
    semantic_busy: bool,
) -> bool {
    status.compiled
        && status.profile_count == 0
        && !settings.semantic_setup_suggestion_dismissed
        && !semantic_busy
}

pub fn speaker_diagnostics() -> Result<fim_core::SpeakerDiagnostics> {
    let database = open_database()?;
    database.speaker_diagnostics()
}

pub fn semantic_status() -> Result<SemanticStatusResponse> {
    #[cfg(feature = "semantic")]
    {
        let database = open_database()?;
        let profiles = database.list_semantic_profiles()?;
        let index_status = database.semantic_index_status(None)?;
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
            embedding_count: index_status.embedding_count,
            vector_index_count: index_status.vector_index_count,
            default_profile_exists: index_status.default_profile_exists,
            index_stale: index_status.stale,
            current_embedding_model_key: index_status.embedding_model_key,
            current_embedding_provider: index_status.embedding_provider,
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
            embedding_count: 0,
            vector_index_count: 0,
            default_profile_exists: false,
            index_stale: None,
            current_embedding_model_key: None,
            current_embedding_provider: None,
            profiles: Vec::new(),
        })
    }
}

#[cfg(feature = "semantic")]
#[allow(dead_code)]
pub fn setup_semantic_index() -> Result<SemanticSetupResponse> {
    setup_semantic_index_with_progress(&mut |_| {})
}

#[cfg(feature = "semantic")]
pub fn setup_semantic_index_with_progress(
    progress: &mut dyn FnMut(SemanticSetupProgress),
) -> Result<SemanticSetupResponse> {
    let _guard = semantic_setup_lock().lock().expect("semantic setup lock");
    emit_semantic_progress(progress, "Preparing semantic setup", 0, 0);
    let data_dir = resolve_data_dir()?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    emit_semantic_progress(progress, "Checking semantic model files", 0, 0);
    let model_dir = download_curated_semantic_model(&data_dir)?;
    emit_semantic_progress(progress, "Semantic model files are ready", 1, 1);
    let metadata_json = curated_semantic_metadata_json()?;
    let mut database = Database::open(&db_path(&data_dir))?;

    emit_semantic_progress(progress, "Registering semantic model", 0, 0);
    database.import_semantic_embedding_model(&fim_db::SemanticModelImportOptions {
        model_key: CURATED_SEMANTIC_MODEL_KEY.to_string(),
        provider: "fastembed-local".to_string(),
        dims: CURATED_SEMANTIC_MODEL_DIMS,
        distance_metric: "cosine".to_string(),
        model_path: model_dir.to_string_lossy().into_owned(),
        model_sha256: None,
        license: Some("Apache-2.0".to_string()),
        quantization: Some("quantized".to_string()),
        document_instruction: None,
        query_instruction: None,
        metadata_json: Some(metadata_json),
    })?;
    database.create_semantic_profile(&fim_db::SemanticProfileCreateOptions {
        profile_key: CURATED_SEMANTIC_PROFILE_KEY.to_string(),
        embedding_model_key: CURATED_SEMANTIC_MODEL_KEY.to_string(),
        embedding_provider: "fastembed-local".to_string(),
        dims: CURATED_SEMANTIC_MODEL_DIMS,
        distance_metric: "cosine".to_string(),
        reranker_model_key: None,
        vector_backend: "sqlite-vec".to_string(),
        retrieval_doc_version: fim_semantic::RETRIEVAL_DOC_VERSION.to_string(),
        document_instruction: None,
        query_instruction: None,
    })?;
    database.set_default_semantic_profile(CURATED_SEMANTIC_PROFILE_KEY)?;

    index_semantic_profile_with_progress(&mut database, CURATED_SEMANTIC_PROFILE_KEY, progress)
}

#[cfg(not(feature = "semantic"))]
pub fn setup_semantic_index() -> Result<SemanticSetupResponse> {
    bail!("semantic indexing is not compiled into this desktop build")
}

#[cfg(not(feature = "semantic"))]
pub fn setup_semantic_index_with_progress(
    _progress: &mut dyn FnMut(SemanticSetupProgress),
) -> Result<SemanticSetupResponse> {
    setup_semantic_index()
}

#[cfg(feature = "semantic")]
#[allow(dead_code)]
pub fn import_local_semantic_model(onnx_path: &str) -> Result<SemanticSetupResponse> {
    import_local_semantic_model_with_progress(onnx_path, &mut |_| {})
}

#[cfg(feature = "semantic")]
pub fn import_local_semantic_model_with_progress(
    onnx_path: &str,
    progress: &mut dyn FnMut(SemanticSetupProgress),
) -> Result<SemanticSetupResponse> {
    let _guard = semantic_setup_lock().lock().expect("semantic setup lock");
    emit_semantic_progress(progress, "Reading local semantic model", 0, 0);
    let model = infer_local_semantic_model(Path::new(onnx_path))?;
    let mut database = open_database()?;

    emit_semantic_progress(progress, "Registering local semantic model", 0, 0);
    database.import_semantic_embedding_model(&fim_db::SemanticModelImportOptions {
        model_key: model.model_key.clone(),
        provider: "fastembed-local".to_string(),
        dims: model.dims,
        distance_metric: "cosine".to_string(),
        model_path: model.model_root.to_string_lossy().into_owned(),
        model_sha256: None,
        license: None,
        quantization: None,
        document_instruction: None,
        query_instruction: None,
        metadata_json: Some(model.metadata_json),
    })?;
    database.create_semantic_profile(&fim_db::SemanticProfileCreateOptions {
        profile_key: model.profile_key.clone(),
        embedding_model_key: model.model_key.clone(),
        embedding_provider: "fastembed-local".to_string(),
        dims: model.dims,
        distance_metric: "cosine".to_string(),
        reranker_model_key: None,
        vector_backend: "sqlite-vec".to_string(),
        retrieval_doc_version: fim_semantic::RETRIEVAL_DOC_VERSION.to_string(),
        document_instruction: None,
        query_instruction: None,
    })?;
    database.set_default_semantic_profile(&model.profile_key)?;

    index_semantic_profile_with_progress(&mut database, &model.profile_key, progress)
}

#[cfg(not(feature = "semantic"))]
pub fn import_local_semantic_model(_onnx_path: &str) -> Result<SemanticSetupResponse> {
    bail!("semantic indexing is not compiled into this desktop build")
}

#[cfg(not(feature = "semantic"))]
pub fn import_local_semantic_model_with_progress(
    _onnx_path: &str,
    _progress: &mut dyn FnMut(SemanticSetupProgress),
) -> Result<SemanticSetupResponse> {
    import_local_semantic_model(_onnx_path)
}

#[cfg(feature = "semantic")]
#[allow(dead_code)]
pub fn refresh_semantic_index_if_configured() -> Result<Option<SemanticSetupResponse>> {
    refresh_semantic_index_if_configured_with_progress(&mut |_| {})
}

#[cfg(feature = "semantic")]
pub fn refresh_semantic_index_if_configured_with_progress(
    progress: &mut dyn FnMut(SemanticSetupProgress),
) -> Result<Option<SemanticSetupResponse>> {
    let _guard = semantic_setup_lock().lock().expect("semantic setup lock");
    emit_semantic_progress(progress, "Checking semantic profile", 0, 0);
    let mut database = open_database()?;
    let status = database.semantic_index_status(None)?;
    let Some(profile_key) = status.profile_key else {
        return Ok(None);
    };

    index_semantic_profile_with_progress(&mut database, &profile_key, progress).map(Some)
}

#[cfg(not(feature = "semantic"))]
pub fn refresh_semantic_index_if_configured() -> Result<Option<SemanticSetupResponse>> {
    Ok(None)
}

#[cfg(not(feature = "semantic"))]
pub fn refresh_semantic_index_if_configured_with_progress(
    _progress: &mut dyn FnMut(SemanticSetupProgress),
) -> Result<Option<SemanticSetupResponse>> {
    refresh_semantic_index_if_configured()
}

pub fn local_llm_status() -> Result<LocalLlmStatusResponse> {
    #[cfg(feature = "local-llm")]
    {
        let (manifest, manifest_diagnostic) = local_llm_training_manifest_for_status()?;
        let database = open_database()?;
        let current_fingerprint = manifest
            .as_ref()
            .and_then(|_| current_library_training_fingerprint(&database).ok());
        let current = manifest
            .as_ref()
            .and_then(|manifest| manifest.library_fingerprint_sha256.as_ref())
            .zip(current_fingerprint.as_ref())
            .map(|(manifest_sha, current_fingerprint)| manifest_sha == &current_fingerprint.sha256)
            .unwrap_or(false);
        let config = local_answer_runtime_config(manifest.as_ref());
        let mut status = local_ai_runtime_status(&config, true);
        status.trained = manifest.is_some();
        status.current = current;
        append_training_metadata_to_status(
            &mut status,
            manifest.as_ref(),
            current_fingerprint.as_ref(),
        );
        append_diagnostic(&mut status.diagnostic, manifest_diagnostic);
        Ok(status)
    }

    #[cfg(not(feature = "local-llm"))]
    {
        Ok(LocalLlmStatusResponse {
            compiled: false,
            trained: false,
            current: false,
            provider: "Evidence-only".to_string(),
            model_key: None,
            model_options: Vec::new(),
            running: false,
            model_installed: false,
            ready: true,
            summary: "fallback: evidence-only context".to_string(),
            diagnostic: Some(
                "local AI runtime not compiled; rebuild desktop with --features local-llm"
                    .to_string(),
            ),
        })
    }
}

pub fn set_local_llm_model(model: &str) -> Result<LocalLlmStatusResponse> {
    let model = model.trim();
    if model.is_empty() {
        bail!("local AI response model cannot be empty");
    }
    let mut settings = load_desktop_local_ai_settings()?;
    settings.ollama_model = Some(model.to_string());
    save_desktop_local_ai_settings(&settings)?;
    local_llm_status()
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
pub fn setup_local_ai() -> Result<LocalLlmStatusResponse> {
    let (manifest, manifest_diagnostic) = local_llm_training_manifest_for_status()?;
    let config = local_answer_runtime_config(manifest.as_ref());

    if config.backend != fim_semantic::LocalAnswerBackend::Ollama {
        let mut status = local_ai_runtime_status(&config, true);
        append_diagnostic(&mut status.diagnostic, manifest_diagnostic);
        return Ok(status);
    }

    let client = fim_semantic::OllamaClient::new(config.ollama_base_url.clone());
    if let Err(error) = client.try_start_serve() {
        let mut status = local_ai_runtime_status(&config, false);
        append_diagnostic(
            &mut status.diagnostic,
            Some(format!("Ollama setup failed: {error}")),
        );
        append_diagnostic(&mut status.diagnostic, manifest_diagnostic);
        return Ok(status);
    }

    match client.has_model(&config.ollama_model) {
        Ok(true) => {}
        Ok(false) => {
            if let Err(error) = client.pull_model_blocking(&config.ollama_model) {
                let mut status = local_ai_runtime_status(&config, false);
                status.running = true;
                status.summary = format!("needs model: {}", config.ollama_model);
                append_diagnostic(
                    &mut status.diagnostic,
                    Some(format!("Ollama model install failed: {error}")),
                );
                append_diagnostic(&mut status.diagnostic, manifest_diagnostic);
                return Ok(status);
            }
        }
        Err(error) => {
            let mut status = local_ai_runtime_status(&config, false);
            append_diagnostic(
                &mut status.diagnostic,
                Some(format!("Ollama setup failed: {error}")),
            );
            append_diagnostic(&mut status.diagnostic, manifest_diagnostic);
            return Ok(status);
        }
    }

    let mut status = local_ai_runtime_status(&config, false);
    if let Err(error) = client.warm_model(&config.ollama_model) {
        append_diagnostic(
            &mut status.diagnostic,
            Some(format!("Ollama warmup failed: {error}")),
        );
    }
    append_diagnostic(&mut status.diagnostic, manifest_diagnostic);
    Ok(status)
}

#[cfg(not(feature = "local-llm"))]
pub fn setup_local_ai() -> Result<LocalLlmStatusResponse> {
    local_llm_status()
}

#[cfg(feature = "local-llm")]
fn local_answer_runtime_config(
    manifest: Option<&fim_semantic::LocalLlmTrainingManifest>,
) -> fim_semantic::LocalAnswerRuntimeConfig {
    let mut config = fim_semantic::LocalAnswerRuntimeConfig::from_env(manifest);
    if config.backend == fim_semantic::LocalAnswerBackend::Ollama {
        if let Ok(settings) = load_desktop_local_ai_settings() {
            if let Some(model) = settings
                .ollama_model
                .map(|model| model.trim().to_string())
                .filter(|model| !model.is_empty())
            {
                config.ollama_model = model;
            }
        }
    }
    config
}

#[cfg(feature = "local-llm")]
fn local_ai_runtime_status(
    config: &fim_semantic::LocalAnswerRuntimeConfig,
    check_advanced_health: bool,
) -> LocalLlmStatusResponse {
    match config.backend {
        fim_semantic::LocalAnswerBackend::EvidenceOnly => LocalLlmStatusResponse {
            compiled: true,
            trained: false,
            current: false,
            provider: "Evidence-only".to_string(),
            model_key: None,
            model_options: Vec::new(),
            running: true,
            model_installed: true,
            ready: true,
            summary: "fallback: evidence-only context".to_string(),
            diagnostic: None,
        },
        fim_semantic::LocalAnswerBackend::Ollama => {
            let client = fim_semantic::OllamaClient::new(config.ollama_base_url.clone());
            match client.list_models() {
                Ok(models) => {
                    let model_installed = models
                        .iter()
                        .any(|model| model.eq_ignore_ascii_case(&config.ollama_model));
                    let model_options = local_ai_model_options(&config.ollama_model, &models);
                    LocalLlmStatusResponse {
                        compiled: true,
                        trained: false,
                        current: false,
                        provider: "Ollama".to_string(),
                        model_key: Some(config.ollama_model.clone()),
                        model_options,
                        running: true,
                        model_installed,
                        ready: model_installed,
                        summary: if model_installed {
                            format!("ready: Ollama · {}", config.ollama_model)
                        } else {
                            format!("needs model: {}", config.ollama_model)
                        },
                        diagnostic: None,
                    }
                }
                Err(error) => LocalLlmStatusResponse {
                    compiled: true,
                    trained: false,
                    current: false,
                    provider: "Ollama".to_string(),
                    model_key: Some(config.ollama_model.clone()),
                    model_options: local_ai_model_options(&config.ollama_model, &[]),
                    running: false,
                    model_installed: false,
                    ready: false,
                    summary: "needs setup: Ollama is not installed or not running".to_string(),
                    diagnostic: Some(error.to_string()),
                },
            }
        }
        fim_semantic::LocalAnswerBackend::OpenAiCompatible => {
            let mut diagnostic = None;
            let ready = config
                .advanced_endpoint
                .as_ref()
                .zip(config.advanced_model_key.as_ref())
                .map(|(endpoint, model)| {
                    if !check_advanced_health {
                        true
                    } else {
                        let provider =
                            fim_semantic::LocalHttpAnswerSynthesizerProvider::with_endpoint_kind(
                                model.clone(),
                                endpoint.clone(),
                                config.advanced_endpoint_kind,
                            );
                        match provider.health_check() {
                            Ok(()) => true,
                            Err(error) => {
                                diagnostic = Some(error.to_string());
                                false
                            }
                        }
                    }
                })
                .unwrap_or(false);
            LocalLlmStatusResponse {
                compiled: true,
                trained: false,
                current: false,
                provider: "OpenAI-compatible".to_string(),
                model_key: config.advanced_model_key.clone(),
                model_options: config
                    .advanced_model_key
                    .clone()
                    .map(|model| vec![model])
                    .unwrap_or_default(),
                running: ready,
                model_installed: ready,
                ready,
                summary: if ready {
                    "advanced: OpenAI-compatible local endpoint".to_string()
                } else {
                    "advanced: OpenAI-compatible local endpoint needs configuration".to_string()
                },
                diagnostic,
            }
        }
    }
}

#[cfg(feature = "local-llm")]
fn append_training_metadata_to_status(
    status: &mut LocalLlmStatusResponse,
    manifest: Option<&fim_semantic::LocalLlmTrainingManifest>,
    current_fingerprint: Option<&fim_semantic::LibraryTrainingFingerprint>,
) {
    if let Some(manifest) = manifest {
        let metadata = local_llm_training_metadata_summary(manifest, current_fingerprint);
        status.summary.push_str(" · ");
        status.summary.push_str(&metadata);
    }
}

#[cfg(feature = "local-llm")]
fn local_llm_training_metadata_summary(
    manifest: &fim_semantic::LocalLlmTrainingManifest,
    current_fingerprint: Option<&fim_semantic::LibraryTrainingFingerprint>,
) -> String {
    let examples = if manifest.training_examples > 0 {
        format!(" · {} examples", manifest.training_examples)
    } else {
        String::new()
    };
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
        "library tuning metadata: {} · dataset {}{}{}",
        manifest.model_key,
        short_sha256(&manifest.dataset_sha256),
        examples,
        freshness
    )
}

#[cfg(feature = "local-llm")]
fn local_llm_training_manifest_for_status() -> Result<(
    Option<fim_semantic::LocalLlmTrainingManifest>,
    Option<String>,
)> {
    use fim_semantic::LOCAL_LLM_TRAINING_MANIFEST_RELATIVE_PATH;

    let path = resolve_data_dir()?.join(LOCAL_LLM_TRAINING_MANIFEST_RELATIVE_PATH);
    if !path.is_file() {
        return Ok((None, None));
    }
    let text = match fs::read_to_string(&path) {
        Ok(text) => text,
        Err(error) => {
            return Ok((
                None,
                Some(format!(
                    "could not read local AI training metadata {}: {error}",
                    path.display()
                )),
            ));
        }
    };
    match serde_json::from_str(&text) {
        Ok(manifest) => Ok((Some(manifest), None)),
        Err(error) => Ok((
            None,
            Some(format!(
                "could not parse local AI training metadata {}: {error}",
                path.display()
            )),
        )),
    }
}

#[cfg(feature = "local-llm")]
fn append_diagnostic(target: &mut Option<String>, extra: Option<String>) {
    let Some(extra) = extra.filter(|value| !value.trim().is_empty()) else {
        return;
    };
    match target {
        Some(existing) if !existing.trim().is_empty() => {
            existing.push_str("; ");
            existing.push_str(&extra);
        }
        _ => *target = Some(extra),
    }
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

#[allow(dead_code)]
pub fn import_source(request: ImportRequest) -> Result<ImportResponse> {
    import_source_with_progress(request, &mut |_| {})
}

pub fn import_source_with_progress(
    request: ImportRequest,
    progress: &mut dyn FnMut(ImportProgress),
) -> Result<ImportResponse> {
    import_source_with_runner(request, &ExternalToolRunner, progress)
}

#[allow(dead_code)]
pub fn import_source_with_cancel(
    request: ImportRequest,
    cancel_requested: Arc<AtomicBool>,
) -> Result<ImportResponse> {
    let runner = CancellableToolRunner { cancel_requested };
    import_source_with_runner(request, &runner, &mut |_| {})
}

pub fn import_source_with_cancel_and_progress(
    request: ImportRequest,
    cancel_requested: Arc<AtomicBool>,
    progress: &mut dyn FnMut(ImportProgress),
) -> Result<ImportResponse> {
    let runner = CancellableToolRunner { cancel_requested };
    import_source_with_runner(request, &runner, progress)
}

pub fn is_import_canceled(error: &anyhow::Error) -> bool {
    error.chain().any(|cause| {
        cause
            .downcast_ref::<ExternalToolError>()
            .is_some_and(|error| matches!(error, ExternalToolError::Canceled { .. }))
    })
}

fn import_source_with_runner<R: ToolRunner>(
    request: ImportRequest,
    runner: &R,
    progress: &mut dyn FnMut(ImportProgress),
) -> Result<ImportResponse> {
    let data_dir = resolve_data_dir()?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    let mut database = Database::open(&db_path(&data_dir))?;
    let language = request.language.unwrap_or_else(|| "en".to_string());
    let refresh = request.refresh.unwrap_or(false);

    if is_supported_youtube_playlist_url(&request.input) {
        let mut youtube_progress = |update: YoutubePlaylistImportProgress| {
            progress(ImportProgress {
                label: update.label,
                completed: update.completed,
                total: update.total,
            });
        };
        return playlist_response(import_youtube_playlist_with_runner_and_progress(
            &mut database,
            &data_dir,
            runner,
            YoutubePlaylistImportOptions {
                url: request.input,
                language,
                refresh,
                limit: request.limit,
            },
            &mut youtube_progress,
        )?);
    }

    if is_supported_youtube_url(&request.input) {
        return media_response(import_youtube_video_with_runner(
            &mut database,
            &data_dir,
            runner,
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
        let summary = import_local_media_with_runner(
            &mut database,
            &data_dir,
            runner,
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

#[cfg(feature = "semantic")]
pub fn ask_library(request: LibraryAskRequest) -> Result<LibraryAskResponse> {
    let database = open_database()?;
    let db_request = fim_db::LibraryAskRequest {
        question: request.question,
        profile: request.profile,
        media_id: request.media_id.map(MediaId),
        collection_id: request.collection_id,
        limit: request.limit,
        offline: request.offline,
        allow_degraded: request.allow_degraded,
        use_local_llm: request.use_local_llm,
        context_before_ms: request.context_before_ms,
        context_after_ms: request.context_after_ms,
        evidence_limit: request.evidence_limit,
    };
    let original_question = db_request.question.clone();
    let (mut provider, model_key, provider_warnings) =
        answer_provider_for_library(db_request.use_local_llm);
    let mut response =
        database.ask_library_with_provider(db_request, provider.as_mut(), model_key)?;
    for warning in provider_warnings {
        if !response.search_warnings.contains(&warning) {
            response.search_warnings.push(warning);
        }
    }
    let mut response = library_response_from_db(response);
    let session_id = remember_conversation_session(&original_question, &response);
    response.session_id = Some(session_id);
    Ok(response)
}

#[cfg(not(feature = "semantic"))]
pub fn ask_library(_request: LibraryAskRequest) -> Result<LibraryAskResponse> {
    bail!("library ask support not compiled; rebuild desktop with `--features semantic`")
}

#[cfg(feature = "semantic")]
fn answer_provider_for_library(use_local_llm: bool) -> AnswerProviderSelection {
    if !use_local_llm {
        return evidence_only_answer_provider(Vec::new());
    }

    #[cfg(feature = "local-llm")]
    match local_llm_answer_provider() {
        Ok(provider) => provider,
        Err(error) => evidence_only_answer_provider(vec![error.friendly_warning()]),
    }

    #[cfg(not(feature = "local-llm"))]
    evidence_only_answer_provider(vec![
        "local AI runtime not compiled; used evidence-only context".to_string(),
    ])
}

#[cfg(feature = "semantic")]
fn evidence_only_answer_provider(warnings: Vec<String>) -> AnswerProviderSelection {
    (
        Box::new(fim_semantic::EvidenceOnlyAnswerSynthesizerProvider::default()),
        "Evidence-only context".to_string(),
        warnings,
    )
}

#[cfg(feature = "semantic")]
fn library_response_from_db(response: fim_db::LibraryAskResponse) -> LibraryAskResponse {
    let answer_sections = response
        .answer_sections
        .into_iter()
        .map(|section| LibraryAnswerSection {
            text: section.text,
            evidence_ids: section.evidence_ids,
        })
        .collect::<Vec<_>>();
    let citations = response
        .citations
        .into_iter()
        .map(|citation| LibraryAnswerCitation {
            evidence_id: citation.evidence_id,
            segment_id: citation.segment_id.0,
            media_id: citation.media_id.0,
            title: citation.title,
            timestamp: citation.timestamp,
            start_ms: citation.start_ms,
            end_ms: citation.end_ms,
            context_start_ms: citation.context_start_ms,
            open_url: citation.open_url,
        })
        .collect::<Vec<_>>();
    let evidence = response
        .evidence
        .into_iter()
        .map(|evidence| LibraryAnswerEvidence {
            evidence_id: evidence.evidence_id,
            segment_id: evidence.segment_id.0,
            media_id: evidence.media_id.0,
            title: evidence.title,
            timestamp: evidence.timestamp,
            start_ms: evidence.start_ms,
            end_ms: evidence.end_ms,
            open_url: evidence.open_url,
            snippet: evidence.snippet,
        })
        .collect();

    LibraryAskResponse {
        answer: response.answer,
        answer_sections,
        model_key: response.model_key,
        weak_evidence: response.weak_evidence,
        citations,
        evidence,
        citation_summary: response.citation_summary,
        search_warnings: response.search_warnings,
        degraded: response.degraded,
        session_id: None,
    }
}

#[cfg(feature = "semantic")]
#[allow(dead_code)]
pub fn ask_library_followup(request: LibraryAskFollowupRequest) -> Result<LibraryAskResponse> {
    if request.question.trim().is_empty() {
        bail!("follow-up question cannot be empty");
    }
    let contextual_segment_id = {
        let sessions = conversation_sessions().lock().unwrap();
        let session = sessions
            .get(&request.session_id)
            .with_context(|| format!("unknown conversation session {}", request.session_id))?;
        request
            .selected_segment_id
            .or(session.selected_segment_id)
            .or_else(|| session.cited_segment_ids.last().copied())
    };

    let lower_question = request.question.to_ascii_lowercase();
    if references_prior_context(&lower_question) {
        if let Some(segment_id) = contextual_segment_id {
            use fim_semantic::AnswerSynthesizerProvider;

            let database = open_database()?;
            let evidence = database.answer_evidence_for_segment_context(
                SegmentId(segment_id),
                request.context_before_ms,
                request.context_after_ms,
            )?;
            let input = fim_semantic::AnswerSynthesisInput {
                question: request.question.clone(),
                evidence: vec![evidence],
            };
            let mut provider = fim_semantic::EvidenceOnlyAnswerSynthesizerProvider::default();
            let output = provider.synthesize(&input)?;
            let db_response = fim_db::LibraryAskResponse {
                answer: output.answer,
                answer_sections: output.answer_sections,
                model_key: "Evidence-only context".to_string(),
                weak_evidence: output.weak_evidence,
                citations: output
                    .citations
                    .iter()
                    .map(|citation| fim_db::LibraryAskCitation {
                        evidence_id: citation.evidence_id.clone(),
                        segment_id: citation.segment_id,
                        media_id: citation.media_id,
                        title: citation.title.clone(),
                        timestamp: citation.timestamp.clone(),
                        start_ms: citation.start_ms,
                        end_ms: citation.end_ms,
                        context_start_ms: citation.context_start_ms,
                        open_url: citation.open_url.clone(),
                    })
                    .collect(),
                evidence: output.evidence,
                citation_summary: String::new(),
                search_warnings: Vec::new(),
                degraded: false,
            };
            let mut response = library_response_from_db(db_response);
            update_conversation_session(
                &request.session_id,
                &request.question,
                &response,
                request.selected_segment_id.or(Some(segment_id)),
            );
            response.session_id = Some(request.session_id);
            return Ok(response);
        }
    }

    let mut response = ask_library(LibraryAskRequest {
        question: request.question.clone(),
        profile: request.profile,
        offline: request.offline,
        media_id: None,
        collection_id: None,
        limit: request.evidence_limit.max(1),
        allow_degraded: request.allow_degraded,
        use_local_llm: request.use_local_llm,
        context_before_ms: request.context_before_ms,
        context_after_ms: request.context_after_ms,
        evidence_limit: request.evidence_limit,
    })?;
    update_conversation_session(
        &request.session_id,
        &request.question,
        &response,
        request.selected_segment_id,
    );
    response.session_id = Some(request.session_id);
    Ok(response)
}

#[cfg(not(feature = "semantic"))]
#[allow(dead_code)]
pub fn ask_library_followup(_request: LibraryAskFollowupRequest) -> Result<LibraryAskResponse> {
    bail!("library ask support not compiled; rebuild desktop with `--features semantic`")
}

#[cfg(feature = "semantic")]
#[allow(dead_code)]
pub fn get_segment_context_for_followup(
    segment_id: i64,
    before_ms: i64,
    after_ms: i64,
) -> Result<String> {
    let database = open_database()?;
    database.segment_context_snippet(SegmentId(segment_id), before_ms, after_ms)
}

#[cfg(not(feature = "semantic"))]
#[allow(dead_code)]
pub fn get_segment_context_for_followup(
    _segment_id: i64,
    _before_ms: i64,
    _after_ms: i64,
) -> Result<String> {
    bail!("library ask support not compiled; rebuild desktop with `--features semantic`")
}

#[cfg(feature = "semantic")]
fn remember_conversation_session(question: &str, response: &LibraryAskResponse) -> String {
    let session_id = format!("session-{}", now_millis());
    let session = ConversationSession {
        session_id: session_id.clone(),
        query: question.to_string(),
        turns: vec![
            ChatTurn {
                role: "user".to_string(),
                content: question.to_string(),
                created_at: now_timestamp(),
            },
            ChatTurn {
                role: "assistant".to_string(),
                content: response.answer.clone(),
                created_at: now_timestamp(),
            },
        ],
        cited_segment_ids: response
            .citations
            .iter()
            .map(|citation| citation.segment_id)
            .collect(),
        selected_segment_id: None,
    };
    conversation_sessions()
        .lock()
        .unwrap()
        .insert(session_id.clone(), session);
    session_id
}

#[cfg(feature = "semantic")]
#[allow(dead_code)]
fn update_conversation_session(
    session_id: &str,
    question: &str,
    response: &LibraryAskResponse,
    selected_segment_id: Option<i64>,
) {
    let mut sessions = conversation_sessions().lock().unwrap();
    let session = sessions
        .entry(session_id.to_string())
        .or_insert_with(|| ConversationSession {
            session_id: session_id.to_string(),
            query: question.to_string(),
            turns: Vec::new(),
            cited_segment_ids: Vec::new(),
            selected_segment_id: None,
        });
    session.turns.push(ChatTurn {
        role: "user".to_string(),
        content: question.to_string(),
        created_at: now_timestamp(),
    });
    session.turns.push(ChatTurn {
        role: "assistant".to_string(),
        content: response.answer.clone(),
        created_at: now_timestamp(),
    });
    for citation in &response.citations {
        if !session.cited_segment_ids.contains(&citation.segment_id) {
            session.cited_segment_ids.push(citation.segment_id);
        }
    }
    if let Some(segment_id) = selected_segment_id {
        session.selected_segment_id = Some(segment_id);
    }
}

#[cfg(feature = "semantic")]
fn conversation_sessions() -> &'static Mutex<HashMap<String, ConversationSession>> {
    static SESSIONS: OnceLock<Mutex<HashMap<String, ConversationSession>>> = OnceLock::new();
    SESSIONS.get_or_init(|| Mutex::new(HashMap::new()))
}

#[cfg(feature = "semantic")]
#[allow(dead_code)]
fn references_prior_context(question: &str) -> bool {
    question.contains("before that")
        || question.contains("right before")
        || question.contains("after that")
        || question.contains("right after")
        || question.contains("previous")
}

#[cfg(feature = "semantic")]
fn now_millis() -> u128 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|duration| duration.as_millis())
        .unwrap_or_default()
}

#[cfg(feature = "semantic")]
fn now_timestamp() -> String {
    now_millis().to_string()
}

#[cfg(feature = "local-llm")]
fn local_llm_answer_provider() -> std::result::Result<AnswerProviderSelection, LocalAiProviderError>
{
    let manifest = trusted_local_llm_training_manifest();
    let config = local_answer_runtime_config(manifest.as_ref());

    match config.backend {
        fim_semantic::LocalAnswerBackend::EvidenceOnly => {
            Ok(evidence_only_answer_provider(Vec::new()))
        }
        fim_semantic::LocalAnswerBackend::Ollama => {
            let client = fim_semantic::OllamaClient::new(config.ollama_base_url.clone());
            match client.has_model(&config.ollama_model) {
                Ok(true) => {
                    let provider = fim_semantic::OllamaAnswerSynthesizerProvider::new(
                        config.ollama_model.clone(),
                        config.ollama_base_url,
                    );
                    Ok((
                        Box::new(provider),
                        format!("Ollama · {}", config.ollama_model),
                        Vec::new(),
                    ))
                }
                Ok(false) => Err(LocalAiProviderError::OllamaModelMissing {
                    model: config.ollama_model,
                }),
                Err(error) => Err(LocalAiProviderError::OllamaUnavailable {
                    detail: error.to_string(),
                }),
            }
        }
        fim_semantic::LocalAnswerBackend::OpenAiCompatible => {
            let endpoint = config
                .advanced_endpoint
                .clone()
                .ok_or(LocalAiProviderError::AdvancedEndpointUnconfigured)?;
            let model_key = config
                .advanced_model_key
                .clone()
                .unwrap_or_else(|| "local-chat".to_string());
            let provider = fim_semantic::LocalHttpAnswerSynthesizerProvider::with_endpoint_kind(
                model_key.clone(),
                endpoint,
                config.advanced_endpoint_kind,
            )
            .with_adapter_path(config.advanced_adapter_path.clone());
            provider.health_check().map_err(|error| {
                LocalAiProviderError::AdvancedEndpointUnavailable {
                    detail: error.to_string(),
                }
            })?;
            Ok((
                Box::new(provider),
                "OpenAI-compatible local endpoint".to_string(),
                Vec::new(),
            ))
        }
    }
}

#[cfg(feature = "local-llm")]
#[derive(Debug, Clone)]
enum LocalAiProviderError {
    OllamaUnavailable { detail: String },
    OllamaModelMissing { model: String },
    AdvancedEndpointUnconfigured,
    AdvancedEndpointUnavailable { detail: String },
}

#[cfg(feature = "local-llm")]
impl LocalAiProviderError {
    fn friendly_warning(&self) -> String {
        match self {
            Self::OllamaUnavailable { .. } => {
                "Ollama is not installed or not running; used evidence-only context".to_string()
            }
            Self::OllamaModelMissing { model } => {
                format!("Ollama model {model} is not installed; used evidence-only context")
            }
            Self::AdvancedEndpointUnconfigured => {
                "advanced local AI endpoint is not configured; used evidence-only context"
                    .to_string()
            }
            Self::AdvancedEndpointUnavailable { .. } => {
                "advanced local AI endpoint is unavailable; used evidence-only context".to_string()
            }
        }
    }

    fn diagnostic(&self) -> String {
        match self {
            Self::OllamaUnavailable { detail } => {
                format!("Ollama is not reachable ({detail}); used evidence-only context")
            }
            Self::OllamaModelMissing { model } => {
                format!("Ollama model {model} is not installed; used evidence-only context")
            }
            Self::AdvancedEndpointUnconfigured => {
                "advanced local AI endpoint is not configured; used evidence-only context"
                    .to_string()
            }
            Self::AdvancedEndpointUnavailable { detail } => {
                format!("advanced local AI endpoint is unavailable ({detail}); used evidence-only context")
            }
        }
    }

    fn fallback_model_label(&self) -> &'static str {
        match self {
            Self::OllamaUnavailable { .. } => "Ollama unavailable",
            Self::OllamaModelMissing { .. } => "Ollama needs model",
            Self::AdvancedEndpointUnconfigured | Self::AdvancedEndpointUnavailable { .. } => {
                "Advanced local AI unavailable"
            }
        }
    }
}

#[cfg(feature = "local-llm")]
fn trusted_local_llm_training_manifest() -> Option<fim_semantic::LocalLlmTrainingManifest> {
    std::env::var("FINDINMEDIA_TRUST_LOCAL_LLM_MANIFEST_ENDPOINT")
        .ok()
        .filter(|value| value.trim() == "1")
        .and_then(|_| {
            local_llm_training_manifest_for_status()
                .ok()
                .and_then(|(manifest, _)| manifest)
        })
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
            context_start_ms: request.start_ms,
            open_url: None,
            source_url: None,
            collection_titles: Vec::new(),
            snippet,
        }],
    };

    clip_context_response_from_provider_result(&input, local_llm_answer_provider())
}

#[cfg(feature = "local-llm")]
fn clip_context_response_from_provider_result(
    input: &fim_semantic::AnswerSynthesisInput,
    provider_result: std::result::Result<AnswerProviderSelection, LocalAiProviderError>,
) -> Result<ClipContextResponse> {
    match provider_result {
        Ok((mut provider, model_key, provider_warnings)) => {
            let output = match provider.synthesize(input) {
                Ok(output) => output,
                Err(error) => {
                    let diagnostic = Some(format!(
                        "local AI answer generation failed ({error}); used evidence-only context"
                    ));
                    return evidence_only_clip_context_response(
                        input,
                        "Evidence-only context",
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
        Err(error) => evidence_only_clip_context_response(
            input,
            error.fallback_model_label(),
            Some(error.diagnostic()),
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

#[cfg(not(feature = "local-llm"))]
#[allow(dead_code)]
pub fn synthesize_clip_context(request: ClipContextRequest) -> Result<ClipContextResponse> {
    Ok(ClipContextResponse {
        answer: format!(
            "The strongest retrieved evidence is in {} at {}. See segment {}.",
            request.title, request.timestamp, request.segment_id
        ),
        model_key: "Evidence-only context".to_string(),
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

pub fn reveal_path(target: &str) -> Result<()> {
    let path = PathBuf::from(target);
    if path.as_os_str().is_empty() {
        bail!("path is empty");
    }
    let reveal_path = if path.exists() {
        path
    } else {
        path.parent()
            .filter(|parent| !parent.as_os_str().is_empty())
            .map(Path::to_path_buf)
            .with_context(|| format!("could not resolve parent for {}", path.display()))?
    };
    reveal_platform_path(&reveal_path)
}

pub fn open_external_url(url: &str) -> Result<()> {
    if !url.starts_with("https://") && !url.starts_with("http://") {
        bail!("unsupported external URL {url}");
    }
    open_platform_target(url)
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone)]
struct LocalSemanticModelImport {
    model_root: PathBuf,
    model_key: String,
    profile_key: String,
    dims: i64,
    metadata_json: String,
}

#[cfg(feature = "semantic")]
fn semantic_setup_lock() -> &'static Mutex<()> {
    static LOCK: OnceLock<Mutex<()>> = OnceLock::new();
    LOCK.get_or_init(|| Mutex::new(()))
}

#[cfg(feature = "semantic")]
fn download_curated_semantic_model(data_dir: &Path) -> Result<PathBuf> {
    let final_dir = semantic_model_store_dir(data_dir).join(CURATED_SEMANTIC_MODEL_DIR);
    if semantic_model_files_complete(&final_dir) {
        return Ok(final_dir);
    }

    let parent = final_dir
        .parent()
        .context("semantic model directory must have a parent")?;
    fs::create_dir_all(parent)
        .with_context(|| format!("creating semantic model directory {}", parent.display()))?;
    let staging_dir = parent.join(format!(".{CURATED_SEMANTIC_MODEL_DIR}.download"));
    if staging_dir.exists() {
        fs::remove_dir_all(&staging_dir)
            .with_context(|| format!("removing stale download {}", staging_dir.display()))?;
    }
    fs::create_dir_all(&staging_dir)
        .with_context(|| format!("creating staging directory {}", staging_dir.display()))?;

    for file in SEMANTIC_MODEL_FILES {
        let url = format!(
            "https://huggingface.co/{}/resolve/{}/{}",
            CURATED_SEMANTIC_MODEL_REPO, CURATED_SEMANTIC_MODEL_REVISION, file
        );
        let destination = staging_dir.join(file);
        download_file_to_path(&url, &destination)
            .with_context(|| format!("downloading semantic model file {file}"))?;
    }

    if final_dir.exists() {
        fs::remove_dir_all(&final_dir)
            .with_context(|| format!("removing incomplete model {}", final_dir.display()))?;
    }
    fs::rename(&staging_dir, &final_dir).with_context(|| {
        format!(
            "moving staged semantic model {} to {}",
            staging_dir.display(),
            final_dir.display()
        )
    })?;
    Ok(final_dir)
}

#[cfg(feature = "semantic")]
fn semantic_model_store_dir(data_dir: &Path) -> PathBuf {
    data_dir.join("models").join("semantic")
}

#[cfg(feature = "semantic")]
fn semantic_model_files_complete(model_dir: &Path) -> bool {
    SEMANTIC_MODEL_FILES
        .iter()
        .all(|file| model_dir.join(file).is_file())
}

#[cfg(feature = "semantic")]
fn download_file_to_path(url: &str, destination: &Path) -> Result<()> {
    if let Some(parent) = destination.parent() {
        fs::create_dir_all(parent)
            .with_context(|| format!("creating download directory {}", parent.display()))?;
    }
    let mut response = ureq::get(url)
        .call()
        .with_context(|| format!("requesting {url}"))?;
    let mut reader = response.body_mut().as_reader();
    let mut file = fs::File::create(destination)
        .with_context(|| format!("creating {}", destination.display()))?;
    io::copy(&mut reader, &mut file)
        .with_context(|| format!("writing {}", destination.display()))?;
    Ok(())
}

#[cfg(feature = "semantic")]
fn curated_semantic_metadata_json() -> Result<String> {
    serde_json::to_string(&serde_json::json!({
        "onnx_file": CURATED_SEMANTIC_ONNX_FILE,
        "tokenizer_root": ".",
        "source": {
            "kind": "huggingface",
            "repo": CURATED_SEMANTIC_MODEL_REPO,
            "revision": CURATED_SEMANTIC_MODEL_REVISION,
            "license": "Apache-2.0",
            "dimensions": CURATED_SEMANTIC_MODEL_DIMS
        }
    }))
    .context("serializing curated semantic model metadata")
}

#[cfg(feature = "semantic")]
fn infer_local_semantic_model(onnx_path: &Path) -> Result<LocalSemanticModelImport> {
    if onnx_path.as_os_str().is_empty() {
        bail!("ONNX model path is empty");
    }
    let canonical_onnx = onnx_path
        .canonicalize()
        .with_context(|| format!("canonicalizing ONNX model {}", onnx_path.display()))?;
    if !canonical_onnx.is_file() {
        bail!(
            "ONNX model path is not a file: {}",
            canonical_onnx.display()
        );
    }
    if canonical_onnx
        .extension()
        .and_then(|extension| extension.to_str())
        .is_some_and(|extension| !extension.eq_ignore_ascii_case("onnx"))
    {
        bail!("selected model file must use the .onnx extension");
    }

    let model_root = infer_local_semantic_model_root(&canonical_onnx)?;
    let config_path = model_root.join("config.json");
    let config = read_json_file(&config_path)?;
    let dims = config_embedding_dims(&config).with_context(|| {
        format!(
            "reading embedding dimensions from {}",
            config_path.display()
        )
    })?;
    let relative_onnx = safe_relative_path_string(
        canonical_onnx.strip_prefix(&model_root).with_context(|| {
            format!(
                "selected ONNX file {} is not inside inferred model root {}",
                canonical_onnx.display(),
                model_root.display()
            )
        })?,
    )?;
    let name_hint = config
        .get("_name_or_path")
        .and_then(|value| value.as_str())
        .or_else(|| model_root.file_name().and_then(|value| value.to_str()))
        .or_else(|| canonical_onnx.file_stem().and_then(|value| value.to_str()))
        .unwrap_or("local-onnx-model");
    let slug = slugify_semantic_key(name_hint);
    let model_key = format!("local-{slug}-{dims}d");
    let profile_key = model_key.clone();
    let metadata_json = serde_json::to_string(&serde_json::json!({
        "onnx_file": relative_onnx,
        "tokenizer_root": ".",
        "source": {
            "kind": "local",
            "onnx_path": canonical_onnx.to_string_lossy(),
            "dimensions": dims
        }
    }))
    .context("serializing local semantic model metadata")?;

    Ok(LocalSemanticModelImport {
        model_root,
        model_key,
        profile_key,
        dims,
        metadata_json,
    })
}

#[cfg(feature = "semantic")]
fn infer_local_semantic_model_root(canonical_onnx: &Path) -> Result<PathBuf> {
    let mut candidates = Vec::new();
    if let Some(parent) = canonical_onnx.parent() {
        candidates.push(parent.to_path_buf());
        if parent.file_name().is_some_and(|name| name == "onnx") {
            if let Some(grandparent) = parent.parent() {
                candidates.push(grandparent.to_path_buf());
            }
        }
        if let Some(grandparent) = parent.parent() {
            candidates.push(grandparent.to_path_buf());
        }
    }
    candidates.dedup();

    candidates
        .into_iter()
        .find(|candidate| semantic_model_root_has_tokenizer(candidate))
        .with_context(|| {
            format!(
                "could not infer model root near {}; expected config.json and tokenizer files",
                canonical_onnx.display()
            )
        })
}

#[cfg(feature = "semantic")]
fn semantic_model_root_has_tokenizer(candidate: &Path) -> bool {
    [
        "config.json",
        "tokenizer.json",
        "special_tokens_map.json",
        "tokenizer_config.json",
    ]
    .iter()
    .all(|file| candidate.join(file).is_file())
}

#[cfg(feature = "semantic")]
fn read_json_file(path: &Path) -> Result<serde_json::Value> {
    let text = fs::read_to_string(path).with_context(|| format!("reading {}", path.display()))?;
    serde_json::from_str(&text).with_context(|| format!("parsing {}", path.display()))
}

#[cfg(feature = "semantic")]
fn config_embedding_dims(config: &serde_json::Value) -> Result<i64> {
    for key in [
        "hidden_size",
        "sentence_embedding_dimension",
        "embedding_size",
        "dim",
    ] {
        if let Some(value) = config.get(key).and_then(|value| value.as_i64()) {
            if value > 0 {
                return Ok(value);
            }
        }
    }
    bail!("config.json does not expose a positive embedding dimension")
}

#[cfg(feature = "semantic")]
fn safe_relative_path_string(path: &Path) -> Result<String> {
    let mut parts = Vec::new();
    for component in path.components() {
        match component {
            std::path::Component::Normal(value) => {
                let value = value
                    .to_str()
                    .context("semantic model paths must be valid UTF-8")?;
                parts.push(value.to_string());
            }
            _ => bail!("semantic model path must be a safe relative path"),
        }
    }
    if parts.is_empty() {
        bail!("semantic model path must not be empty");
    }
    Ok(parts.join("/"))
}

#[cfg(feature = "semantic")]
fn slugify_semantic_key(value: &str) -> String {
    let mut slug = String::new();
    let mut last_dash = false;
    for ch in value.chars().flat_map(char::to_lowercase) {
        let push_dash = !(ch.is_ascii_alphanumeric());
        if push_dash {
            if !slug.is_empty() && !last_dash {
                slug.push('-');
                last_dash = true;
            }
        } else {
            slug.push(ch);
            last_dash = false;
        }
    }
    while slug.ends_with('-') {
        slug.pop();
    }
    if slug.is_empty() {
        "onnx-model".to_string()
    } else {
        slug.chars().take(72).collect()
    }
}

#[cfg(feature = "semantic")]
fn index_semantic_profile_with_progress(
    database: &mut Database,
    profile_key: &str,
    progress: &mut dyn FnMut(SemanticSetupProgress),
) -> Result<SemanticSetupResponse> {
    emit_semantic_progress(progress, "Building retrieval docs", 0, 0);
    let docs = database.build_retrieval_docs(profile_key, None)?;
    emit_semantic_progress(
        progress,
        format!("Built {} retrieval docs", docs.segments_seen),
        docs.segments_seen,
        docs.segments_seen,
    );
    let profile = database
        .list_semantic_profiles()?
        .into_iter()
        .find(|profile| profile.profile_key == profile_key)
        .with_context(|| format!("loading semantic profile {profile_key:?}"))?;

    let embeddings = match profile.embedding_provider.as_str() {
        "fake-local" => {
            let mut provider = fim_semantic::FakeEmbeddingProvider::new(
                profile.embedding_model_key.clone(),
                profile
                    .dims
                    .try_into()
                    .context("invalid embedding dimensions")?,
            );
            emit_semantic_progress(progress, "Preparing embeddings", 0, 0);
            database.write_semantic_embeddings_with_progress(
                profile_key,
                None,
                &mut provider,
                &mut |embedding_progress| {
                    emit_embedding_progress(progress, &embedding_progress);
                },
            )?
        }
        "fastembed-local" => {
            let model = database
                .list_semantic_embedding_models()?
                .into_iter()
                .find(|model| model.model_key == profile.embedding_model_key)
                .with_context(|| {
                    format!(
                        "loading semantic embedding model {}",
                        profile.embedding_model_key
                    )
                })?;
            let model_path = model.model_path.clone().with_context(|| {
                format!(
                    "embedding model {} does not have a local model_path",
                    model.model_key
                )
            })?;
            let layout =
                fim_semantic::FastEmbedModelLayout::from_metadata_json(&model.metadata_json)?;
            emit_semantic_progress(progress, "Loading semantic embedding model", 0, 0);
            let mut provider =
                fim_semantic::FastEmbedEmbeddingProvider::from_model_dir_with_layout_and_progress(
                    profile.embedding_model_key.clone(),
                    model_path,
                    profile
                        .dims
                        .try_into()
                        .context("invalid embedding dimensions")?,
                    fim_semantic::DistanceMetric::parse(&profile.distance_metric)?,
                    &layout,
                    &mut |load_progress| {
                        emit_semantic_progress(
                            progress,
                            load_progress.label,
                            load_progress.completed,
                            load_progress.total,
                        );
                    },
                )?;
            emit_semantic_progress(progress, "Preparing embeddings", 0, 0);
            database.write_semantic_embeddings_with_progress(
                profile_key,
                None,
                &mut provider,
                &mut |embedding_progress| {
                    emit_embedding_progress(progress, &embedding_progress);
                },
            )?
        }
        other => bail!("provider {other} is not available for desktop semantic indexing"),
    };
    emit_semantic_progress(progress, "Building vector index", 0, 0);
    let vectors = database.rebuild_semantic_vector_index_with_progress(
        profile_key,
        &mut |vector_progress| {
            emit_vector_progress(progress, &vector_progress);
        },
    )?;
    emit_semantic_progress(
        progress,
        format!("Indexed {} vector rows", vectors.vector_rows_indexed),
        vectors.vector_rows_indexed,
        vectors.vector_rows_indexed,
    );

    Ok(SemanticSetupResponse {
        profile_key: profile.profile_key,
        model_key: profile.embedding_model_key,
        docs_seen: docs.segments_seen,
        embeddings_written: embeddings.embeddings_written,
        embeddings_skipped: embeddings.embeddings_skipped,
        embeddings_failed: embeddings.embeddings_failed,
        vector_rows_indexed: vectors.vector_rows_indexed,
    })
}

#[cfg(feature = "semantic")]
fn emit_embedding_progress(
    progress: &mut dyn FnMut(SemanticSetupProgress),
    embedding_progress: &fim_db::SemanticEmbeddingIndexProgress,
) {
    let detail = if embedding_progress.docs_seen == 0 {
        "No retrieval docs need embedding".to_string()
    } else {
        format!(
            "Embedding docs {}/{} · {} written, {} skipped, {} failed",
            embedding_progress.docs_processed,
            embedding_progress.docs_seen,
            embedding_progress.embeddings_written,
            embedding_progress.embeddings_skipped,
            embedding_progress.embeddings_failed
        )
    };
    emit_semantic_progress(
        progress,
        detail,
        embedding_progress.docs_processed,
        embedding_progress.docs_seen,
    );
}

#[cfg(feature = "semantic")]
fn emit_vector_progress(
    progress: &mut dyn FnMut(SemanticSetupProgress),
    vector_progress: &fim_db::SemanticVectorIndexProgress,
) {
    let detail = if vector_progress.embeddings_seen == 0 {
        "No semantic vectors need indexing".to_string()
    } else {
        format!(
            "Indexing vectors {}/{} · {} indexed, {} skipped",
            vector_progress.embeddings_processed,
            vector_progress.embeddings_seen,
            vector_progress.vector_rows_indexed,
            vector_progress.vector_rows_skipped
        )
    };
    emit_semantic_progress(
        progress,
        detail,
        vector_progress.embeddings_processed,
        vector_progress.embeddings_seen,
    );
}

#[cfg(feature = "semantic")]
fn emit_semantic_progress(
    progress: &mut dyn FnMut(SemanticSetupProgress),
    label: impl Into<String>,
    completed: usize,
    total: usize,
) {
    progress(SemanticSetupProgress {
        label: label.into(),
        completed,
        total,
    });
}

fn open_database() -> Result<Database> {
    let data_dir = resolve_data_dir()?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    Database::open(&db_path(&data_dir))
}

fn load_desktop_settings() -> Result<DesktopSettings> {
    let path = desktop_settings_path()?;
    if !path.is_file() {
        return Ok(DesktopSettings::default());
    }
    let text = fs::read_to_string(&path)
        .with_context(|| format!("reading desktop settings {}", path.display()))?;
    serde_json::from_str(&text)
        .with_context(|| format!("parsing desktop settings {}", path.display()))
}

fn save_desktop_settings(settings: &DesktopSettings) -> Result<()> {
    let path = desktop_settings_path()?;
    if let Some(parent) = path.parent() {
        fs::create_dir_all(parent)
            .with_context(|| format!("creating desktop settings directory {}", parent.display()))?;
    }
    fs::write(
        &path,
        serde_json::to_string_pretty(settings).context("serializing desktop settings")?,
    )
    .with_context(|| format!("writing desktop settings {}", path.display()))
}

fn desktop_settings_path() -> Result<PathBuf> {
    Ok(resolve_data_dir()?.join("desktop-settings.json"))
}

fn load_desktop_local_ai_settings() -> Result<DesktopLocalAiSettings> {
    let path = desktop_local_ai_settings_path()?;
    if !path.is_file() {
        return Ok(DesktopLocalAiSettings::default());
    }
    let text = fs::read_to_string(&path)
        .with_context(|| format!("reading local AI settings {}", path.display()))?;
    serde_json::from_str(&text)
        .with_context(|| format!("parsing local AI settings {}", path.display()))
}

fn save_desktop_local_ai_settings(settings: &DesktopLocalAiSettings) -> Result<()> {
    let path = desktop_local_ai_settings_path()?;
    if let Some(parent) = path.parent() {
        fs::create_dir_all(parent).with_context(|| {
            format!("creating local AI settings directory {}", parent.display())
        })?;
    }
    fs::write(
        &path,
        serde_json::to_string_pretty(settings).context("serializing local AI settings")?,
    )
    .with_context(|| format!("writing local AI settings {}", path.display()))
}

fn desktop_local_ai_settings_path() -> Result<PathBuf> {
    Ok(resolve_data_dir()?.join("local-ai-settings.json"))
}

#[cfg(feature = "local-llm")]
fn local_ai_model_options(selected_model: &str, installed_models: &[String]) -> Vec<String> {
    let mut options = Vec::new();
    push_unique_model_option(&mut options, selected_model);
    push_unique_model_option(&mut options, fim_semantic::DEFAULT_OLLAMA_MODEL);
    let mut installed = installed_models.to_vec();
    installed.sort_by_key(|model| model.to_ascii_lowercase());
    for model in installed {
        push_unique_model_option(&mut options, &model);
    }
    options
}

#[cfg(feature = "local-llm")]
fn push_unique_model_option(options: &mut Vec<String>, model: &str) {
    let model = model.trim();
    if model.is_empty()
        || options
            .iter()
            .any(|existing| existing.eq_ignore_ascii_case(model))
    {
        return;
    }
    options.push(model.to_string());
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

fn dependency_tool_status(program: &str) -> (bool, Option<String>) {
    match program {
        "ffmpeg" => tool_status("ffmpeg", &["-version"]),
        "yt-dlp" => tool_status("yt-dlp", &["--version"]),
        _ => (false, None),
    }
}

fn install_dependency_tool(program: &str) -> Result<()> {
    #[cfg(target_os = "macos")]
    {
        let brew = resolve_tool_program("brew")
            .context("Homebrew is required to install missing dependencies from Settings")?;
        let status = Command::new(brew)
            .args(["install", program])
            .status()
            .with_context(|| format!("installing {program} with Homebrew"))?;
        if !status.success() {
            bail!("Homebrew failed to install {program} with status {status}");
        }
        Ok(())
    }

    #[cfg(not(target_os = "macos"))]
    {
        bail!("install {program} with your operating system package manager, then refresh status")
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

fn reveal_platform_path(path: &Path) -> Result<()> {
    #[cfg(target_os = "macos")]
    let mut command = {
        let mut command = Command::new("open");
        if path.is_file() {
            command.arg("-R");
        }
        command.arg(path);
        command
    };

    #[cfg(target_os = "windows")]
    let mut command = {
        let mut command = Command::new("explorer");
        if path.is_file() {
            command.arg(format!("/select,{}", path.display()));
        } else {
            command.arg(path);
        }
        command
    };

    #[cfg(all(unix, not(target_os = "macos")))]
    let mut command = {
        let mut command = Command::new("xdg-open");
        command.arg(if path.is_dir() {
            path
        } else {
            path.parent().unwrap_or(path)
        });
        command
    };

    let status = command
        .status()
        .with_context(|| format!("revealing path {}", path.display()))?;
    if !status.success() {
        bail!(
            "platform reveal failed for {} with status {status}",
            path.display()
        );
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
        std::env::remove_var("FINDINMEDIA_LOCAL_AI_BACKEND");
        std::env::remove_var("FINDINMEDIA_OLLAMA_MODEL");
        std::env::remove_var("FINDINMEDIA_OLLAMA_BASE_URL");
        std::env::remove_var("FINDINMEDIA_LOCAL_LLM_MODEL");
        std::env::remove_var("FINDINMEDIA_LOCAL_LLM_ENDPOINT");
        std::env::remove_var("FINDINMEDIA_LOCAL_LLM_ENDPOINT_KIND");
        std::env::remove_var("FINDINMEDIA_ENABLE_ADVANCED_LOCAL_LLM_ENDPOINTS");
        std::env::remove_var("FINDINMEDIA_TRUST_LOCAL_LLM_MANIFEST_ENDPOINT");
    }

    #[test]
    fn app_status_reports_diagnostic_log_dir_in_data_dir() {
        let env = TestBackendEnv::new();

        let status = app_status().unwrap();

        assert_eq!(
            status.log_dir,
            env.data_dir().join("Logs").to_string_lossy().to_string()
        );
    }

    #[cfg(feature = "semantic")]
    #[test]
    fn semantic_status_empty_db_reports_install_needed_state() {
        let _env = TestBackendEnv::new();

        let status = semantic_status().unwrap();

        assert!(status.compiled);
        assert_eq!(status.profile_count, 0);
        assert_eq!(status.embedding_count, 0);
        assert!(!status.default_profile_exists);
        assert!(status.current_embedding_model_key.is_none());
    }

    #[cfg(feature = "semantic")]
    #[test]
    fn semantic_status_existing_profile_without_rows_reports_index_needed_state() {
        let env = TestBackendEnv::new();
        let database = Database::open(&db_path(env.data_dir())).unwrap();
        database
            .import_semantic_embedding_model(&fim_db::SemanticModelImportOptions {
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
            .create_semantic_profile(&fim_db::SemanticProfileCreateOptions {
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

        let status = semantic_status().unwrap();

        assert_eq!(status.profile_count, 1);
        assert_eq!(status.retrieval_doc_count, 0);
        assert_eq!(status.embedding_count, 0);
        assert_eq!(status.vector_index_count, 0);
        assert!(status.default_profile_exists);
    }

    #[cfg(feature = "semantic")]
    #[test]
    fn local_semantic_model_import_infers_root_and_dims_from_fixture_files() {
        let env = TestBackendEnv::new();
        let model_root = env.data_dir().join("fixture-model");
        let onnx_dir = model_root.join("onnx");
        fs::create_dir_all(&onnx_dir).unwrap();
        fs::write(
            model_root.join("config.json"),
            r#"{"_name_or_path":"fixture/bge","hidden_size":384}"#,
        )
        .unwrap();
        fs::write(model_root.join("tokenizer.json"), "{}").unwrap();
        fs::write(model_root.join("special_tokens_map.json"), "{}").unwrap();
        fs::write(model_root.join("tokenizer_config.json"), "{}").unwrap();
        fs::write(onnx_dir.join("model_quantized.onnx"), b"fake").unwrap();

        let inferred = infer_local_semantic_model(&onnx_dir.join("model_quantized.onnx")).unwrap();
        let metadata: serde_json::Value = serde_json::from_str(&inferred.metadata_json).unwrap();

        assert_eq!(inferred.model_root, model_root.canonicalize().unwrap());
        assert_eq!(inferred.dims, 384);
        assert_eq!(metadata["onnx_file"], "onnx/model_quantized.onnx");
        assert_eq!(metadata["tokenizer_root"], ".");
        assert_eq!(metadata["source"]["kind"], "local");
    }

    #[cfg(feature = "semantic")]
    #[test]
    fn fake_local_profile_indexing_uses_test_data_dir_and_writes_vectors() {
        let env = TestBackendEnv::new();
        insert_backend_fixture(
            env.data_dir(),
            "Programming Interview",
            "for example bjarne",
        );
        let database = Database::open(&db_path(env.data_dir())).unwrap();
        database
            .import_semantic_embedding_model(&fim_db::SemanticModelImportOptions {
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
            .create_semantic_profile(&fim_db::SemanticProfileCreateOptions {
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

        let summary = refresh_semantic_index_if_configured().unwrap().unwrap();
        let status = semantic_status().unwrap();

        assert_eq!(summary.profile_key, "default-local-v1");
        assert_eq!(summary.docs_seen, 1);
        assert_eq!(summary.embeddings_written, 1);
        assert_eq!(summary.vector_rows_indexed, 1);
        assert_eq!(status.retrieval_doc_count, 1);
        assert_eq!(status.embedding_count, 1);
        assert_eq!(status.vector_index_count, 1);
        assert!(env.data_dir().join("findinmedia.sqlite3").is_file());
    }

    #[test]
    fn desktop_settings_persists_semantic_setup_dismissal() {
        let env = TestBackendEnv::new();

        assert!(
            !desktop_settings()
                .unwrap()
                .semantic_setup_suggestion_dismissed
        );

        let saved = dismiss_semantic_setup_suggestion().unwrap();
        let reloaded = desktop_settings().unwrap();

        assert!(saved.semantic_setup_suggestion_dismissed);
        assert!(reloaded.semantic_setup_suggestion_dismissed);
        assert!(env.data_dir().join("desktop-settings.json").is_file());
    }

    #[test]
    fn semantic_auto_refresh_needed_tracks_configured_incomplete_stale_and_empty_library() {
        let mut status = semantic_status_fixture();

        assert!(!semantic_auto_refresh_needed(&status, 10));

        status.profile_count = 1;
        assert!(semantic_auto_refresh_needed(&status, 10));
        assert!(!semantic_auto_refresh_needed(&status, 0));

        status.retrieval_doc_count = 3;
        status.embedding_count = 2;
        status.vector_index_count = 3;
        assert!(semantic_auto_refresh_needed(&status, 10));

        status.embedding_count = 3;
        status.vector_index_count = 2;
        assert!(semantic_auto_refresh_needed(&status, 10));

        status.vector_index_count = 3;
        status.index_stale = Some(true);
        assert!(semantic_auto_refresh_needed(&status, 10));

        status.index_stale = Some(false);
        assert!(!semantic_auto_refresh_needed(&status, 10));

        status.compiled = false;
        assert!(!semantic_auto_refresh_needed(&status, 10));
    }

    #[test]
    fn semantic_setup_suggestion_visible_tracks_profile_dismissal_and_busy_state() {
        let mut status = semantic_status_fixture();
        let mut settings = DesktopSettings::default();

        assert!(semantic_setup_suggestion_visible(&status, &settings, false));

        settings.semantic_setup_suggestion_dismissed = true;
        assert!(!semantic_setup_suggestion_visible(
            &status, &settings, false
        ));

        settings.semantic_setup_suggestion_dismissed = false;
        assert!(!semantic_setup_suggestion_visible(&status, &settings, true));

        status.profile_count = 1;
        assert!(!semantic_setup_suggestion_visible(
            &status, &settings, false
        ));

        status.profile_count = 0;
        status.compiled = false;
        assert!(!semantic_setup_suggestion_visible(
            &status, &settings, false
        ));
    }

    #[test]
    fn cancellable_tool_runner_reports_cancel_before_launch() {
        let runner = CancellableToolRunner {
            cancel_requested: Arc::new(AtomicBool::new(true)),
        };

        let error = runner.run("yt-dlp", &[], None).unwrap_err();

        assert!(matches!(error, ExternalToolError::Canceled { .. }));
    }

    fn semantic_status_fixture() -> SemanticStatusResponse {
        SemanticStatusResponse {
            compiled: true,
            profile_count: 0,
            embedding_model_count: 0,
            reranker_model_count: 0,
            retrieval_doc_count: 0,
            embedding_count: 0,
            vector_index_count: 0,
            default_profile_exists: false,
            index_stale: None,
            current_embedding_model_key: None,
            current_embedding_provider: None,
            profiles: Vec::new(),
        }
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

    #[cfg(feature = "semantic")]
    #[test]
    fn library_followup_fetches_db_context_from_prior_citation() {
        let env = TestBackendEnv::new();
        insert_backend_fixture(
            env.data_dir(),
            "Programming Interview",
            "for example bjarne",
        );

        let answer = ask_library(LibraryAskRequest {
            question: "There was a video where Alex talks about Bjarne".to_string(),
            profile: None,
            offline: true,
            media_id: None,
            collection_id: None,
            limit: 5,
            allow_degraded: true,
            use_local_llm: false,
            context_before_ms: 30_000,
            context_after_ms: 30_000,
            evidence_limit: 2,
        })
        .unwrap();
        let session_id = answer.session_id.clone().unwrap();

        let followup = ask_library_followup(LibraryAskFollowupRequest {
            session_id,
            question: "what did they say right before that?".to_string(),
            selected_segment_id: None,
            profile: None,
            offline: true,
            allow_degraded: true,
            use_local_llm: false,
            context_before_ms: 30_000,
            context_after_ms: 30_000,
            evidence_limit: 2,
        })
        .unwrap();
        let context = get_segment_context_for_followup(1, 30_000, 30_000).unwrap();

        assert_eq!(followup.citations[0].segment_id, 1);
        assert!(followup.evidence[0].snippet.contains("selected"));
        assert!(context.contains("for example bjarne"));
    }

    #[cfg(feature = "semantic")]
    #[test]
    fn library_followup_without_prior_citation_uses_grounded_retrieval() {
        let env = TestBackendEnv::new();
        insert_backend_fixture(
            env.data_dir(),
            "Programming Interview",
            "for example bjarne",
        );
        let session_id = format!("test-no-anchor-{}", now_millis());
        conversation_sessions().lock().unwrap().insert(
            session_id.clone(),
            ConversationSession {
                session_id: session_id.clone(),
                query: "initial question without citations".to_string(),
                turns: Vec::new(),
                cited_segment_ids: Vec::new(),
                selected_segment_id: None,
            },
        );

        let followup = ask_library_followup(LibraryAskFollowupRequest {
            session_id: session_id.clone(),
            question: "what did they say right before bjarne?".to_string(),
            selected_segment_id: None,
            profile: None,
            offline: true,
            allow_degraded: true,
            use_local_llm: false,
            context_before_ms: 30_000,
            context_after_ms: 30_000,
            evidence_limit: 2,
        })
        .unwrap();

        assert_eq!(followup.session_id.as_deref(), Some(session_id.as_str()));
        assert_eq!(followup.citations[0].segment_id, 1);
        assert!(followup.evidence[0].snippet.contains("bjarne"));
    }

    #[cfg(feature = "local-llm")]
    #[test]
    fn synthesize_clip_context_with_evidence_only_backend_returns_evidence_only() {
        let env = TestBackendEnv::new();
        std::env::set_var("FINDINMEDIA_LOCAL_AI_BACKEND", "evidence-only");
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
    fn synthesize_clip_context_with_unreachable_ollama_falls_back_to_evidence_only() {
        let env = TestBackendEnv::new();
        std::env::set_var("FINDINMEDIA_OLLAMA_BASE_URL", "http://127.0.0.1:1");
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

        assert_eq!(response.model_key, "Ollama unavailable");
        assert!(response.answer.contains("Programming Interview at 00:01"));
        assert!(!response.answer.contains("connection refused"));
        assert!(response
            .diagnostic
            .as_deref()
            .unwrap()
            .contains("Ollama is not reachable"));
    }

    #[cfg(feature = "local-llm")]
    #[test]
    fn stale_manifest_endpoint_does_not_drive_normal_local_ai_status() {
        let env = TestBackendEnv::new();
        std::env::set_var("FINDINMEDIA_OLLAMA_BASE_URL", "http://127.0.0.1:1");
        let manifest_path = env.data_dir().join("local-llm/trained-model.json");
        fs::create_dir_all(manifest_path.parent().unwrap()).unwrap();
        let manifest = fim_semantic::LocalLlmTrainingManifest {
            model_key: "findinmedia-library-mlx-lora".to_string(),
            dataset_path: "training.jsonl".to_string(),
            dataset_sha256: "abcdef1234567890".to_string(),
            trainer_command: "mlx".to_string(),
            trainer_args: Vec::new(),
            trained_at_unix_seconds: 42,
            endpoint_kind: fim_semantic::LocalLlmEndpointKind::OpenAiChat,
            endpoint: Some("http://127.0.0.1:8080/v1/chat/completions".to_string()),
            base_model: Some("base-chat".to_string()),
            adapter_path: Some("adapters".to_string()),
            training_examples: 5,
            library_fingerprint_sha256: Some("abcdef1234567890".to_string()),
        };
        fs::write(
            &manifest_path,
            serde_json::to_string_pretty(&manifest).unwrap(),
        )
        .unwrap();

        let status = local_llm_status().unwrap();

        assert_eq!(status.provider, "Ollama");
        assert_eq!(
            status.model_key.as_deref(),
            Some(fim_semantic::DEFAULT_OLLAMA_MODEL)
        );
        assert!(status.summary.contains("needs setup: Ollama"));
        assert!(status.summary.contains("library tuning metadata"));
        assert!(!status.summary.contains("8080"));
        assert!(!status.summary.contains("/v1/chat/completions"));
    }

    #[cfg(feature = "local-llm")]
    #[test]
    fn selected_response_model_is_loaded_from_desktop_settings() {
        let env = TestBackendEnv::new();
        std::env::set_var("FINDINMEDIA_OLLAMA_BASE_URL", "http://127.0.0.1:1");

        let status = set_local_llm_model("llama3.2:3b").unwrap();
        let saved = fs::read_to_string(env.data_dir().join("local-ai-settings.json")).unwrap();

        assert_eq!(status.model_key.as_deref(), Some("llama3.2:3b"));
        assert!(status
            .model_options
            .iter()
            .any(|model| model == "llama3.2:3b"));
        assert!(status
            .model_options
            .iter()
            .any(|model| model == fim_semantic::DEFAULT_OLLAMA_MODEL));
        assert!(saved.contains("llama3.2:3b"));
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
                context_start_ms: 1_000,
                open_url: None,
                source_url: None,
                collection_titles: Vec::new(),
                snippet: "for example bjarne".to_string(),
            }],
        };

        let response = clip_context_response_from_provider_result(
            &input,
            Err(LocalAiProviderError::OllamaUnavailable {
                detail: "connection refused".to_string(),
            }),
        )
        .unwrap();

        assert_eq!(response.model_key, "Ollama unavailable");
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
