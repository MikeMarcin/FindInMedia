use anyhow::{bail, Context, Result};
use directories::ProjectDirs;
use fim_core::{CollectionSummary, MediaId, MediaSummary, SearchResult, TimeMs};
use fim_db::Database;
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
    use fim_semantic::{
        AnswerEvidence, AnswerSynthesisInput, AnswerSynthesizerProvider,
        LocalHttpAnswerSynthesizerProvider, LocalLlmTrainingManifest,
        DEFAULT_OLLAMA_GENERATE_ENDPOINT,
    };

    let manifest = load_local_llm_training_manifest::<LocalLlmTrainingManifest>()?;
    let model_key = std::env::var("FINDINMEDIA_LOCAL_LLM_MODEL")
        .ok()
        .or_else(|| manifest.as_ref().map(|manifest| manifest.model_key.clone()))
        .context("set FINDINMEDIA_LOCAL_LLM_MODEL or train a local model manifest with `fim semantic local-llm train`")?;
    let endpoint = std::env::var("FINDINMEDIA_LOCAL_LLM_ENDPOINT")
        .ok()
        .or_else(|| manifest.and_then(|manifest| manifest.endpoint))
        .unwrap_or_else(|| DEFAULT_OLLAMA_GENERATE_ENDPOINT.to_string());
    let mut provider = LocalHttpAnswerSynthesizerProvider::new(model_key.clone(), endpoint);
    let output = provider.synthesize(&AnswerSynthesisInput {
        question: request.query,
        evidence: vec![AnswerEvidence {
            segment_id: fim_core::SegmentId(request.segment_id),
            media_id: MediaId(request.media_id),
            title: request.title,
            timestamp: request.timestamp,
            snippet: request.snippet,
        }],
    })?;

    Ok(ClipContextResponse {
        answer: output.answer,
        model_key,
        weak_evidence: output.weak_evidence,
    })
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
pub fn synthesize_clip_context(_request: ClipContextRequest) -> Result<ClipContextResponse> {
    bail!("local LLM clip context not compiled; rebuild with `--features local-llm`")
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
