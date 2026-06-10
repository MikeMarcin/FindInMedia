use anyhow::{bail, Context, Result};
use clap::{Args, Parser, Subcommand, ValueEnum};
use directories::ProjectDirs;
use fim_core::{
    CollectionId, MediaId, NewCollectionSpeakerHint, NewMediaSpeakerHint, NewSpeaker,
    NewSpeakerAlias, SearchResult, SegmentId, TimeMs,
};
use fim_db::Database;
use fim_export::{
    render_transcript, render_transcript_with_cleanup, CommandTranscriptCleanupProvider,
    TranscriptFormat,
};
use fim_ingest::{
    import_local_caption, import_local_media, import_youtube_playlist_with_progress,
    import_youtube_video, is_supported_media_path, is_supported_youtube_playlist_url,
    is_supported_youtube_url, resolve_tool_program, ImportCaptionOptions, ImportLocalMediaOptions,
    YoutubeImportOptions, YoutubePlaylistImportOptions, YoutubePlaylistImportProgress,
};
use fim_query::{QueryMode, SearchOptions};
#[cfg(feature = "semantic")]
use fim_semantic::{
    chat_training_examples_from_documents, fingerprint_library_chat_training_examples,
    render_chat_training_jsonl, render_mlx_chat_training_jsonl, render_transcript_training_corpus,
    AnswerSynthesizerProvider, DistanceMetric, EvidenceOnlyAnswerSynthesizerProvider,
    FakeEmbeddingProvider, FastEmbedEmbeddingProvider, FastEmbedModelLayout,
    LibraryChatTrainingExample, LibraryTrainingFingerprint, LibraryTrainingOptions,
    LocalLlmEndpointKind, LocalLlmTrainingManifest, LOCAL_LLM_TRAINING_MANIFEST_RELATIVE_PATH,
};
#[cfg(all(feature = "semantic", feature = "local-llm"))]
use fim_semantic::{LocalAnswerBackend, LocalAnswerRuntimeConfig};
#[cfg(feature = "semantic")]
use sha2::{Digest, Sha256};
use std::fs;
#[cfg(feature = "semantic")]
use std::io::Read;
use std::path::{Path, PathBuf};
use std::process::Command;
#[cfg(feature = "semantic")]
use std::time::{SystemTime, UNIX_EPOCH};

#[derive(Debug, Parser)]
#[command(name = "fim", version, about = "Find in Media local caption index")]
struct Cli {
    #[arg(long, global = true, value_name = "PATH")]
    db: Option<PathBuf>,

    #[arg(long, global = true, value_name = "PATH")]
    data_dir: Option<PathBuf>,

    #[arg(short = 'v', long, global = true)]
    verbose: bool,

    #[command(subcommand)]
    command: Commands,
}

#[derive(Debug, Subcommand)]
enum Commands {
    Doctor,
    Import(ImportArgs),
    ImportCaption(ImportCaptionArgs),
    Search(SearchArgs),
    Ask(AskArgs),
    Open(OpenArgs),
    Transcript(TranscriptArgs),
    List(ListArgs),
    Speakers(SpeakersArgs),
    Semantic(SemanticArgs),
    Eval(EvalArgs),
}

#[derive(Debug, Args)]
struct ImportArgs {
    input: String,

    #[arg(long)]
    title: Option<String>,

    #[arg(long)]
    source_url: Option<String>,

    #[arg(long, default_value = "en")]
    language: String,

    #[arg(long)]
    refresh: bool,

    #[arg(long)]
    limit: Option<usize>,

    #[arg(long)]
    transcribe: bool,

    #[arg(long, value_name = "PATH")]
    whisper_model: Option<PathBuf>,

    #[arg(long, default_value = "whisper-cli")]
    whisper_command: String,

    #[arg(long, default_value = "ffmpeg")]
    ffmpeg_command: String,
}

#[derive(Debug, Args)]
struct ImportCaptionArgs {
    path: PathBuf,

    #[arg(long)]
    title: String,

    #[arg(long)]
    source_kind: Option<String>,

    #[arg(long)]
    source_url: Option<String>,

    #[arg(long, default_value = "en")]
    language: String,
}

#[derive(Debug, Args)]
struct SearchArgs {
    query: String,

    #[arg(long)]
    phrase: bool,

    #[arg(long)]
    terms: bool,

    #[arg(long)]
    lexical: bool,

    #[arg(long)]
    semantic: bool,

    #[arg(long)]
    hybrid: bool,

    #[arg(long)]
    profile: Option<String>,

    #[arg(long)]
    explain: bool,

    #[arg(long)]
    offline: bool,

    #[arg(long)]
    allow_degraded: bool,

    #[arg(long)]
    media: Option<i64>,

    #[arg(long)]
    collection: Option<i64>,

    #[arg(long, default_value_t = 20)]
    limit: usize,

    #[arg(long)]
    json: bool,
}

#[derive(Debug, Args)]
struct AskArgs {
    question: String,

    #[arg(long, default_value = "default-local-v1")]
    profile: String,

    #[arg(long, default_value_t = 5)]
    limit: usize,

    #[arg(long)]
    offline: bool,

    #[arg(long)]
    local_llm: bool,

    #[arg(long)]
    allow_degraded: bool,

    #[arg(long)]
    media: Option<i64>,

    #[arg(long)]
    collection: Option<i64>,

    #[arg(long, default_value_t = 30_000)]
    context_before_ms: i64,

    #[arg(long, default_value_t = 30_000)]
    context_after_ms: i64,

    #[arg(long)]
    evidence_limit: Option<usize>,

    #[arg(long)]
    json: bool,
}

#[derive(Debug, Args)]
struct EvalArgs {
    #[command(subcommand)]
    command: EvalCommand,
}

#[derive(Debug, Subcommand)]
enum EvalCommand {
    Cases(EvalCasesArgs),
    Run(EvalRunArgs),
}

#[derive(Debug, Args)]
struct EvalCasesArgs {
    #[command(subcommand)]
    command: EvalCasesCommand,
}

#[derive(Debug, Subcommand)]
enum EvalCasesCommand {
    List {
        #[arg(long)]
        json: bool,
    },
    Add {
        #[arg(long)]
        query: String,

        #[arg(long, default_value = "exact")]
        kind: String,

        #[arg(long)]
        expected_media: Option<i64>,

        #[arg(long)]
        expected_segment: Option<i64>,

        #[arg(long)]
        expected_start_ms: Option<i64>,

        #[arg(long, default_value_t = 15_000)]
        tolerance_ms: i64,

        #[arg(long)]
        notes: Option<String>,
    },
}

#[derive(Debug, Args)]
struct EvalRunArgs {
    #[arg(long, default_value = "hybrid")]
    mode: String,

    #[arg(long)]
    profile: Option<String>,

    #[arg(long, default_value_t = 10)]
    limit: usize,

    #[arg(long)]
    json: bool,
}

#[derive(Debug, Args)]
struct OpenArgs {
    #[command(subcommand)]
    command: OpenCommand,
}

#[derive(Debug, Subcommand)]
enum OpenCommand {
    Segment {
        segment_id: i64,

        #[arg(long)]
        print: bool,
    },
    Media {
        media_id: i64,

        #[arg(long)]
        time: String,

        #[arg(long)]
        print: bool,
    },
}

#[derive(Debug, Args)]
struct TranscriptArgs {
    #[command(subcommand)]
    command: TranscriptCommand,
}

#[derive(Debug, Subcommand)]
enum TranscriptCommand {
    Media {
        media_id: i64,

        #[arg(long, value_enum, default_value_t = CliTranscriptFormat::Markdown)]
        format: CliTranscriptFormat,

        #[arg(long)]
        out: Option<PathBuf>,

        #[arg(long, value_name = "PROGRAM")]
        cleanup_command: Option<String>,

        #[arg(long = "cleanup-arg", value_name = "ARG")]
        cleanup_args: Vec<String>,

        #[arg(long, value_name = "MODEL")]
        cleanup_model: Option<String>,
    },
}

#[derive(Debug, Clone, Copy, ValueEnum)]
enum CliTranscriptFormat {
    Markdown,
    Txt,
    Json,
    Vtt,
    Srt,
}

#[derive(Debug, Args)]
struct ListArgs {
    #[command(subcommand)]
    command: ListCommand,
}

#[derive(Debug, Subcommand)]
enum ListCommand {
    Media {
        #[arg(long)]
        json: bool,
    },
    Collections {
        #[arg(long)]
        json: bool,
    },
}

#[derive(Debug, Args)]
struct SpeakersArgs {
    #[command(subcommand)]
    command: SpeakersCommand,
}

#[derive(Debug, Subcommand)]
enum SpeakersCommand {
    List {
        #[arg(long)]
        json: bool,
    },
    Upsert {
        display_name: String,

        #[arg(long)]
        canonical_name: Option<String>,

        #[arg(long = "alias")]
        aliases: Vec<String>,
    },
    Alias {
        speaker_id: i64,
        alias: String,

        #[arg(long, value_enum, default_value_t = SpeakerAliasScope::Global)]
        scope: SpeakerAliasScope,

        #[arg(long)]
        scope_id: Option<String>,

        #[arg(long, default_value_t = 1.0)]
        confidence: f32,
    },
    AssignMedia {
        media_id: i64,
        speaker_id: i64,

        #[arg(long, value_enum)]
        role: SpeakerHintRole,

        #[arg(long, default_value_t = 0.95)]
        confidence: f32,
    },
    AssignCollection {
        collection_id: i64,
        speaker_id: i64,

        #[arg(long, value_enum)]
        role: SpeakerHintRole,

        #[arg(long, default_value_t = 0.95)]
        confidence: f32,
    },
    RebuildVtt {
        #[arg(long)]
        media: Option<i64>,
    },
    ImportTurns {
        media_id: i64,

        #[arg(long, value_name = "PATH")]
        json: PathBuf,

        #[arg(long, default_value = "diarization")]
        source: String,

        #[arg(long)]
        model_key: Option<String>,
    },
    RebuildSummaries {
        #[arg(long)]
        media: Option<i64>,
    },
    InspectMedia {
        media_id: i64,
    },
    InspectSegment {
        segment_id: i64,
    },
}

#[derive(Debug, Clone, Copy, ValueEnum)]
enum SpeakerAliasScope {
    Global,
    Collection,
    Media,
    Channel,
}

impl SpeakerAliasScope {
    fn as_str(self) -> &'static str {
        match self {
            Self::Global => "global",
            Self::Collection => "collection",
            Self::Media => "media",
            Self::Channel => "channel",
        }
    }
}

#[derive(Debug, Clone, Copy, ValueEnum)]
enum SpeakerHintRole {
    PrimarySpeaker,
    Host,
    Guest,
    Speaker,
    Source,
    Unknown,
}

impl SpeakerHintRole {
    fn as_str(self) -> &'static str {
        match self {
            Self::PrimarySpeaker => "primary_speaker",
            Self::Host => "host",
            Self::Guest => "guest",
            Self::Speaker => "speaker",
            Self::Source => "source",
            Self::Unknown => "unknown",
        }
    }
}

#[derive(Debug, Args)]
struct SemanticArgs {
    #[command(subcommand)]
    command: SemanticCommand,
}

#[derive(Debug, Subcommand)]
enum SemanticCommand {
    Doctor,
    Profiles(SemanticProfilesArgs),
    Models(SemanticModelsArgs),
    Index(SemanticIndexArgs),
    LocalLlm(SemanticLocalLlmArgs),
    Reindex(SemanticReindexArgs),
    Clear(SemanticClearArgs),
}

#[derive(Debug, Args)]
struct SemanticProfilesArgs {
    #[command(subcommand)]
    command: SemanticProfilesCommand,
}

#[derive(Debug, Subcommand)]
#[allow(clippy::large_enum_variant)]
enum SemanticProfilesCommand {
    List {
        #[arg(long)]
        json: bool,
    },
    Create {
        profile_key: String,

        #[arg(long)]
        embedding: String,

        #[arg(long)]
        reranker: Option<String>,

        #[arg(long, default_value = "fake-local")]
        provider: String,

        #[arg(long, default_value_t = 64)]
        dims: i64,

        #[arg(long, default_value = "cosine")]
        distance_metric: String,

        #[arg(long, default_value = "sqlite-vec")]
        vector_backend: String,

        #[arg(long)]
        retrieval_doc_version: Option<String>,

        #[arg(long)]
        document_instruction: Option<String>,

        #[arg(long)]
        query_instruction: Option<String>,
    },
}

#[derive(Debug, Args)]
struct SemanticModelsArgs {
    #[command(subcommand)]
    command: SemanticModelsCommand,
}

#[derive(Debug, Subcommand)]
#[allow(clippy::large_enum_variant)]
enum SemanticModelsCommand {
    List {
        #[arg(long)]
        json: bool,
    },
    Import {
        #[arg(long, value_enum)]
        kind: SemanticModelKind,

        #[arg(long)]
        model_key: String,

        #[arg(long)]
        path: PathBuf,

        #[arg(long, default_value = "fake-local")]
        provider: String,

        #[arg(long, default_value_t = 64)]
        dims: i64,

        #[arg(long, default_value = "cosine")]
        distance_metric: String,

        #[arg(long)]
        sha256: Option<String>,

        #[arg(long)]
        license: Option<String>,

        #[arg(long)]
        quantization: Option<String>,

        #[arg(long)]
        onnx_file: Option<String>,

        #[arg(long)]
        document_instruction: Option<String>,

        #[arg(long)]
        query_instruction: Option<String>,
    },
}

#[derive(Debug, Clone, Copy, ValueEnum)]
enum SemanticModelKind {
    Embedding,
    Reranker,
}

#[derive(Debug, Args)]
struct SemanticIndexArgs {
    #[command(subcommand)]
    scope: Option<SemanticIndexScope>,

    #[arg(long, default_value = "default-local-v1")]
    profile: String,

    #[arg(long)]
    build_docs_only: bool,

    #[arg(long)]
    offline: bool,
}

#[derive(Debug, Args)]
struct SemanticClearArgs {
    #[arg(long, default_value = "default-local-v1")]
    profile: String,

    #[arg(long)]
    derived_only: bool,
}

#[derive(Debug, Args)]
struct SemanticReindexArgs {
    #[arg(long, default_value = "default-local-v1")]
    profile: String,
}

#[derive(Debug, Subcommand)]
enum SemanticIndexScope {
    Media { media_id: i64 },
}

#[derive(Debug, Args)]
struct SemanticLocalLlmArgs {
    #[command(subcommand)]
    command: SemanticLocalLlmCommand,
}

#[derive(Debug, Subcommand)]
enum SemanticLocalLlmCommand {
    ExportTraining(SemanticLocalLlmExportTrainingArgs),
    Train(SemanticLocalLlmTrainArgs),
    TrainMlxLora(SemanticLocalLlmTrainMlxLoraArgs),
    Status(SemanticLocalLlmStatusArgs),
}

#[derive(Debug, Args)]
struct SemanticLocalLlmExportTrainingArgs {
    #[arg(long)]
    out: PathBuf,

    #[arg(long)]
    media: Option<i64>,

    #[arg(long, value_enum, default_value_t = LocalLlmTrainingFormat::ChatJsonl)]
    format: LocalLlmTrainingFormat,

    #[arg(long, default_value_t = 8)]
    max_cues_per_example: usize,

    #[arg(long, default_value_t = 1_200)]
    max_chars_per_example: usize,
}

#[derive(Debug, Args)]
struct SemanticLocalLlmTrainArgs {
    #[arg(long)]
    dataset: PathBuf,

    #[arg(long)]
    model_key: String,

    #[arg(long)]
    endpoint: Option<String>,

    #[arg(long)]
    manifest_out: Option<PathBuf>,

    #[arg(long, value_name = "PROGRAM")]
    command: String,

    #[arg(long = "trainer-arg", value_name = "ARG")]
    trainer_args: Vec<String>,
}

#[derive(Debug, Args)]
struct SemanticLocalLlmTrainMlxLoraArgs {
    #[arg(long, value_name = "HF_REPO_OR_PATH")]
    model: String,

    #[arg(long, default_value = "findinmedia-library-mlx-lora")]
    model_key: String,

    #[arg(long)]
    endpoint: Option<String>,

    #[arg(long)]
    out_dir: Option<PathBuf>,

    #[arg(long, default_value = "python3")]
    python: String,

    #[arg(long, default_value_t = 100)]
    iters: usize,

    #[arg(long, default_value_t = 1)]
    batch_size: usize,

    #[arg(long, default_value = "1e-5")]
    learning_rate: String,

    #[arg(long, default_value_t = 4)]
    num_layers: usize,

    #[arg(long)]
    media: Option<i64>,

    #[arg(long, default_value_t = 8)]
    max_cues_per_example: usize,

    #[arg(long, default_value_t = 1_200)]
    max_chars_per_example: usize,
}

#[derive(Debug, Args)]
struct SemanticLocalLlmStatusArgs {
    #[arg(long)]
    json: bool,
}

#[derive(Debug, Clone, Copy, ValueEnum)]
enum LocalLlmTrainingFormat {
    ChatJsonl,
    Corpus,
}

fn main() -> Result<()> {
    let cli = Cli::parse();
    init_tracing(cli.verbose);

    match &cli.command {
        Commands::Doctor => doctor(&cli),
        Commands::Import(args) => import(&cli, args),
        Commands::ImportCaption(args) => import_caption(&cli, args),
        Commands::Search(args) => search(&cli, args),
        Commands::Ask(args) => ask(&cli, args),
        Commands::Open(args) => open_command(&cli, args),
        Commands::Transcript(args) => transcript(&cli, args),
        Commands::List(args) => list(&cli, args),
        Commands::Speakers(args) => speakers(&cli, args),
        Commands::Semantic(args) => semantic(&cli, args),
        Commands::Eval(args) => eval(&cli, args),
    }
}

fn init_tracing(verbose: bool) {
    let level = if verbose { "debug" } else { "warn" };
    let _ = tracing_subscriber::fmt()
        .with_env_filter(level)
        .without_time()
        .try_init();
}

fn doctor(cli: &Cli) -> Result<()> {
    let data_dir = resolve_data_dir(cli)?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    let db_path = resolve_db_path(cli, &data_dir);
    Database::open(&db_path)?;

    println!("data dir: {} ok", data_dir.display());
    println!("database: {} ok", db_path.display());

    print_tool_status("yt-dlp", &["--version"]);
    print_tool_status("ffmpeg", &["-version"]);

    println!("local caption index: ready");
    Ok(())
}

fn import(cli: &Cli, args: &ImportArgs) -> Result<()> {
    if is_supported_youtube_playlist_url(&args.input) {
        let data_dir = resolve_data_dir(cli)?;
        fs::create_dir_all(&data_dir)
            .with_context(|| format!("creating data directory {}", data_dir.display()))?;
        let db_path = resolve_db_path(cli, &data_dir);
        let mut database = Database::open(&db_path)?;
        let mut progress = |update: YoutubePlaylistImportProgress| {
            if update.total == 0 {
                eprintln!("{}", update.label);
            } else {
                eprintln!("{} ({}/{})", update.label, update.completed, update.total);
            }
        };
        let summary = import_youtube_playlist_with_progress(
            &mut database,
            &data_dir,
            YoutubePlaylistImportOptions {
                url: args.input.clone(),
                language: args.language.clone(),
                refresh: args.refresh,
                limit: args.limit,
            },
            &mut progress,
        )?;

        println!("Imported collection: {}", summary.collection_id);
        println!("Title: {}", summary.title);
        println!("Imported videos: {}", summary.imported_count);
        println!("Skipped videos: {}", summary.skipped_count);
        println!("Failed videos: {}", summary.failed_count);
        println!("Metadata artifact: {}", summary.metadata_artifact_path);
        for video in summary.videos {
            let status = if let Some(error) = video.error {
                format!("failed: {error}")
            } else if video.skipped {
                "skipped".to_string()
            } else if video.indexed {
                "indexed".to_string()
            } else {
                "unindexed".to_string()
            };
            let media = video
                .media_id
                .map(|media_id| format!(" media:{media_id}"))
                .unwrap_or_default();
            println!(
                "  {}. {}{} {}",
                video.position + 1,
                status,
                media,
                video.url
            );
        }
        return Ok(());
    }

    if is_supported_youtube_url(&args.input) {
        let data_dir = resolve_data_dir(cli)?;
        fs::create_dir_all(&data_dir)
            .with_context(|| format!("creating data directory {}", data_dir.display()))?;
        let db_path = resolve_db_path(cli, &data_dir);
        let mut database = Database::open(&db_path)?;
        let summary = import_youtube_video(
            &mut database,
            &data_dir,
            YoutubeImportOptions {
                url: args.input.clone(),
                language: args.language.clone(),
                refresh: args.refresh,
            },
        )?;

        println!("Imported media: {}", summary.media_id);
        if let Some(track_id) = summary.track_id {
            println!("Track: {track_id}");
        } else {
            println!("Track: none");
        }
        println!("Cues: {}", summary.cue_count);
        println!("Segments: {}", summary.segment_count);
        println!("Indexed: {}", if summary.indexed { "yes" } else { "no" });
        println!("Metadata artifact: {}", summary.metadata_artifact_path);
        if let Some(caption_artifact_path) = summary.caption_artifact_path {
            println!("Caption artifact: {caption_artifact_path}");
        }
        return Ok(());
    }

    let input_path = PathBuf::from(&args.input);
    if !is_supported_caption_path(&input_path) {
        if args.transcribe && is_supported_media_path(&input_path) {
            let whisper_model = args
                .whisper_model
                .clone()
                .or_else(|| std::env::var_os("FIM_WHISPER_MODEL").map(PathBuf::from))
                .context("local media transcription needs --whisper-model or FIM_WHISPER_MODEL")?;
            let data_dir = resolve_data_dir(cli)?;
            fs::create_dir_all(&data_dir)
                .with_context(|| format!("creating data directory {}", data_dir.display()))?;
            let db_path = resolve_db_path(cli, &data_dir);
            let mut database = Database::open(&db_path)?;
            let summary = import_local_media(
                &mut database,
                &data_dir,
                ImportLocalMediaOptions {
                    path: input_path,
                    title: args.title.clone(),
                    language: Some(args.language.clone()),
                    ffmpeg_command: args.ffmpeg_command.clone(),
                    whisper_command: args.whisper_command.clone(),
                    whisper_model,
                },
            )?;

            println!("Imported media: {}", summary.media_id);
            println!("Track: {}", summary.track_id);
            println!("Cues: {}", summary.cue_count);
            println!("Segments: {}", summary.segment_count);
            println!("Indexed: {}", if summary.indexed { "yes" } else { "no" });
            println!("ASR artifact: {}", summary.artifact_path);
            return Ok(());
        }

        bail!("import currently supports YouTube URLs, local .vtt/.srt caption files, or local media files with --transcribe");
    }

    let title = args
        .title
        .clone()
        .or_else(|| infer_title_from_path(&input_path))
        .context("local caption import needs --title or a filename stem")?;

    run_import_caption(
        cli,
        ImportCaptionOptions {
            path: input_path,
            title,
            source_kind: None,
            source_url: args.source_url.clone(),
            language: Some(args.language.clone()),
        },
    )
}

fn print_tool_status(program: &str, args: &[&str]) {
    let Some(executable) = resolve_tool_program(program) else {
        println!("{program}: unavailable (not found)");
        return;
    };
    match Command::new(executable).args(args).output() {
        Ok(output) if output.status.success() => {
            let stdout = String::from_utf8_lossy(&output.stdout);
            let version = stdout.lines().next().unwrap_or("available").trim();
            println!("{program}: {version} ok");
        }
        Ok(output) => {
            let stderr = String::from_utf8_lossy(&output.stderr);
            println!("{program}: unavailable ({})", stderr.trim());
        }
        Err(error) => {
            println!("{program}: unavailable ({error})");
        }
    }
}

fn import_caption(cli: &Cli, args: &ImportCaptionArgs) -> Result<()> {
    run_import_caption(
        cli,
        ImportCaptionOptions {
            path: args.path.clone(),
            title: args.title.clone(),
            source_kind: args.source_kind.clone(),
            source_url: args.source_url.clone(),
            language: Some(args.language.clone()),
        },
    )
}

fn run_import_caption(cli: &Cli, options: ImportCaptionOptions) -> Result<()> {
    let data_dir = resolve_data_dir(cli)?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    let db_path = resolve_db_path(cli, &data_dir);
    let mut database = Database::open(&db_path)?;
    let summary = import_local_caption(&mut database, &data_dir, options)?;

    println!("Imported media: {}", summary.media_id);
    println!("Track: {}", summary.track_id);
    println!("Cues: {}", summary.cue_count);
    println!("Segments: {}", summary.segment_count);
    println!("Indexed: {}", if summary.indexed { "yes" } else { "no" });
    println!("Artifact: {}", summary.artifact_path);

    Ok(())
}

fn search(cli: &Cli, args: &SearchArgs) -> Result<()> {
    if [
        args.phrase,
        args.terms,
        args.lexical,
        args.semantic,
        args.hybrid,
    ]
    .iter()
    .filter(|enabled| **enabled)
    .count()
        > 1
    {
        bail!("use only one of --phrase, --terms, --lexical, --semantic, or --hybrid");
    }

    let semantic_requested = args.semantic || args.hybrid;
    if args.profile.is_some() && !semantic_requested {
        bail!("--profile requires --semantic or --hybrid");
    }

    let mode = if args.phrase {
        QueryMode::Phrase
    } else if args.terms {
        QueryMode::Terms
    } else if args.lexical {
        QueryMode::Lexical
    } else if args.semantic {
        QueryMode::Semantic
    } else if args.hybrid {
        QueryMode::Hybrid
    } else {
        QueryMode::Auto
    };

    if args.offline && semantic_requested {
        eprintln!("offline mode enabled: no model downloads or cloud calls are permitted");
    }

    let data_dir = resolve_data_dir(cli)?;
    let database = Database::open(&resolve_db_path(cli, &data_dir))?;
    let search_options = SearchOptions {
        query: args.query.clone(),
        mode,
        semantic_profile: args.profile.clone(),
        explain: args.explain,
        offline: args.offline,
        media_id: args.media.map(MediaId),
        collection_id: args.collection,
        limit: args.limit,
    };
    let mut effective_mode = mode;
    let results = match database.search(&search_options) {
        Ok(results) => results,
        Err(error) if semantic_requested && args.allow_degraded => {
            eprintln!(
                "semantic support unavailable ({error}); fell back to planned lexical retrieval"
            );
            effective_mode = QueryMode::Auto;
            database.search(&SearchOptions {
                mode: effective_mode,
                semantic_profile: None,
                ..search_options
            })?
        }
        Err(error) => return Err(error),
    };

    if args.json {
        println!("{}", serde_json::to_string_pretty(&results)?);
    } else {
        print_search_results(&results, args.explain, effective_mode);
    }

    Ok(())
}

#[cfg(not(feature = "semantic"))]
fn ask(_cli: &Cli, _args: &AskArgs) -> Result<()> {
    bail!("ask support not compiled; rebuild with `--features semantic`")
}

#[cfg(feature = "semantic")]
fn ask(cli: &Cli, args: &AskArgs) -> Result<()> {
    if args.offline {
        eprintln!("offline mode enabled: no model downloads or cloud calls are permitted");
    }

    let data_dir = resolve_data_dir(cli)?;
    let database = Database::open(&resolve_db_path(cli, &data_dir))?;
    let request = fim_db::LibraryAskRequest {
        question: args.question.clone(),
        profile: Some(args.profile.clone()),
        media_id: args.media.map(MediaId),
        collection_id: args.collection,
        limit: args.limit,
        offline: args.offline,
        allow_degraded: args.allow_degraded,
        use_local_llm: args.local_llm,
        context_before_ms: args.context_before_ms,
        context_after_ms: args.context_after_ms,
        evidence_limit: args.evidence_limit.unwrap_or(args.limit),
    };
    let (mut provider, model_key, provider_warnings) =
        answer_provider_for_request(cli, args.local_llm);
    let mut response = database.ask_library_with_provider(request, provider.as_mut(), model_key)?;
    for warning in provider_warnings {
        if !response.search_warnings.contains(&warning) {
            response.search_warnings.push(warning);
        }
    }

    if args.json {
        println!("{}", serde_json::to_string_pretty(&response)?);
    } else {
        println!("{}", response.answer);
        if response.weak_evidence {
            println!("warning: evidence is weak or limited");
        }
        for warning in &response.search_warnings {
            println!("warning: {warning}");
        }
        if !response.citations.is_empty() {
            println!();
            println!("Evidence:");
            for citation in &response.citations {
                let open_url = citation.open_url.as_deref().unwrap_or("no open URL");
                println!(
                    "- [{}] {} at {} segment:{} media:{} - {}",
                    citation.evidence_id,
                    citation.title,
                    citation.timestamp,
                    citation.segment_id,
                    citation.media_id,
                    open_url
                );
            }
        }
    }

    Ok(())
}

#[cfg(feature = "semantic")]
fn answer_provider_for_request(
    cli: &Cli,
    use_local_llm: bool,
) -> (Box<dyn AnswerSynthesizerProvider>, String, Vec<String>) {
    if use_local_llm {
        match local_llm_answer_provider(cli) {
            Ok(provider) => return provider,
            Err(error) => {
                return (
                    Box::new(EvidenceOnlyAnswerSynthesizerProvider::default()),
                    "evidence-only".to_string(),
                    vec![error.friendly_warning()],
                )
            }
        }
    }

    (
        Box::new(EvidenceOnlyAnswerSynthesizerProvider::default()),
        "evidence-only".to_string(),
        Vec::new(),
    )
}

fn open_command(cli: &Cli, args: &OpenArgs) -> Result<()> {
    let data_dir = resolve_data_dir(cli)?;
    let database = Database::open(&resolve_db_path(cli, &data_dir))?;
    let (target, print_only) = match &args.command {
        OpenCommand::Segment { segment_id, print } => (
            database.open_target_for_segment(SegmentId(*segment_id))?,
            *print,
        ),
        OpenCommand::Media {
            media_id,
            time,
            print,
        } => {
            let timestamp = TimeMs::parse_display(time)
                .with_context(|| format!("parsing --time value {time:?}"))?;
            (
                database.open_target_for_media(MediaId(*media_id), timestamp)?,
                *print,
            )
        }
    };

    if print_only {
        println!("{}", target.target);
        if !target.is_url {
            println!("timestamp: {}", target.timestamp.format_display());
        }
    } else {
        open_platform_target(&target.target)?;
    }

    Ok(())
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

#[cfg(feature = "semantic")]
type CliAnswerProviderSelection = (Box<dyn AnswerSynthesizerProvider>, String, Vec<String>);

#[cfg(all(feature = "semantic", feature = "local-llm"))]
fn local_llm_answer_provider(
    cli: &Cli,
) -> std::result::Result<CliAnswerProviderSelection, CliLocalAiProviderError> {
    let manifest = trusted_local_llm_training_manifest(cli);
    let config = LocalAnswerRuntimeConfig::from_env(manifest.as_ref());

    match config.backend {
        LocalAnswerBackend::EvidenceOnly => Ok((
            Box::new(EvidenceOnlyAnswerSynthesizerProvider::default()),
            "evidence-only".to_string(),
            Vec::new(),
        )),
        LocalAnswerBackend::Ollama => {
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
                Ok(false) => Err(CliLocalAiProviderError::OllamaModelMissing {
                    model: config.ollama_model,
                }),
                Err(error) => Err(CliLocalAiProviderError::OllamaUnavailable {
                    detail: error.to_string(),
                }),
            }
        }
        LocalAnswerBackend::OpenAiCompatible => {
            let endpoint = config
                .advanced_endpoint
                .clone()
                .ok_or(CliLocalAiProviderError::AdvancedEndpointUnconfigured)?;
            let model_key = config
                .advanced_model_key
                .clone()
                .unwrap_or_else(|| "local-chat".to_string());
            let provider = fim_semantic::LocalHttpAnswerSynthesizerProvider::with_endpoint_kind(
                model_key,
                endpoint,
                config.advanced_endpoint_kind,
            )
            .with_adapter_path(config.advanced_adapter_path.clone());
            provider.health_check().map_err(|error| {
                CliLocalAiProviderError::AdvancedEndpointUnavailable {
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

#[cfg(all(feature = "semantic", not(feature = "local-llm")))]
fn local_llm_answer_provider(
    _cli: &Cli,
) -> std::result::Result<CliAnswerProviderSelection, CliLocalAiProviderError> {
    Err(CliLocalAiProviderError::RuntimeNotCompiled)
}

#[cfg(feature = "semantic")]
#[derive(Debug, Clone)]
enum CliLocalAiProviderError {
    #[cfg(not(feature = "local-llm"))]
    RuntimeNotCompiled,
    #[cfg(feature = "local-llm")]
    OllamaUnavailable { detail: String },
    #[cfg(feature = "local-llm")]
    OllamaModelMissing { model: String },
    #[cfg(feature = "local-llm")]
    AdvancedEndpointUnconfigured,
    #[cfg(feature = "local-llm")]
    AdvancedEndpointUnavailable { detail: String },
}

#[cfg(feature = "semantic")]
impl CliLocalAiProviderError {
    fn friendly_warning(&self) -> String {
        match self {
            #[cfg(not(feature = "local-llm"))]
            Self::RuntimeNotCompiled => {
                "local AI runtime not compiled; used evidence-only context".to_string()
            }
            #[cfg(feature = "local-llm")]
            Self::OllamaUnavailable { detail } => {
                format!(
                    "Ollama is not installed or not running ({detail}); used evidence-only context"
                )
            }
            #[cfg(feature = "local-llm")]
            Self::OllamaModelMissing { model } => {
                format!("Ollama model {model} is not installed; used evidence-only context")
            }
            #[cfg(feature = "local-llm")]
            Self::AdvancedEndpointUnconfigured => {
                "advanced local AI endpoint is not configured; used evidence-only context"
                    .to_string()
            }
            #[cfg(feature = "local-llm")]
            Self::AdvancedEndpointUnavailable { detail } => {
                format!("advanced local AI endpoint is unavailable ({detail}); used evidence-only context")
            }
        }
    }
}

#[cfg(all(feature = "semantic", feature = "local-llm"))]
fn trusted_local_llm_training_manifest(cli: &Cli) -> Option<LocalLlmTrainingManifest> {
    std::env::var("FINDINMEDIA_TRUST_LOCAL_LLM_MANIFEST_ENDPOINT")
        .ok()
        .filter(|value| value.trim() == "1")
        .and_then(|_| {
            let data_dir = resolve_data_dir(cli).ok()?;
            let manifest_path = data_dir.join(LOCAL_LLM_TRAINING_MANIFEST_RELATIVE_PATH);
            let manifest_text = fs::read_to_string(manifest_path).ok()?;
            serde_json::from_str::<LocalLlmTrainingManifest>(&manifest_text).ok()
        })
}

fn transcript(cli: &Cli, args: &TranscriptArgs) -> Result<()> {
    match &args.command {
        TranscriptCommand::Media {
            media_id,
            format,
            out,
            cleanup_command,
            cleanup_args,
            cleanup_model,
        } => {
            if cleanup_command.is_none() && (!cleanup_args.is_empty() || cleanup_model.is_some()) {
                bail!("--cleanup-arg and --cleanup-model require --cleanup-command");
            }

            let data_dir = resolve_data_dir(cli)?;
            let database = Database::open(&resolve_db_path(cli, &data_dir))?;
            let document = database.load_transcript(MediaId(*media_id))?;
            let format = (*format).into();
            let rendered = if let Some(cleanup_command) = cleanup_command {
                let provider = CommandTranscriptCleanupProvider::new(
                    cleanup_command.clone(),
                    cleanup_args.clone(),
                    cleanup_model.clone(),
                );
                render_transcript_with_cleanup(&document, format, &provider)?.text
            } else {
                render_transcript(&document, format)?
            };

            if let Some(out) = out {
                fs::write(out, rendered)
                    .with_context(|| format!("writing transcript {}", out.display()))?;
            } else {
                print!("{rendered}");
            }
        }
    }

    Ok(())
}

fn list(cli: &Cli, args: &ListArgs) -> Result<()> {
    match &args.command {
        ListCommand::Media { json } => {
            let data_dir = resolve_data_dir(cli)?;
            let database = Database::open(&resolve_db_path(cli, &data_dir))?;
            let media = database.list_media()?;
            if *json {
                println!("{}", serde_json::to_string_pretty(&media)?);
            } else if media.is_empty() {
                println!("No media imported.");
            } else {
                for item in media {
                    let duration = item
                        .duration_ms
                        .map(|value| value.format_display())
                        .unwrap_or_else(|| "--:--".to_string());
                    println!("{} [{}] {}", item.id, duration, item.title);
                }
            }
        }
        ListCommand::Collections { json } => {
            let data_dir = resolve_data_dir(cli)?;
            let database = Database::open(&resolve_db_path(cli, &data_dir))?;
            let collections = database.list_collections()?;
            if *json {
                println!("{}", serde_json::to_string_pretty(&collections)?);
            } else if collections.is_empty() {
                println!("No collections imported.");
            } else {
                for collection in collections {
                    println!(
                        "{} [{}] {}",
                        collection.id, collection.kind, collection.title
                    );
                }
            }
        }
    }

    Ok(())
}

fn speakers(cli: &Cli, args: &SpeakersArgs) -> Result<()> {
    let data_dir = resolve_data_dir(cli)?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    let mut database = Database::open(&resolve_db_path(cli, &data_dir))?;

    match &args.command {
        SpeakersCommand::List { json } => {
            let speakers = database.list_speakers()?;
            if *json {
                println!("{}", serde_json::to_string_pretty(&speakers)?);
            } else if speakers.is_empty() {
                println!("No speakers.");
            } else {
                for speaker in speakers {
                    let aliases = if speaker.aliases.is_empty() {
                        String::new()
                    } else {
                        format!(" aliases={}", speaker.aliases.join(","))
                    };
                    println!("{} {}{}", speaker.id, speaker.display_name, aliases);
                }
            }
        }
        SpeakersCommand::Upsert {
            display_name,
            canonical_name,
            aliases,
        } => {
            let speaker_id = database.upsert_speaker(&NewSpeaker {
                display_name: display_name.clone(),
                canonical_name: canonical_name.clone(),
                metadata_json: "{}".to_string(),
            })?;
            for alias in aliases {
                database.upsert_speaker_alias(&NewSpeakerAlias {
                    speaker_id,
                    alias: alias.clone(),
                    scope_kind: "global".to_string(),
                    scope_id: None,
                    confidence: 1.0,
                    source: "user".to_string(),
                    metadata_json: "{}".to_string(),
                })?;
            }
            println!("Speaker: {speaker_id}");
        }
        SpeakersCommand::Alias {
            speaker_id,
            alias,
            scope,
            scope_id,
            confidence,
        } => {
            let alias_id = database.upsert_speaker_alias(&NewSpeakerAlias {
                speaker_id: fim_core::SpeakerId(*speaker_id),
                alias: alias.clone(),
                scope_kind: scope.as_str().to_string(),
                scope_id: scope_id.clone(),
                confidence: *confidence,
                source: "user".to_string(),
                metadata_json: "{}".to_string(),
            })?;
            println!("Speaker alias: {alias_id}");
        }
        SpeakersCommand::AssignMedia {
            media_id,
            speaker_id,
            role,
            confidence,
        } => {
            let hint_id = database.add_media_speaker_hint(&NewMediaSpeakerHint {
                media_id: MediaId(*media_id),
                speaker_id: fim_core::SpeakerId(*speaker_id),
                role: role.as_str().to_string(),
                confidence: *confidence,
                source: "user".to_string(),
                metadata_json: "{}".to_string(),
            })?;
            println!("Media speaker hint: {hint_id}");
        }
        SpeakersCommand::AssignCollection {
            collection_id,
            speaker_id,
            role,
            confidence,
        } => {
            let hint_id = database.add_collection_speaker_hint(&NewCollectionSpeakerHint {
                collection_id: CollectionId(*collection_id),
                speaker_id: fim_core::SpeakerId(*speaker_id),
                role: role.as_str().to_string(),
                confidence: *confidence,
                source: "user".to_string(),
                metadata_json: "{}".to_string(),
            })?;
            println!("Collection speaker hint: {hint_id}");
        }
        SpeakersCommand::RebuildVtt { media } => {
            let summary = database.rebuild_vtt_speaker_turns(media.map(MediaId))?;
            print_speaker_rebuild_summary(&summary);
        }
        SpeakersCommand::ImportTurns {
            media_id,
            json,
            source,
            model_key,
        } => {
            let text = fs::read_to_string(json)
                .with_context(|| format!("reading speaker turns {}", json.display()))?;
            let summary = database.import_speaker_turns_json(
                MediaId(*media_id),
                &text,
                source,
                model_key.as_deref(),
            )?;
            print_speaker_rebuild_summary(&summary);
        }
        SpeakersCommand::RebuildSummaries { media } => {
            let media_ids = if let Some(media_id) = media {
                vec![MediaId(*media_id)]
            } else {
                database
                    .list_media()?
                    .into_iter()
                    .map(|media| media.id)
                    .collect::<Vec<_>>()
            };
            let mut total = fim_core::SpeakerRebuildSummary {
                media_seen: media_ids.len(),
                ..fim_core::SpeakerRebuildSummary::default()
            };
            for media_id in media_ids {
                let assignments = database.rebuild_cue_speaker_assignments(media_id)?;
                total.cue_assignments_deleted += assignments.cue_assignments_deleted;
                total.cue_assignments_written += assignments.cue_assignments_written;
                let summaries = database.rebuild_segment_speaker_summaries(media_id)?;
                total.segment_summaries_deleted += summaries.segment_summaries_deleted;
                total.segment_summaries_written += summaries.segment_summaries_written;
            }
            print_speaker_rebuild_summary(&total);
        }
        SpeakersCommand::InspectMedia { media_id } => {
            let turns = database.speaker_turns_for_media(MediaId(*media_id))?;
            let diagnostics = database.speaker_diagnostics()?;
            println!("Media: {media_id}");
            println!("Speaker turns: {}", turns.len());
            println!(
                "Speaker/source evidence indexed: speakers={} aliases={} media_hints={} collection_hints={} summaries={} vtt_voice_tag_cues={}",
                diagnostics.speaker_count,
                diagnostics.speaker_alias_count,
                diagnostics.media_speaker_hint_count,
                diagnostics.collection_speaker_hint_count,
                diagnostics.segment_speaker_summary_count,
                diagnostics.vtt_voice_tag_cue_count
            );
            for turn in turns.into_iter().take(20) {
                println!(
                    "{} {}-{} {} speaker={} source={} confidence={:.2}",
                    turn.id,
                    turn.start_ms.format_display(),
                    turn.end_ms.format_display(),
                    turn.local_speaker_label,
                    turn.speaker_display_name
                        .as_deref()
                        .unwrap_or("<unresolved>"),
                    turn.source,
                    turn.confidence
                );
            }
        }
        SpeakersCommand::InspectSegment { segment_id } => {
            let summary = database.segment_speaker_summary(SegmentId(*segment_id))?;
            let turns = database.speaker_turns_for_segment(SegmentId(*segment_id))?;
            println!("Segment: {segment_id}");
            if let Some(summary) = summary {
                println!(
                    "Primary: {} speaker_id={} count={} confidence={:.2}",
                    summary
                        .primary_local_speaker_label
                        .as_deref()
                        .unwrap_or("<none>"),
                    summary
                        .primary_speaker_id
                        .map(|id| id.to_string())
                        .unwrap_or_else(|| "<unresolved>".to_string()),
                    summary.speaker_count,
                    summary.confidence
                );
            } else {
                println!("Primary: none");
            }
            for turn in turns {
                println!(
                    "{} {}-{} {} speaker={} source={} confidence={:.2}",
                    turn.id,
                    turn.start_ms.format_display(),
                    turn.end_ms.format_display(),
                    turn.local_speaker_label,
                    turn.speaker_display_name
                        .as_deref()
                        .unwrap_or("<unresolved>"),
                    turn.source,
                    turn.confidence
                );
            }
        }
    }

    Ok(())
}

fn print_speaker_rebuild_summary(summary: &fim_core::SpeakerRebuildSummary) {
    println!("Media seen: {}", summary.media_seen);
    println!("Turns deleted: {}", summary.turns_deleted);
    println!("Turns written: {}", summary.turns_written);
    println!(
        "Cue assignments: {} deleted, {} written",
        summary.cue_assignments_deleted, summary.cue_assignments_written
    );
    println!(
        "Segment summaries: {} deleted, {} written",
        summary.segment_summaries_deleted, summary.segment_summaries_written
    );
}

fn eval(cli: &Cli, args: &EvalArgs) -> Result<()> {
    match &args.command {
        EvalCommand::Cases(cases) => eval_cases(cli, cases),
        EvalCommand::Run(run) => eval_run(cli, run),
    }
}

fn eval_cases(cli: &Cli, args: &EvalCasesArgs) -> Result<()> {
    let data_dir = resolve_data_dir(cli)?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    let database = Database::open(&resolve_db_path(cli, &data_dir))?;

    match &args.command {
        EvalCasesCommand::List { json } => {
            let cases = database.list_search_eval_cases()?;
            if *json {
                println!("{}", serde_json::to_string_pretty(&cases)?);
            } else if cases.is_empty() {
                println!("No eval cases.");
            } else {
                for case in cases {
                    println!(
                        "{} [{}] {} -> media={:?} segment={:?}",
                        case.id,
                        case.kind,
                        case.query,
                        case.expected_media_id.map(|id| id.0),
                        case.expected_segment_id.map(|id| id.0)
                    );
                }
            }
        }
        EvalCasesCommand::Add {
            query,
            kind,
            expected_media,
            expected_segment,
            expected_start_ms,
            tolerance_ms,
            notes,
        } => {
            let case_id = database.create_search_eval_case(&fim_db::SearchEvalCaseCreate {
                query: query.clone(),
                kind: kind.clone(),
                expected_media_id: expected_media.map(MediaId),
                expected_segment_id: expected_segment.map(SegmentId),
                expected_start_ms: expected_start_ms.map(TimeMs),
                tolerance_ms: *tolerance_ms,
                notes: notes.clone(),
            })?;
            println!("Created eval case: {case_id}");
        }
    }

    Ok(())
}

fn eval_run(cli: &Cli, args: &EvalRunArgs) -> Result<()> {
    let data_dir = resolve_data_dir(cli)?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    let database = Database::open(&resolve_db_path(cli, &data_dir))?;
    let mode = parse_cli_query_mode(&args.mode)?;
    let summary = database.run_search_eval(mode, args.profile.clone(), args.limit)?;

    if args.json {
        println!("{}", serde_json::to_string_pretty(&summary)?);
    } else {
        println!("Eval run: {}", summary.run_id);
        println!("Mode: {}", summary.search_mode);
        println!(
            "Recall@5: {:.3}  Recall@10: {:.3}  MRR@10: {:.3}  Precision@5: {:.3}",
            summary.metrics.recall_at_5,
            summary.metrics.recall_at_10,
            summary.metrics.mrr_at_10,
            summary.metrics.precision_at_5
        );
        println!("Cases: {}", summary.metrics.case_count);
    }

    Ok(())
}

fn parse_cli_query_mode(mode: &str) -> Result<QueryMode> {
    match mode {
        "auto" => Ok(QueryMode::Auto),
        "lexical" => Ok(QueryMode::Lexical),
        "phrase" => Ok(QueryMode::Phrase),
        "terms" => Ok(QueryMode::Terms),
        "semantic" => Ok(QueryMode::Semantic),
        "hybrid" => Ok(QueryMode::Hybrid),
        other => bail!("unsupported search mode: {other}"),
    }
}

#[cfg(not(feature = "semantic"))]
fn semantic(_cli: &Cli, args: &SemanticArgs) -> Result<()> {
    match &args.command {
        SemanticCommand::Doctor => {
            println!("semantic support: not compiled");
            println!("rebuild with `--features semantic` to enable profile, model, retrieval-doc, and embedding commands");
            Ok(())
        }
        _ => bail!("semantic support not compiled; rebuild with `--features semantic`"),
    }
}

#[cfg(feature = "semantic")]
fn semantic(cli: &Cli, args: &SemanticArgs) -> Result<()> {
    match &args.command {
        SemanticCommand::Doctor => semantic_doctor(cli),
        SemanticCommand::Profiles(profiles) => semantic_profiles(cli, profiles),
        SemanticCommand::Models(models) => semantic_models(cli, models),
        SemanticCommand::Index(index) => semantic_index(cli, index),
        SemanticCommand::LocalLlm(local_llm) => semantic_local_llm(cli, local_llm),
        SemanticCommand::Reindex(reindex) => semantic_reindex(cli, reindex),
        SemanticCommand::Clear(clear) => semantic_clear(cli, clear),
    }
}

#[cfg(feature = "semantic")]
fn semantic_doctor(cli: &Cli) -> Result<()> {
    let data_dir = resolve_data_dir(cli)?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    let database = Database::open(&resolve_db_path(cli, &data_dir))?;
    let profiles = database.list_semantic_profiles()?;
    let models = database.list_semantic_embedding_models()?;
    let reranker_models = database.list_semantic_reranker_models()?;
    let index_status = database.semantic_index_status(None)?;
    let retrieval_doc_count: i64 = profiles
        .iter()
        .map(|profile| profile.retrieval_doc_count)
        .sum();

    println!("semantic support: compiled");
    println!("profiles: {}", profiles.len());
    println!("embedding models: {}", models.len());
    println!("reranker models: {}", reranker_models.len());
    println!("retrieval docs: {retrieval_doc_count}");
    println!("embeddings: {}", index_status.embedding_count);
    println!("vector rows: {}", index_status.vector_index_count);
    println!(
        "current embedding: {} / {}",
        index_status
            .embedding_provider
            .as_deref()
            .unwrap_or("<none>"),
        index_status
            .embedding_model_key
            .as_deref()
            .unwrap_or("<none>")
    );
    if profiles.is_empty() || index_status.embedding_count == 0 {
        println!(
            "hint: Auto search will use lexical retrieval until you create a profile and run `fim semantic index --profile <profile>`"
        );
    } else if index_status.stale == Some(true) {
        println!(
            "hint: semantic index appears stale; run `fim semantic reindex --profile <profile>`"
        );
    }
    println!("embedding providers: fake-local, fastembed-local");
    println!("reranker providers: fake-local offline provider available");
    println!("vector backends: sqlite-vec, sqlite-blob");
    Ok(())
}

#[cfg(feature = "semantic")]
fn semantic_profiles(cli: &Cli, args: &SemanticProfilesArgs) -> Result<()> {
    let data_dir = resolve_data_dir(cli)?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    let database = Database::open(&resolve_db_path(cli, &data_dir))?;

    match &args.command {
        SemanticProfilesCommand::List { json } => {
            let profiles = database.list_semantic_profiles()?;
            if *json {
                println!("{}", serde_json::to_string_pretty(&profiles)?);
            } else if profiles.is_empty() {
                println!("No semantic profiles.");
            } else {
                for profile in profiles {
                    let default_marker = if profile.is_default { " default" } else { "" };
                    println!(
                        "{} [{}{}] embedding={} provider={} dims={} reranker={} docs={}",
                        profile.id,
                        profile.profile_key,
                        default_marker,
                        profile.embedding_model_key,
                        profile.embedding_provider,
                        profile.dims,
                        profile.reranker_model_key.as_deref().unwrap_or("<none>"),
                        profile.retrieval_doc_count
                    );
                }
            }
        }
        SemanticProfilesCommand::Create {
            profile_key,
            embedding,
            reranker,
            provider,
            dims,
            distance_metric,
            vector_backend,
            retrieval_doc_version,
            document_instruction,
            query_instruction,
        } => {
            let profile_id =
                database.create_semantic_profile(&fim_db::SemanticProfileCreateOptions {
                    profile_key: profile_key.clone(),
                    embedding_model_key: embedding.clone(),
                    embedding_provider: provider.clone(),
                    dims: *dims,
                    distance_metric: distance_metric.clone(),
                    reranker_model_key: reranker.clone(),
                    vector_backend: vector_backend.clone(),
                    retrieval_doc_version: retrieval_doc_version
                        .clone()
                        .unwrap_or_else(|| fim_semantic::RETRIEVAL_DOC_VERSION.to_string()),
                    document_instruction: document_instruction.clone(),
                    query_instruction: query_instruction.clone(),
                })?;
            println!("Created semantic profile: {profile_key} ({profile_id})");
        }
    }

    Ok(())
}

#[cfg(feature = "semantic")]
fn semantic_models(cli: &Cli, args: &SemanticModelsArgs) -> Result<()> {
    let data_dir = resolve_data_dir(cli)?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    let database = Database::open(&resolve_db_path(cli, &data_dir))?;

    match &args.command {
        SemanticModelsCommand::List { json } => {
            let embedding_models = database.list_semantic_embedding_models()?;
            let reranker_models = database.list_semantic_reranker_models()?;
            if *json {
                println!(
                    "{}",
                    serde_json::to_string_pretty(&serde_json::json!({
                        "embedding_models": embedding_models,
                        "reranker_models": reranker_models,
                    }))?
                );
            } else if embedding_models.is_empty() && reranker_models.is_empty() {
                println!("No semantic models imported.");
            } else {
                for model in embedding_models {
                    println!(
                        "{} [embedding:{}] provider={} dims={} path={}",
                        model.id,
                        model.model_key,
                        model.provider,
                        model.dims,
                        model.model_path.as_deref().unwrap_or("<none>")
                    );
                }
                for model in reranker_models {
                    println!(
                        "{} [reranker:{}] provider={} path={}",
                        model.id,
                        model.model_key,
                        model.provider,
                        model.model_path.as_deref().unwrap_or("<none>")
                    );
                }
            }
        }
        SemanticModelsCommand::Import {
            kind,
            model_key,
            path,
            provider,
            dims,
            distance_metric,
            sha256,
            license,
            quantization,
            onnx_file,
            document_instruction,
            query_instruction,
        } => {
            let canonical_path = canonical_existing_model_path(path)?;
            let (model_root, metadata_json) = model_root_and_metadata(&canonical_path, onnx_file)?;
            let model_sha256 = match sha256 {
                Some(value) => Some(value.clone()),
                None => sha256_for_model_path(&canonical_path)?,
            };
            let model_path = model_root.to_string_lossy().into_owned();
            let model_id = match kind {
                SemanticModelKind::Embedding => database.import_semantic_embedding_model(
                    &fim_db::SemanticModelImportOptions {
                        model_key: model_key.clone(),
                        provider: provider.clone(),
                        dims: *dims,
                        distance_metric: distance_metric.clone(),
                        model_path,
                        model_sha256,
                        license: license.clone(),
                        quantization: quantization.clone(),
                        document_instruction: document_instruction.clone(),
                        query_instruction: query_instruction.clone(),
                        metadata_json: metadata_json.clone(),
                    },
                )?,
                SemanticModelKind::Reranker => database.import_semantic_reranker_model(
                    &fim_db::SemanticRerankerModelImportOptions {
                        model_key: model_key.clone(),
                        provider: provider.clone(),
                        model_path,
                        model_sha256,
                        license: license.clone(),
                        quantization: quantization.clone(),
                        metadata_json: metadata_json.clone(),
                    },
                )?,
            };
            println!("Imported {kind:?} model: {model_key} ({model_id})");
            println!("Provider: {provider}");
            println!("Path: {}", model_root.display());
        }
    }

    Ok(())
}

#[cfg(feature = "semantic")]
fn semantic_index(cli: &Cli, args: &SemanticIndexArgs) -> Result<()> {
    let data_dir = resolve_data_dir(cli)?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    let mut database = Database::open(&resolve_db_path(cli, &data_dir))?;
    let media_id = args
        .scope
        .as_ref()
        .map(|SemanticIndexScope::Media { media_id }| MediaId(*media_id));
    let summary = database.build_retrieval_docs(&args.profile, media_id)?;

    println!("Profile: {} ({})", summary.profile_key, summary.profile_id);
    println!("Segments seen: {}", summary.segments_seen);
    println!("Retrieval docs written: {}", summary.docs_written);
    println!("Retrieval docs skipped: {}", summary.docs_skipped);
    if args.build_docs_only {
        println!("Embeddings: skipped by --build-docs-only");
        return Ok(());
    }

    if args.offline {
        println!("Offline mode: strict; no downloads or cloud calls will be attempted");
    }

    let profile = database
        .list_semantic_profiles()?
        .into_iter()
        .find(|profile| profile.profile_key == args.profile)
        .with_context(|| format!("loading semantic profile {}", args.profile))?;
    let embedding_summary = match profile.embedding_provider.as_str() {
        "fake-local" => {
            let mut provider = FakeEmbeddingProvider::new(
                profile.embedding_model_key.clone(),
                profile
                    .dims
                    .try_into()
                    .context("invalid embedding dimensions")?,
            );
            database.write_semantic_embeddings(&args.profile, media_id, &mut provider)?
        }
        "fastembed-local" => {
            let model_path = database
                .list_semantic_embedding_models()?
                .into_iter()
                .find(|model| model.model_key == profile.embedding_model_key)
                .and_then(|model| model.model_path.map(|path| (path, model.metadata_json)))
                .with_context(|| {
                    format!(
                        "embedding model {} does not have a local model_path",
                        profile.embedding_model_key
                    )
                })?;
            let (model_path, metadata_json) = model_path;
            let layout = FastEmbedModelLayout::from_metadata_json(&metadata_json)?;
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
            database.write_semantic_embeddings(&args.profile, media_id, &mut provider)?
        }
        other => bail!("provider {other} is not available for local semantic indexing"),
    };
    println!("Embedding docs seen: {}", embedding_summary.docs_seen);
    println!(
        "Embeddings written: {}",
        embedding_summary.embeddings_written
    );
    println!(
        "Embeddings skipped: {}",
        embedding_summary.embeddings_skipped
    );
    println!("Embeddings failed: {}", embedding_summary.embeddings_failed);
    let vector_summary = database.rebuild_semantic_vector_index(&args.profile)?;
    println!("Vector embeddings seen: {}", vector_summary.embeddings_seen);
    println!(
        "Vector rows indexed: {}",
        vector_summary.vector_rows_indexed
    );
    Ok(())
}

#[cfg(feature = "semantic")]
fn semantic_local_llm(cli: &Cli, args: &SemanticLocalLlmArgs) -> Result<()> {
    match &args.command {
        SemanticLocalLlmCommand::ExportTraining(export) => {
            semantic_local_llm_export_training(cli, export)
        }
        SemanticLocalLlmCommand::Train(train) => semantic_local_llm_train(cli, train),
        SemanticLocalLlmCommand::TrainMlxLora(train) => {
            semantic_local_llm_train_mlx_lora(cli, train)
        }
        SemanticLocalLlmCommand::Status(status) => semantic_local_llm_status(cli, status),
    }
}

#[cfg(feature = "semantic")]
fn semantic_local_llm_export_training(
    cli: &Cli,
    args: &SemanticLocalLlmExportTrainingArgs,
) -> Result<()> {
    let data_dir = resolve_data_dir(cli)?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    let database = Database::open(&resolve_db_path(cli, &data_dir))?;
    let documents = load_training_documents(&database, args.media)?;
    if documents.is_empty() {
        bail!("no transcripts available for local LLM training export");
    }

    let content = match args.format {
        LocalLlmTrainingFormat::ChatJsonl => {
            let options = LibraryTrainingOptions {
                max_cues_per_example: args.max_cues_per_example,
                max_chars_per_example: args.max_chars_per_example,
            };
            let examples = chat_training_examples_from_documents(&documents, &options);
            let rendered = render_chat_training_jsonl(&examples)?;
            println!("Training examples: {}", examples.len());
            rendered
        }
        LocalLlmTrainingFormat::Corpus => render_transcript_training_corpus(&documents),
    };

    if let Some(parent) = args.out.parent() {
        if !parent.as_os_str().is_empty() {
            fs::create_dir_all(parent)
                .with_context(|| format!("creating output directory {}", parent.display()))?;
        }
    }
    fs::write(&args.out, content)
        .with_context(|| format!("writing local LLM training export {}", args.out.display()))?;
    println!("Training media: {}", documents.len());
    println!("Wrote: {}", args.out.display());
    Ok(())
}

#[cfg(feature = "semantic")]
fn semantic_local_llm_train(cli: &Cli, args: &SemanticLocalLlmTrainArgs) -> Result<()> {
    if !args.dataset.is_file() {
        bail!(
            "training dataset does not exist: {}",
            args.dataset.display()
        );
    }
    let status = Command::new(&args.command)
        .args(&args.trainer_args)
        .env("FIM_LLM_TRAINING_DATASET", &args.dataset)
        .status()
        .with_context(|| format!("running local LLM trainer {}", args.command))?;
    if !status.success() {
        bail!("local LLM trainer exited with status {status}");
    }
    let data_dir = resolve_data_dir(cli)?;
    let manifest_path = args
        .manifest_out
        .clone()
        .unwrap_or_else(|| data_dir.join(LOCAL_LLM_TRAINING_MANIFEST_RELATIVE_PATH));
    if let Some(parent) = manifest_path.parent() {
        fs::create_dir_all(parent)
            .with_context(|| format!("creating manifest directory {}", parent.display()))?;
    }
    let dataset_path = args
        .dataset
        .canonicalize()
        .unwrap_or_else(|_| args.dataset.clone());
    let dataset_sha256 = sha256_file(&dataset_path)?;
    let library_fingerprint = current_library_training_fingerprint(
        &Database::open(&resolve_db_path(cli, &data_dir))?,
        LibraryTrainingOptions::default(),
    )
    .ok()
    .filter(|fingerprint| fingerprint.sha256 == dataset_sha256);
    let trained_at_unix_seconds = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .context("system clock is before Unix epoch")?
        .as_secs();
    let manifest = LocalLlmTrainingManifest {
        model_key: args.model_key.clone(),
        dataset_path: dataset_path.to_string_lossy().into_owned(),
        dataset_sha256,
        trainer_command: args.command.clone(),
        trainer_args: args.trainer_args.clone(),
        trained_at_unix_seconds,
        endpoint_kind: LocalLlmEndpointKind::OllamaGenerate,
        endpoint: args.endpoint.clone(),
        base_model: None,
        adapter_path: None,
        training_examples: library_fingerprint
            .as_ref()
            .map(|fingerprint| fingerprint.example_count)
            .unwrap_or(0),
        library_fingerprint_sha256: library_fingerprint
            .as_ref()
            .map(|fingerprint| fingerprint.sha256.clone()),
    };
    fs::write(&manifest_path, serde_json::to_string_pretty(&manifest)?).with_context(|| {
        format!(
            "writing local LLM training manifest {}",
            manifest_path.display()
        )
    })?;
    println!("Trainer completed successfully");
    println!("Dataset: {}", args.dataset.display());
    println!("Model key: {}", args.model_key);
    if let Some(fingerprint) = library_fingerprint {
        println!("Library fingerprint: {}", fingerprint.sha256);
        println!("Training examples: {}", fingerprint.example_count);
    }
    println!("Manifest: {}", manifest_path.display());
    Ok(())
}

#[cfg(feature = "semantic")]
fn semantic_local_llm_train_mlx_lora(
    cli: &Cli,
    args: &SemanticLocalLlmTrainMlxLoraArgs,
) -> Result<()> {
    let data_dir = resolve_data_dir(cli)?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    let database = Database::open(&resolve_db_path(cli, &data_dir))?;
    let documents = load_training_documents(&database, args.media)?;
    if documents.is_empty() {
        bail!("no transcripts available for MLX LoRA training");
    }

    let options = LibraryTrainingOptions {
        max_cues_per_example: args.max_cues_per_example,
        max_chars_per_example: args.max_chars_per_example,
    };
    let examples = chat_training_examples_from_documents(&documents, &options);
    if examples.is_empty() {
        bail!("no training examples were generated from the library transcripts");
    }
    let library_fingerprint =
        fingerprint_library_chat_training_examples(&examples, documents.len())?;

    let out_dir = args
        .out_dir
        .clone()
        .unwrap_or_else(|| data_dir.join("local-llm/mlx-lora"));
    let dataset_dir = out_dir.join("data");
    let adapter_path = out_dir.join("adapters");
    fs::create_dir_all(&dataset_dir)
        .with_context(|| format!("creating MLX dataset directory {}", dataset_dir.display()))?;
    fs::create_dir_all(&adapter_path)
        .with_context(|| format!("creating MLX adapter directory {}", adapter_path.display()))?;

    let (train_examples, valid_examples, test_examples) = split_mlx_lora_examples(&examples);
    let mut dataset_files = Vec::new();
    let train_path = dataset_dir.join("train.jsonl");
    fs::write(&train_path, render_mlx_chat_training_jsonl(train_examples)?)
        .with_context(|| format!("writing MLX train split {}", train_path.display()))?;
    dataset_files.push(train_path.clone());

    if !valid_examples.is_empty() {
        let valid_path = dataset_dir.join("valid.jsonl");
        fs::write(&valid_path, render_mlx_chat_training_jsonl(valid_examples)?)
            .with_context(|| format!("writing MLX validation split {}", valid_path.display()))?;
        dataset_files.push(valid_path);
    }
    if !test_examples.is_empty() {
        let test_path = dataset_dir.join("test.jsonl");
        fs::write(&test_path, render_mlx_chat_training_jsonl(test_examples)?)
            .with_context(|| format!("writing MLX test split {}", test_path.display()))?;
        dataset_files.push(test_path);
    }

    let mut trainer_args = vec![
        "-m".to_string(),
        "mlx_lm.lora".to_string(),
        "--model".to_string(),
        args.model.clone(),
        "--train".to_string(),
        "--data".to_string(),
        dataset_dir.to_string_lossy().into_owned(),
        "--adapter-path".to_string(),
        adapter_path.to_string_lossy().into_owned(),
        "--iters".to_string(),
        args.iters.to_string(),
        "--batch-size".to_string(),
        args.batch_size.to_string(),
        "--learning-rate".to_string(),
        args.learning_rate.clone(),
        "--num-layers".to_string(),
        args.num_layers.to_string(),
        "--mask-prompt".to_string(),
    ];

    let status = Command::new(&args.python)
        .args(&trainer_args)
        .env("FIM_LLM_TRAINING_DATASET", &dataset_dir)
        .status()
        .with_context(|| format!("running MLX LoRA trainer {}", args.python))?;
    if !status.success() {
        bail!("MLX LoRA trainer exited with status {status}");
    }

    let manifest_path = data_dir.join(LOCAL_LLM_TRAINING_MANIFEST_RELATIVE_PATH);
    if let Some(parent) = manifest_path.parent() {
        fs::create_dir_all(parent)
            .with_context(|| format!("creating manifest directory {}", parent.display()))?;
    }
    let dataset_path = dataset_dir
        .canonicalize()
        .unwrap_or_else(|_| dataset_dir.clone());
    let adapter_path = adapter_path
        .canonicalize()
        .unwrap_or_else(|_| adapter_path.clone());
    let dataset_sha256 = sha256_files(&dataset_files)?;
    let trained_at_unix_seconds = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .context("system clock is before Unix epoch")?
        .as_secs();
    let manifest = LocalLlmTrainingManifest {
        model_key: args.model_key.clone(),
        dataset_path: dataset_path.to_string_lossy().into_owned(),
        dataset_sha256,
        trainer_command: args.python.clone(),
        trainer_args: std::mem::take(&mut trainer_args),
        trained_at_unix_seconds,
        endpoint_kind: LocalLlmEndpointKind::OpenAiChat,
        endpoint: Some(
            args.endpoint
                .clone()
                .unwrap_or_else(|| "http://127.0.0.1:8080/v1/chat/completions".to_string()),
        ),
        base_model: Some(args.model.clone()),
        adapter_path: Some(adapter_path.to_string_lossy().into_owned()),
        training_examples: examples.len(),
        library_fingerprint_sha256: Some(library_fingerprint.sha256.clone()),
    };
    fs::write(&manifest_path, serde_json::to_string_pretty(&manifest)?).with_context(|| {
        format!(
            "writing local LLM training manifest {}",
            manifest_path.display()
        )
    })?;

    println!("MLX LoRA trainer completed successfully");
    println!("Training examples: {}", examples.len());
    println!("Library fingerprint: {}", library_fingerprint.sha256);
    println!("Training media: {}", documents.len());
    println!("Dataset: {}", dataset_path.display());
    println!("Adapter: {}", adapter_path.display());
    println!("Model key: {}", args.model_key);
    println!("Manifest: {}", manifest_path.display());
    Ok(())
}

#[cfg(feature = "semantic")]
fn semantic_local_llm_status(cli: &Cli, args: &SemanticLocalLlmStatusArgs) -> Result<()> {
    let data_dir = resolve_data_dir(cli)?;
    let manifest_path = data_dir.join(LOCAL_LLM_TRAINING_MANIFEST_RELATIVE_PATH);
    let manifest = if manifest_path.is_file() {
        let manifest_text = fs::read_to_string(&manifest_path)
            .with_context(|| format!("reading local LLM manifest {}", manifest_path.display()))?;
        Some(
            serde_json::from_str::<LocalLlmTrainingManifest>(&manifest_text).with_context(
                || format!("parsing local LLM manifest {}", manifest_path.display()),
            )?,
        )
    } else {
        None
    };
    let runtime_status = local_ai_runtime_status_for_cli(manifest.as_ref());

    if !manifest_path.is_file() {
        if args.json {
            println!(
                "{}",
                serde_json::to_string_pretty(&serde_json::json!({
                    "runtime": runtime_status,
                    "trained": false,
                    "manifest_path": manifest_path,
                }))?
            );
        } else {
            print_local_ai_runtime_status_for_cli(&runtime_status);
            println!("Training manifest: absent");
            println!("Manifest: {}", manifest_path.display());
        }
        return Ok(());
    }

    let manifest = manifest.expect("manifest exists after file check");
    let current_fingerprint = Database::open(&resolve_db_path(cli, &data_dir))
        .ok()
        .and_then(|database| {
            current_library_training_fingerprint(&database, LibraryTrainingOptions::default()).ok()
        });
    let library_status = local_llm_manifest_library_status(&manifest, current_fingerprint.as_ref());
    if args.json {
        println!(
            "{}",
            serde_json::to_string_pretty(&serde_json::json!({
                "runtime": runtime_status,
                "trained": true,
                "manifest_path": manifest_path,
                "library_status": library_status,
                "current_library_fingerprint_sha256": current_fingerprint.as_ref().map(|fingerprint| fingerprint.sha256.clone()),
                "manifest": manifest,
            }))?
        );
    } else {
        print_local_ai_runtime_status_for_cli(&runtime_status);
        println!("Training manifest: present");
        println!("Local LLM trained model: {}", manifest.model_key);
        println!("Dataset: {}", manifest.dataset_path);
        println!("Dataset SHA-256: {}", manifest.dataset_sha256);
        println!("Trainer: {}", manifest.trainer_command);
        println!("Endpoint kind: {:?}", manifest.endpoint_kind);
        if let Some(base_model) = manifest.base_model {
            println!("Base model: {base_model}");
        }
        if let Some(adapter_path) = manifest.adapter_path {
            println!("Adapter: {adapter_path}");
        }
        if manifest.training_examples > 0 {
            println!("Training examples: {}", manifest.training_examples);
        }
        if let Some(library_fingerprint) = &manifest.library_fingerprint_sha256 {
            println!("Manifest library fingerprint: {library_fingerprint}");
        }
        if let Some(current_fingerprint) = &current_fingerprint {
            println!(
                "Current library fingerprint: {}",
                current_fingerprint.sha256
            );
        }
        println!("Library status: {library_status}");
        println!("Trained at: {}", manifest.trained_at_unix_seconds);
        if std::env::var("FINDINMEDIA_TRUST_LOCAL_LLM_MANIFEST_ENDPOINT")
            .map(|value| value.trim() == "1")
            .unwrap_or(false)
        {
            if let Some(endpoint) = manifest.endpoint {
                println!("Endpoint: {endpoint}");
            }
        }
        println!("Manifest: {}", manifest_path.display());
    }
    Ok(())
}

#[cfg(all(feature = "semantic", feature = "local-llm"))]
fn local_ai_runtime_status_for_cli(
    manifest: Option<&LocalLlmTrainingManifest>,
) -> serde_json::Value {
    let config = LocalAnswerRuntimeConfig::from_env(manifest);
    match config.backend {
        LocalAnswerBackend::EvidenceOnly => serde_json::json!({
            "provider": "Evidence-only",
            "model_key": null,
            "running": true,
            "model_installed": true,
            "ready": true,
            "summary": "fallback: evidence-only context",
        }),
        LocalAnswerBackend::Ollama => {
            let client = fim_semantic::OllamaClient::new(config.ollama_base_url);
            match client.list_models() {
                Ok(models) => {
                    let model_installed = models
                        .iter()
                        .any(|model| model.eq_ignore_ascii_case(&config.ollama_model));
                    serde_json::json!({
                        "provider": "Ollama",
                        "model_key": config.ollama_model,
                        "running": true,
                        "model_installed": model_installed,
                        "ready": model_installed,
                        "summary": if model_installed {
                            format!("ready: Ollama · {}", config.ollama_model)
                        } else {
                            format!("needs model: {}", config.ollama_model)
                        },
                    })
                }
                Err(error) => serde_json::json!({
                    "provider": "Ollama",
                    "model_key": config.ollama_model,
                    "running": false,
                    "model_installed": false,
                    "ready": false,
                    "summary": "needs setup: Ollama is not installed or not running",
                    "diagnostic": error.to_string(),
                }),
            }
        }
        LocalAnswerBackend::OpenAiCompatible => {
            let ready = config
                .advanced_endpoint
                .as_ref()
                .zip(config.advanced_model_key.as_ref())
                .map(|(endpoint, model)| {
                    let provider =
                        fim_semantic::LocalHttpAnswerSynthesizerProvider::with_endpoint_kind(
                            model.clone(),
                            endpoint.clone(),
                            config.advanced_endpoint_kind,
                        );
                    provider.health_check().is_ok()
                })
                .unwrap_or(false);
            serde_json::json!({
                "provider": "OpenAI-compatible",
                "model_key": config.advanced_model_key,
                "running": ready,
                "model_installed": ready,
                "ready": ready,
                "summary": if ready {
                    "advanced: OpenAI-compatible local endpoint"
                } else {
                    "advanced: OpenAI-compatible local endpoint needs configuration"
                },
            })
        }
    }
}

#[cfg(all(feature = "semantic", not(feature = "local-llm")))]
fn local_ai_runtime_status_for_cli(
    _manifest: Option<&LocalLlmTrainingManifest>,
) -> serde_json::Value {
    serde_json::json!({
        "provider": "Evidence-only",
        "model_key": null,
        "running": false,
        "model_installed": false,
        "ready": true,
        "summary": "fallback: evidence-only context",
        "diagnostic": "local AI runtime not compiled; rebuild with --features local-llm",
    })
}

#[cfg(feature = "semantic")]
fn print_local_ai_runtime_status_for_cli(runtime_status: &serde_json::Value) {
    println!(
        "Runtime provider: {}",
        runtime_status
            .get("provider")
            .and_then(|value| value.as_str())
            .unwrap_or("Unknown")
    );
    if let Some(model) = runtime_status
        .get("model_key")
        .and_then(|value| value.as_str())
        .filter(|model| !model.trim().is_empty())
    {
        println!("Runtime model: {model}");
    }
    println!(
        "Runtime status: {}",
        runtime_status
            .get("summary")
            .and_then(|value| value.as_str())
            .unwrap_or("unknown")
    );
}

#[cfg(feature = "semantic")]
fn local_llm_manifest_library_status(
    manifest: &LocalLlmTrainingManifest,
    current_fingerprint: Option<&LibraryTrainingFingerprint>,
) -> String {
    match (
        manifest.library_fingerprint_sha256.as_ref(),
        current_fingerprint,
    ) {
        (Some(manifest_sha), Some(current)) if manifest_sha == &current.sha256 => {
            "current".to_string()
        }
        (Some(_), Some(current)) => {
            format!("stale; current library fingerprint {}", current.sha256)
        }
        (Some(_), None) => "unverified; current library unavailable".to_string(),
        (None, _) => "unverified; manifest has no library fingerprint".to_string(),
    }
}

#[cfg(feature = "semantic")]
fn load_training_documents(
    database: &Database,
    media_id: Option<i64>,
) -> Result<Vec<fim_core::TranscriptDocument>> {
    if let Some(media_id) = media_id {
        return Ok(vec![database.load_transcript(MediaId(media_id))?]);
    }

    let mut documents = Vec::new();
    for media in database.list_media()? {
        if let Ok(document) = database.load_transcript(media.id) {
            documents.push(document);
        }
    }
    Ok(documents)
}

#[cfg(feature = "semantic")]
fn current_library_training_fingerprint(
    database: &Database,
    options: LibraryTrainingOptions,
) -> Result<LibraryTrainingFingerprint> {
    let documents = load_training_documents(database, None)?;
    let examples = chat_training_examples_from_documents(&documents, &options);
    fingerprint_library_chat_training_examples(&examples, documents.len())
}

#[cfg(feature = "semantic")]
fn split_mlx_lora_examples(
    examples: &[LibraryChatTrainingExample],
) -> (
    &[LibraryChatTrainingExample],
    &[LibraryChatTrainingExample],
    &[LibraryChatTrainingExample],
) {
    if examples.len() <= 1 {
        return (examples, &[], &[]);
    }

    let test_count = if examples.len() >= 3 {
        (examples.len() / 20).max(1)
    } else {
        0
    };
    let valid_count = (examples.len() / 20).max(1);
    let train_count = examples
        .len()
        .saturating_sub(valid_count + test_count)
        .max(1);
    let valid_start = train_count;
    let test_start = (valid_start + valid_count).min(examples.len());

    (
        &examples[..train_count.min(examples.len())],
        &examples[valid_start.min(examples.len())..test_start],
        &examples[test_start..],
    )
}

#[cfg(feature = "semantic")]
fn semantic_reindex(cli: &Cli, args: &SemanticReindexArgs) -> Result<()> {
    let data_dir = resolve_data_dir(cli)?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    let database = Database::open(&resolve_db_path(cli, &data_dir))?;
    let summary = database.rebuild_semantic_vector_index(&args.profile)?;

    println!("Profile: {} ({})", summary.profile_key, summary.profile_id);
    println!("Vector embeddings seen: {}", summary.embeddings_seen);
    println!("Vector rows indexed: {}", summary.vector_rows_indexed);
    Ok(())
}

#[cfg(feature = "semantic")]
fn semantic_clear(cli: &Cli, args: &SemanticClearArgs) -> Result<()> {
    if !args.derived_only {
        bail!("semantic clear currently supports only --derived-only");
    }

    let data_dir = resolve_data_dir(cli)?;
    fs::create_dir_all(&data_dir)
        .with_context(|| format!("creating data directory {}", data_dir.display()))?;
    let database = Database::open(&resolve_db_path(cli, &data_dir))?;
    let summary = database.clear_semantic_derived_data(&args.profile)?;

    println!("Profile: {} ({})", summary.profile_key, summary.profile_id);
    println!("Retrieval docs deleted: {}", summary.retrieval_docs_deleted);
    println!("Embeddings deleted: {}", summary.embeddings_deleted);
    println!("Vector rows deleted: {}", summary.vector_rows_deleted);
    println!("Index states deleted: {}", summary.index_states_deleted);
    println!("Media, artifacts, tracks, cues, segments, and FTS rows were preserved.");
    Ok(())
}

#[cfg(feature = "semantic")]
fn canonical_existing_model_path(path: &Path) -> Result<PathBuf> {
    if !path.exists() {
        bail!("model path does not exist: {}", path.display());
    }
    path.canonicalize()
        .with_context(|| format!("canonicalizing model path {}", path.display()))
}

#[cfg(feature = "semantic")]
fn model_root_and_metadata(
    canonical_path: &Path,
    requested_onnx_file: &Option<String>,
) -> Result<(PathBuf, Option<String>)> {
    let (model_root, onnx_file) = if canonical_path.is_file() {
        let file_name = canonical_path
            .file_name()
            .and_then(|name| name.to_str())
            .context("model file must have a valid UTF-8 filename")?;
        let root = canonical_path
            .parent()
            .context("model file must have a parent directory")?
            .to_path_buf();
        (
            root,
            requested_onnx_file
                .clone()
                .unwrap_or_else(|| file_name.to_string()),
        )
    } else {
        let onnx_file = requested_onnx_file
            .clone()
            .or_else(|| infer_onnx_file(canonical_path))
            .unwrap_or_else(|| "model.onnx".to_string());
        (canonical_path.to_path_buf(), onnx_file)
    };

    let metadata_json = serde_json::to_string(&serde_json::json!({
        "onnx_file": onnx_file,
        "tokenizer_root": ".",
        "source": {
            "kind": "local",
            "path": canonical_path.to_string_lossy()
        }
    }))
    .context("serializing model layout metadata")?;
    Ok((model_root, Some(metadata_json)))
}

#[cfg(feature = "semantic")]
fn infer_onnx_file(model_root: &Path) -> Option<String> {
    [
        "model.onnx",
        "model_optimized.onnx",
        "onnx/model_quantized.onnx",
        "onnx/model.onnx",
    ]
    .into_iter()
    .find(|candidate| model_root.join(candidate).is_file())
    .map(str::to_string)
}

#[cfg(feature = "semantic")]
fn sha256_for_model_path(path: &Path) -> Result<Option<String>> {
    if path.is_file() {
        return sha256_file(path).map(Some);
    }

    let manifest = path.join("manifest.json");
    if manifest.is_file() {
        return sha256_file(&manifest).map(Some);
    }

    Ok(None)
}

#[cfg(feature = "semantic")]
fn sha256_file(path: &Path) -> Result<String> {
    let mut file = fs::File::open(path)
        .with_context(|| format!("opening model provenance file {}", path.display()))?;
    let mut hasher = Sha256::new();
    let mut buffer = [0u8; 8192];
    loop {
        let read = file
            .read(&mut buffer)
            .with_context(|| format!("reading model provenance file {}", path.display()))?;
        if read == 0 {
            break;
        }
        hasher.update(&buffer[..read]);
    }
    Ok(format!("{:x}", hasher.finalize()))
}

#[cfg(feature = "semantic")]
fn sha256_files(paths: &[PathBuf]) -> Result<String> {
    let mut hasher = Sha256::new();
    let mut buffer = [0u8; 8192];
    for path in paths {
        hasher.update(path.to_string_lossy().as_bytes());
        hasher.update([0]);
        let mut file = fs::File::open(path)
            .with_context(|| format!("opening training split {}", path.display()))?;
        loop {
            let read = file
                .read(&mut buffer)
                .with_context(|| format!("reading training split {}", path.display()))?;
            if read == 0 {
                break;
            }
            hasher.update(&buffer[..read]);
        }
        hasher.update([0xff]);
    }
    Ok(format!("{:x}", hasher.finalize()))
}

fn print_search_results(results: &[SearchResult], explain: bool, mode: QueryMode) {
    if results.is_empty() {
        println!("No results.");
        return;
    }

    for (index, result) in results.iter().enumerate() {
        println!("{}. [{}] {}", index + 1, result.timestamp, result.title);
        println!(
            "   media:{} segment:{} score:{:.2}",
            result.media_id, result.segment_id, result.score
        );
        println!("   ...{}...", result.snippet);
        if let Some(open_url) = &result.open_url {
            println!("   open: {open_url}");
        }
        if explain {
            if let Some(scores) = &result.scores {
                let profile = result.semantic_profile.as_deref().unwrap_or("<none>");
                let mut parts = vec![format!("mode={mode:?}")];
                if let Some(rank) = scores.fts_phrase_rank {
                    parts.push(format!("phrase_rank={rank}"));
                }
                if let Some(rank) = scores.fts_terms_rank {
                    parts.push(format!("terms_rank={rank}"));
                }
                if let Some(rank) = scores.retrieval_doc_fts_rank {
                    parts.push(format!("retrieval_doc_rank={rank}"));
                }
                if let Some(rank) = scores.vector_rank {
                    parts.push(format!("vector_rank={rank}"));
                }
                if let Some(score) = scores.fusion_score {
                    parts.push(format!("fusion={score:.3}"));
                }
                if let Some(score) = scores.reranker_score {
                    parts.push(format!("reranker={score:.3}"));
                }
                if !scores.warnings.is_empty() {
                    parts.push(format!("warnings={}", scores.warnings.join(" | ")));
                }
                if !result.collapsed_segment_ids.is_empty() {
                    parts.push(format!("collapsed={}", result.collapsed_segment_ids.len()));
                }
                parts.push(format!("final_score={:.3}", scores.final_score));
                parts.push(format!("profile={profile}"));
                println!("   why: {}", parts.join(", "));
            } else {
                println!("   why: mode={mode:?}, source=segment_fts");
            }
        }
    }
}

fn resolve_data_dir(cli: &Cli) -> Result<PathBuf> {
    if let Some(data_dir) = &cli.data_dir {
        return Ok(data_dir.clone());
    }

    let project_dirs = ProjectDirs::from("com", "findinmedia", "FindInMedia")
        .context("could not resolve platform data directory")?;
    Ok(project_dirs.data_dir().to_path_buf())
}

fn resolve_db_path(cli: &Cli, data_dir: &Path) -> PathBuf {
    cli.db
        .clone()
        .unwrap_or_else(|| data_dir.join("findinmedia.sqlite3"))
}

fn is_supported_caption_path(path: &Path) -> bool {
    path.extension()
        .and_then(|extension| extension.to_str())
        .map(|extension| matches!(extension.to_ascii_lowercase().as_str(), "vtt" | "srt"))
        .unwrap_or(false)
}

fn infer_title_from_path(path: &Path) -> Option<String> {
    path.file_stem()
        .and_then(|stem| stem.to_str())
        .map(|stem| stem.replace(['_', '-'], " "))
}

impl From<CliTranscriptFormat> for TranscriptFormat {
    fn from(value: CliTranscriptFormat) -> Self {
        match value {
            CliTranscriptFormat::Markdown => TranscriptFormat::Markdown,
            CliTranscriptFormat::Txt => TranscriptFormat::Text,
            CliTranscriptFormat::Json => TranscriptFormat::Json,
            CliTranscriptFormat::Vtt => TranscriptFormat::Vtt,
            CliTranscriptFormat::Srt => TranscriptFormat::Srt,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn infers_title_from_caption_path() {
        assert_eq!(
            infer_title_from_path(Path::new("rollback-networking_demo.vtt")),
            Some("rollback networking demo".to_string())
        );
    }

    #[cfg(feature = "semantic")]
    #[test]
    fn splits_mlx_lora_examples_with_train_valid_and_test() {
        let examples = (0..40).map(training_example).collect::<Vec<_>>();

        let (train, valid, test) = split_mlx_lora_examples(&examples);

        assert_eq!(train.len(), 36);
        assert_eq!(valid.len(), 2);
        assert_eq!(test.len(), 2);
        assert_eq!(train[0].metadata.media_id, 0);
        assert_eq!(valid[0].metadata.media_id, 36);
        assert_eq!(test[0].metadata.media_id, 38);
    }

    #[cfg(feature = "semantic")]
    fn training_example(id: i64) -> LibraryChatTrainingExample {
        LibraryChatTrainingExample {
            messages: vec![fim_semantic::ChatTrainingMessage {
                role: "user".to_string(),
                content: format!("clip {id}"),
            }],
            metadata: fim_semantic::LibraryChatTrainingMetadata {
                media_id: id,
                track_id: id,
                title: format!("Title {id}"),
                start_ms: id * 1_000,
                end_ms: id * 1_000 + 1,
                timestamp: "00:00".to_string(),
                cue_count: 1,
            },
        }
    }
}
