use crate::external_tool::{ExternalToolError, ExternalToolRunner, ToolRunner};
use anyhow::{bail, Context, Result};
use fim_caption::{build_segments, parse_caption_by_extension, SegmentOptions};
use fim_core::{CollectionId, MediaId, TimeMs, TrackId};
use fim_db::{Database, NewCollection, NewMediaItem, NewTextTrack};
use serde_json::Value;
use sha2::{Digest, Sha256};
use std::collections::{HashMap, HashSet};
use std::fs;
use std::path::{Path, PathBuf};
use url::Url;

#[derive(Debug, Clone)]
pub struct YoutubeImportOptions {
    pub url: String,
    pub language: String,
    pub refresh: bool,
}

#[derive(Debug, Clone)]
pub struct YoutubePlaylistImportOptions {
    pub url: String,
    pub language: String,
    pub refresh: bool,
    pub limit: Option<usize>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct YoutubeImportSummary {
    pub media_id: MediaId,
    pub track_id: Option<TrackId>,
    pub cue_count: usize,
    pub segment_count: usize,
    pub indexed: bool,
    pub metadata_artifact_path: String,
    pub caption_artifact_path: Option<String>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct YoutubePlaylistImportSummary {
    pub collection_id: CollectionId,
    pub title: String,
    pub imported_count: usize,
    pub skipped_count: usize,
    pub failed_count: usize,
    pub videos: Vec<PlaylistVideoImportStatus>,
    pub metadata_artifact_path: String,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct YoutubePlaylistImportProgress {
    pub label: String,
    pub completed: usize,
    pub total: usize,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct PlaylistVideoImportStatus {
    pub position: usize,
    pub url: String,
    pub media_id: Option<MediaId>,
    pub indexed: bool,
    pub skipped: bool,
    pub error: Option<String>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct YoutubeMetadata {
    pub id: String,
    pub title: String,
    pub author: Option<String>,
    pub webpage_url: Option<String>,
    pub duration_ms: Option<TimeMs>,
    pub thumbnail_url: Option<String>,
    raw: Value,
}

#[derive(Debug, Clone, PartialEq, Eq)]
struct YoutubePlaylistMetadata {
    id: String,
    title: String,
    author: Option<String>,
    webpage_url: Option<String>,
    entries: Vec<YoutubePlaylistEntry>,
    raw: Value,
}

#[derive(Debug, Clone, PartialEq, Eq)]
struct YoutubePlaylistEntry {
    id: Option<String>,
    url: String,
}

#[derive(Debug, Clone, PartialEq, Eq)]
enum YoutubePlaylistImportTarget {
    Video(YoutubePlaylistEntry),
    FailedExpansion { url: String, error: String },
}

#[derive(Debug, Clone, PartialEq, Eq)]
struct CaptionCandidate {
    path: PathBuf,
    language: String,
    format: String,
    is_auto: bool,
}

pub fn is_supported_youtube_url(input: &str) -> bool {
    let Ok(url) = Url::parse(input) else {
        return false;
    };
    let Some(host) = url.host_str().map(|host| host.to_ascii_lowercase()) else {
        return false;
    };

    (host == "youtu.be" && !url.path().trim_matches('/').is_empty())
        || ((host == "youtube.com" || host.ends_with(".youtube.com"))
            && (url.path() == "/watch"
                || url.path().starts_with("/shorts/")
                || url.path().starts_with("/live/")))
}

pub fn is_supported_youtube_playlist_url(input: &str) -> bool {
    let Ok(url) = Url::parse(input) else {
        return false;
    };
    let Some(host) = url.host_str().map(|host| host.to_ascii_lowercase()) else {
        return false;
    };
    if !(host == "youtube.com" || host.ends_with(".youtube.com")) {
        return false;
    }

    let has_list = url.query_pairs().any(|(key, value)| {
        key == "list" && !value.is_empty() && value.to_ascii_uppercase().starts_with("PL")
    });
    let has_video = url
        .query_pairs()
        .any(|(key, value)| key == "v" && !value.is_empty());
    let is_playlist_url =
        has_list && (url.path() == "/playlist" || (url.path() == "/watch" && !has_video));
    is_playlist_url || is_youtube_courses_tab_url(&url)
}

fn is_youtube_courses_tab_url(url: &Url) -> bool {
    let Some(mut segments) = url.path_segments() else {
        return false;
    };
    let segments = segments
        .by_ref()
        .filter(|segment| !segment.is_empty())
        .collect::<Vec<_>>();
    segments.len() >= 2 && segments.last().is_some_and(|segment| *segment == "courses")
}

fn youtube_collection_kind(url: &str) -> &'static str {
    Url::parse(url)
        .ok()
        .filter(is_youtube_courses_tab_url)
        .map(|_| "youtube_channel")
        .unwrap_or("youtube_playlist")
}

fn youtube_collection_source_id(metadata: &YoutubePlaylistMetadata, url: &str) -> String {
    let Ok(url) = Url::parse(url) else {
        return metadata.id.clone();
    };
    if !is_youtube_courses_tab_url(&url) {
        return metadata.id.clone();
    }

    let tab = url
        .path_segments()
        .and_then(|mut segments| {
            segments
                .rfind(|segment| !segment.is_empty())
                .map(str::to_string)
        })
        .unwrap_or_else(|| "courses".to_string());
    format!("{}:{tab}", metadata.id)
}

pub fn import_youtube_video(
    database: &mut Database,
    data_dir: &Path,
    options: YoutubeImportOptions,
) -> Result<YoutubeImportSummary> {
    import_youtube_video_with_runner(database, data_dir, &ExternalToolRunner, options)
}

pub fn import_youtube_playlist(
    database: &mut Database,
    data_dir: &Path,
    options: YoutubePlaylistImportOptions,
) -> Result<YoutubePlaylistImportSummary> {
    import_youtube_playlist_with_runner(database, data_dir, &ExternalToolRunner, options)
}

pub fn import_youtube_playlist_with_progress(
    database: &mut Database,
    data_dir: &Path,
    options: YoutubePlaylistImportOptions,
    progress: &mut dyn FnMut(YoutubePlaylistImportProgress),
) -> Result<YoutubePlaylistImportSummary> {
    import_youtube_playlist_with_runner_and_progress(
        database,
        data_dir,
        &ExternalToolRunner,
        options,
        progress,
    )
}

pub fn import_youtube_playlist_with_runner<R: ToolRunner>(
    database: &mut Database,
    data_dir: &Path,
    runner: &R,
    options: YoutubePlaylistImportOptions,
) -> Result<YoutubePlaylistImportSummary> {
    import_youtube_playlist_with_runner_and_progress(
        database,
        data_dir,
        runner,
        options,
        &mut |_| {},
    )
}

pub fn import_youtube_playlist_with_runner_and_progress<R: ToolRunner>(
    database: &mut Database,
    data_dir: &Path,
    runner: &R,
    options: YoutubePlaylistImportOptions,
    progress: &mut dyn FnMut(YoutubePlaylistImportProgress),
) -> Result<YoutubePlaylistImportSummary> {
    if !is_supported_youtube_playlist_url(&options.url) {
        bail!("not a supported YouTube playlist URL: {}", options.url);
    }

    let incoming_dir = data_dir
        .join("artifacts")
        .join("youtube")
        .join("_incoming_playlist")
        .join(sha256_hex(options.url.as_bytes()));
    if incoming_dir.exists() {
        fs::remove_dir_all(&incoming_dir)
            .with_context(|| format!("clearing {}", incoming_dir.display()))?;
    }
    fs::create_dir_all(&incoming_dir)
        .with_context(|| format!("creating {}", incoming_dir.display()))?;

    emit_playlist_progress(progress, "Reading YouTube collection", 0, 0);
    let metadata = fetch_playlist_metadata(runner, &options.url, &incoming_dir)?;
    let playlist_dir = data_dir
        .join("artifacts")
        .join("youtube")
        .join("playlists")
        .join(sanitize_path_component(&metadata.id));
    fs::create_dir_all(&playlist_dir)
        .with_context(|| format!("creating {}", playlist_dir.display()))?;
    let metadata_artifact_path = playlist_dir.join("metadata.json");
    fs::write(
        &metadata_artifact_path,
        serde_json::to_vec_pretty(&metadata.raw)?,
    )
    .with_context(|| format!("writing {}", metadata_artifact_path.display()))?;

    let collection_id = database.upsert_collection(&NewCollection {
        kind: youtube_collection_kind(&options.url).to_string(),
        source_id: Some(youtube_collection_source_id(&metadata, &options.url)),
        source_url: metadata
            .webpage_url
            .clone()
            .or_else(|| Some(options.url.clone())),
        title: metadata.title.clone(),
        author: metadata.author.clone(),
        metadata_json: metadata.raw.to_string(),
    })?;
    persist_youtube_collection_source_hints(database, collection_id, &metadata)?;

    let mut targets = Vec::new();
    let mut expanded_collection_urls = HashSet::new();
    emit_playlist_progress(
        progress,
        "Expanding YouTube collection",
        0,
        metadata.entries.len(),
    );
    collect_playlist_import_targets(
        runner,
        &incoming_dir,
        &options,
        &metadata.entries,
        &mut targets,
        &mut expanded_collection_urls,
        progress,
        0,
    )?;

    let mut statuses = Vec::new();
    emit_playlist_progress(progress, "Importing YouTube videos", 0, targets.len());
    for target in &targets {
        import_playlist_target(
            database,
            data_dir,
            runner,
            &options,
            collection_id,
            target,
            &mut statuses,
        )?;
        emit_playlist_progress(
            progress,
            "Importing YouTube videos",
            statuses.len(),
            targets.len(),
        );
    }

    let imported_count = statuses
        .iter()
        .filter(|status| status.error.is_none() && !status.skipped)
        .count();
    let skipped_count = statuses.iter().filter(|status| status.skipped).count();
    let failed_count = statuses
        .iter()
        .filter(|status| status.error.is_some())
        .count();

    Ok(YoutubePlaylistImportSummary {
        collection_id,
        title: metadata.title,
        imported_count,
        skipped_count,
        failed_count,
        videos: statuses,
        metadata_artifact_path: metadata_artifact_path.to_string_lossy().into_owned(),
    })
}

fn fetch_playlist_metadata<R: ToolRunner>(
    runner: &R,
    url: &str,
    incoming_dir: &Path,
) -> Result<YoutubePlaylistMetadata> {
    let args = yt_dlp_playlist_args(url);
    let output = runner
        .run("yt-dlp", &args, Some(incoming_dir))
        .with_context(|| {
            format!("yt-dlp failed while importing YouTube playlist metadata for {url}")
        })?;
    parse_playlist_metadata(&output.stdout)
}

fn emit_playlist_progress(
    progress: &mut dyn FnMut(YoutubePlaylistImportProgress),
    label: &str,
    completed: usize,
    total: usize,
) {
    progress(YoutubePlaylistImportProgress {
        label: label.to_string(),
        completed,
        total,
    });
}

#[allow(clippy::too_many_arguments)]
fn collect_playlist_import_targets<R: ToolRunner>(
    runner: &R,
    incoming_dir: &Path,
    options: &YoutubePlaylistImportOptions,
    entries: &[YoutubePlaylistEntry],
    targets: &mut Vec<YoutubePlaylistImportTarget>,
    expanded_collection_urls: &mut HashSet<String>,
    progress: &mut dyn FnMut(YoutubePlaylistImportProgress),
    depth: usize,
) -> Result<()> {
    const MAX_NESTED_PLAYLIST_DEPTH: usize = 3;

    for entry in entries {
        if options.limit.is_some_and(|limit| targets.len() >= limit) {
            break;
        }

        if is_supported_youtube_playlist_url(&entry.url) && depth < MAX_NESTED_PLAYLIST_DEPTH {
            if !expanded_collection_urls.insert(entry.url.clone()) {
                continue;
            }

            emit_playlist_progress(
                progress,
                "Expanding nested YouTube collection",
                expanded_collection_urls.len(),
                0,
            );

            match fetch_playlist_metadata(runner, &entry.url, incoming_dir) {
                Ok(metadata) => {
                    collect_playlist_import_targets(
                        runner,
                        incoming_dir,
                        options,
                        &metadata.entries,
                        targets,
                        expanded_collection_urls,
                        progress,
                        depth + 1,
                    )?;
                }
                Err(error) if is_canceled_import(&error) => return Err(error),
                Err(error) => targets.push(YoutubePlaylistImportTarget::FailedExpansion {
                    url: entry.url.clone(),
                    error: format!("{error:#}"),
                }),
            }
            continue;
        }

        targets.push(YoutubePlaylistImportTarget::Video(entry.clone()));
    }

    Ok(())
}

fn import_playlist_target<R: ToolRunner>(
    database: &mut Database,
    data_dir: &Path,
    runner: &R,
    options: &YoutubePlaylistImportOptions,
    collection_id: CollectionId,
    target: &YoutubePlaylistImportTarget,
    statuses: &mut Vec<PlaylistVideoImportStatus>,
) -> Result<()> {
    let position = statuses.len();
    let entry = match target {
        YoutubePlaylistImportTarget::Video(entry) => entry,
        YoutubePlaylistImportTarget::FailedExpansion { url, error } => {
            statuses.push(PlaylistVideoImportStatus {
                position,
                url: url.clone(),
                media_id: None,
                indexed: false,
                skipped: false,
                error: Some(error.clone()),
            });
            return Ok(());
        }
    };

    if !options.refresh {
        if let Some(entry_id) = &entry.id {
            if let Some(media_id) = database.find_media_by_source("youtube", entry_id)? {
                database.link_collection_item(collection_id, media_id, Some(position as i64))?;
                statuses.push(PlaylistVideoImportStatus {
                    position,
                    url: entry.url.clone(),
                    media_id: Some(media_id),
                    indexed: true,
                    skipped: true,
                    error: None,
                });
                return Ok(());
            }
        }
    }

    match import_youtube_video_with_runner(
        database,
        data_dir,
        runner,
        YoutubeImportOptions {
            url: entry.url.clone(),
            language: options.language.clone(),
            refresh: options.refresh,
        },
    ) {
        Ok(summary) => {
            database.link_collection_item(
                collection_id,
                summary.media_id,
                Some(position as i64),
            )?;
            statuses.push(PlaylistVideoImportStatus {
                position,
                url: entry.url.clone(),
                media_id: Some(summary.media_id),
                indexed: summary.indexed,
                skipped: false,
                error: None,
            });
        }
        Err(error) if is_canceled_import(&error) => return Err(error),
        Err(error) => statuses.push(PlaylistVideoImportStatus {
            position,
            url: entry.url.clone(),
            media_id: None,
            indexed: false,
            skipped: false,
            error: Some(format!("{error:#}")),
        }),
    }

    Ok(())
}

fn is_canceled_import(error: &anyhow::Error) -> bool {
    error.chain().any(|cause| {
        cause
            .downcast_ref::<ExternalToolError>()
            .is_some_and(|error| matches!(error, ExternalToolError::Canceled { .. }))
    })
}

pub fn import_youtube_video_with_runner<R: ToolRunner>(
    database: &mut Database,
    data_dir: &Path,
    runner: &R,
    options: YoutubeImportOptions,
) -> Result<YoutubeImportSummary> {
    if !is_supported_youtube_url(&options.url) {
        bail!("not a supported YouTube video URL: {}", options.url);
    }

    if !options.refresh {
        if let Some(video_id) = youtube_video_id_from_url(&options.url) {
            if let Some(summary) = existing_youtube_import_summary(database, data_dir, &video_id)? {
                return Ok(summary);
            }
        }
    }

    let incoming_dir = data_dir
        .join("artifacts")
        .join("youtube")
        .join("_incoming")
        .join(sha256_hex(options.url.as_bytes()));
    if incoming_dir.exists() {
        fs::remove_dir_all(&incoming_dir)
            .with_context(|| format!("clearing {}", incoming_dir.display()))?;
    }
    fs::create_dir_all(&incoming_dir)
        .with_context(|| format!("creating {}", incoming_dir.display()))?;

    let output_template = incoming_dir.join("%(id)s.%(ext)s");
    let args = yt_dlp_video_metadata_args(&options.url);
    let output = runner
        .run("yt-dlp", &args, Some(&incoming_dir))
        .context("yt-dlp failed while importing YouTube metadata")?;
    let metadata = parse_metadata(&output.stdout)?;
    let video_dir = data_dir
        .join("artifacts")
        .join("youtube")
        .join(sanitize_path_component(&metadata.id));
    let caption_dir = video_dir.join("captions");
    fs::create_dir_all(&caption_dir)
        .with_context(|| format!("creating {}", caption_dir.display()))?;

    let metadata_artifact_path = video_dir.join("metadata.json");
    fs::write(
        &metadata_artifact_path,
        serde_json::to_vec_pretty(&metadata.raw)?,
    )
    .with_context(|| format!("writing {}", metadata_artifact_path.display()))?;

    let media_id = database.upsert_media(&NewMediaItem {
        source_kind: "youtube".to_string(),
        source_id: Some(metadata.id.clone()),
        source_url: metadata
            .webpage_url
            .clone()
            .or_else(|| Some(options.url.clone())),
        canonical_url: Some(format!("https://www.youtube.com/watch?v={}", metadata.id)),
        local_path: None,
        content_hash: None,
        title: metadata.title.clone(),
        author: metadata.author.clone(),
        duration_ms: metadata.duration_ms,
        thumbnail_url: metadata.thumbnail_url.clone(),
        metadata_json: metadata.raw.to_string(),
    })?;
    persist_youtube_media_source_hints(database, media_id, &metadata)?;
    database.insert_artifact(
        Some(media_id),
        "yt_dlp_json",
        &metadata_artifact_path.to_string_lossy(),
        None,
    )?;

    let args = yt_dlp_video_caption_args(&options.url, &options.language, &output_template);
    runner
        .run("yt-dlp", &args, Some(&incoming_dir))
        .context("yt-dlp failed while importing YouTube captions")?;

    let candidates = discover_caption_candidates(&incoming_dir, &metadata.raw)?;
    let Some(candidate) = select_preferred_caption(&candidates, &options.language) else {
        return Ok(YoutubeImportSummary {
            media_id,
            track_id: None,
            cue_count: 0,
            segment_count: 0,
            indexed: false,
            metadata_artifact_path: metadata_artifact_path.to_string_lossy().into_owned(),
            caption_artifact_path: None,
        });
    };

    database.clear_media_tracks(media_id)?;

    let caption_artifact_path = caption_dir.join(format!(
        "{}.{}.{}",
        candidate.language,
        if candidate.is_auto { "auto" } else { "manual" },
        candidate.format
    ));
    fs::copy(&candidate.path, &caption_artifact_path).with_context(|| {
        format!(
            "copying caption artifact from {} to {}",
            candidate.path.display(),
            caption_artifact_path.display()
        )
    })?;
    let caption_bytes = fs::read(&caption_artifact_path)
        .with_context(|| format!("reading {}", caption_artifact_path.display()))?;
    let caption_hash = sha256_hex(&caption_bytes);
    let caption_input = String::from_utf8(caption_bytes).with_context(|| {
        format!(
            "caption artifact {} is not valid UTF-8",
            caption_artifact_path.display()
        )
    })?;
    let cues = parse_caption_by_extension(&caption_artifact_path, &caption_input)?;
    if cues.is_empty() {
        bail!(
            "selected caption artifact {} did not contain any parseable cues",
            caption_artifact_path.display()
        );
    }

    database.insert_artifact(
        Some(media_id),
        "caption_raw",
        &caption_artifact_path.to_string_lossy(),
        Some(&caption_hash),
    )?;
    let (track_id, persisted_cues) = database.insert_track_with_cues(
        &NewTextTrack {
            media_id,
            kind: if candidate.is_auto {
                "auto_captions".to_string()
            } else {
                "manual_captions".to_string()
            },
            language: Some(candidate.language.clone()),
            format: candidate.format.clone(),
            source_path: Some(caption_artifact_path.to_string_lossy().into_owned()),
            is_preferred: true,
            metadata_json: serde_json::json!({
                "importer": "yt-dlp",
                "requested_language": options.language,
                "auto": candidate.is_auto
            })
            .to_string(),
        },
        &cues,
    )?;
    let segments = build_segments(&persisted_cues, youtube_segment_options(candidate.is_auto));
    database.replace_segments(media_id, track_id, &segments)?;

    Ok(YoutubeImportSummary {
        media_id,
        track_id: Some(track_id),
        cue_count: cues.len(),
        segment_count: segments.len(),
        indexed: true,
        metadata_artifact_path: metadata_artifact_path.to_string_lossy().into_owned(),
        caption_artifact_path: Some(caption_artifact_path.to_string_lossy().into_owned()),
    })
}

fn existing_youtube_import_summary(
    database: &Database,
    data_dir: &Path,
    video_id: &str,
) -> Result<Option<YoutubeImportSummary>> {
    let Some(media_id) = database.find_media_by_source("youtube", video_id)? else {
        return Ok(None);
    };
    let Ok(document) = database.load_transcript(media_id) else {
        return Ok(None);
    };
    let segments = build_segments(
        &document.cues,
        youtube_segment_options(document.track.kind == "auto_captions"),
    );
    Ok(Some(YoutubeImportSummary {
        media_id,
        track_id: Some(document.track.id),
        cue_count: document.cues.len(),
        segment_count: segments.len(),
        indexed: true,
        metadata_artifact_path: data_dir
            .join("artifacts")
            .join("youtube")
            .join(sanitize_path_component(video_id))
            .join("metadata.json")
            .to_string_lossy()
            .into_owned(),
        caption_artifact_path: document.track.source_path,
    }))
}

fn youtube_segment_options(is_auto_caption: bool) -> SegmentOptions {
    SegmentOptions {
        deoverlap_rolling_captions: is_auto_caption,
        ..SegmentOptions::default()
    }
}

pub fn yt_dlp_video_metadata_args(url: &str) -> Vec<String> {
    vec![
        "--skip-download".to_string(),
        "--dump-json".to_string(),
        url.to_string(),
    ]
}

fn youtube_video_id_from_url(input: &str) -> Option<String> {
    let url = Url::parse(input).ok()?;
    let host = url.host_str()?.to_ascii_lowercase();
    if host == "youtu.be" {
        return first_non_empty_path_segment(&url);
    }
    if !(host == "youtube.com" || host.ends_with(".youtube.com")) {
        return None;
    }
    if url.path() == "/watch" {
        return url
            .query_pairs()
            .find_map(|(key, value)| (key == "v" && !value.is_empty()).then(|| value.to_string()));
    }
    if url.path().starts_with("/shorts/") || url.path().starts_with("/live/") {
        return url
            .path_segments()
            .and_then(|mut segments| segments.nth(1))
            .filter(|segment| !segment.is_empty())
            .map(str::to_string);
    }
    None
}

fn first_non_empty_path_segment(url: &Url) -> Option<String> {
    url.path_segments()?
        .find(|segment| !segment.is_empty())
        .map(str::to_string)
}

pub fn yt_dlp_video_caption_args(url: &str, language: &str, output_template: &Path) -> Vec<String> {
    vec![
        "--skip-download".to_string(),
        "--write-subs".to_string(),
        "--write-auto-subs".to_string(),
        "--sub-langs".to_string(),
        yt_dlp_language_selector(language),
        "--sub-format".to_string(),
        "vtt/srt/best".to_string(),
        "--output".to_string(),
        output_template.to_string_lossy().into_owned(),
        url.to_string(),
    ]
}

pub fn yt_dlp_video_args(url: &str, language: &str, output_template: &Path) -> Vec<String> {
    yt_dlp_video_caption_args(url, language, output_template)
}

pub fn yt_dlp_playlist_args(url: &str) -> Vec<String> {
    vec![
        "--flat-playlist".to_string(),
        "--dump-single-json".to_string(),
        "--skip-download".to_string(),
        url.to_string(),
    ]
}

fn yt_dlp_language_selector(language: &str) -> String {
    if language == "en" {
        "en.*".to_string()
    } else {
        language.to_string()
    }
}

fn parse_metadata(stdout: &str) -> Result<YoutubeMetadata> {
    let json_line = stdout
        .lines()
        .rev()
        .find(|line| line.trim_start().starts_with('{'))
        .context("yt-dlp did not emit JSON metadata")?;
    parse_metadata_value(serde_json::from_str(json_line).context("parsing yt-dlp metadata JSON")?)
}

fn parse_metadata_value(raw: Value) -> Result<YoutubeMetadata> {
    let id = raw
        .get("id")
        .and_then(Value::as_str)
        .context("yt-dlp metadata did not contain an id")?
        .to_string();
    let title = raw
        .get("title")
        .and_then(Value::as_str)
        .unwrap_or(&id)
        .to_string();
    let author = raw
        .get("uploader")
        .or_else(|| raw.get("channel"))
        .and_then(Value::as_str)
        .map(str::to_string);
    let webpage_url = raw
        .get("webpage_url")
        .or_else(|| raw.get("original_url"))
        .and_then(Value::as_str)
        .map(str::to_string);
    let duration_ms = raw
        .get("duration")
        .and_then(Value::as_f64)
        .map(|seconds| TimeMs((seconds * 1000.0).round() as i64));
    let thumbnail_url = raw
        .get("thumbnail")
        .and_then(Value::as_str)
        .map(str::to_string);

    Ok(YoutubeMetadata {
        id,
        title,
        author,
        webpage_url,
        duration_ms,
        thumbnail_url,
        raw,
    })
}

fn persist_youtube_media_source_hints(
    database: &Database,
    media_id: MediaId,
    metadata: &YoutubeMetadata,
) -> Result<()> {
    for candidate in youtube_source_identity_candidates(
        &metadata.raw,
        metadata.author.as_deref(),
        "media",
        Some(media_id.0.to_string()),
    ) {
        database.upsert_metadata_source_identity_for_media(
            media_id,
            &candidate.label,
            &candidate.scope_kind,
            candidate.scope_id.as_deref(),
            candidate.confidence,
            candidate.metadata_json,
        )?;
    }
    Ok(())
}

fn persist_youtube_collection_source_hints(
    database: &Database,
    collection_id: CollectionId,
    metadata: &YoutubePlaylistMetadata,
) -> Result<()> {
    for candidate in youtube_source_identity_candidates(
        &metadata.raw,
        metadata.author.as_deref(),
        "collection",
        Some(collection_id.0.to_string()),
    ) {
        database.upsert_metadata_source_identity_for_collection(
            collection_id,
            &candidate.label,
            &candidate.scope_kind,
            candidate.scope_id.as_deref(),
            candidate.confidence,
            candidate.metadata_json,
        )?;
    }
    Ok(())
}

#[derive(Debug, Clone)]
struct YoutubeSourceIdentityCandidate {
    label: String,
    scope_kind: String,
    scope_id: Option<String>,
    confidence: f32,
    metadata_json: String,
}

fn youtube_source_identity_candidates(
    raw: &Value,
    fallback_author: Option<&str>,
    fallback_scope_kind: &str,
    fallback_scope_id: Option<String>,
) -> Vec<YoutubeSourceIdentityCandidate> {
    let mut labels = Vec::new();
    for key in ["uploader", "channel", "channel_name", "creator", "author"] {
        if let Some(label) = raw.get(key).and_then(Value::as_str).map(str::trim) {
            if !label.is_empty() && !labels.iter().any(|existing: &String| existing == label) {
                labels.push(label.to_string());
            }
        }
    }
    if let Some(label) = fallback_author
        .map(str::trim)
        .filter(|value| !value.is_empty())
    {
        if !labels.iter().any(|existing| existing == label) {
            labels.push(label.to_string());
        }
    }

    let channel_scope_id = raw
        .get("channel_id")
        .or_else(|| raw.get("uploader_id"))
        .and_then(Value::as_str)
        .map(str::trim)
        .filter(|value| !value.is_empty())
        .map(str::to_string);
    let (scope_kind, scope_id, confidence) = if let Some(scope_id) = channel_scope_id {
        ("channel".to_string(), Some(scope_id), 0.60)
    } else {
        (fallback_scope_kind.to_string(), fallback_scope_id, 0.50)
    };

    labels
        .into_iter()
        .map(|label| YoutubeSourceIdentityCandidate {
            metadata_json: serde_json::json!({
                "source": "youtube_metadata",
                "label": label,
                "scope_kind": scope_kind,
                "scope_id": scope_id,
                "timestamp_speaker_truth": false
            })
            .to_string(),
            label,
            scope_kind: scope_kind.clone(),
            scope_id: scope_id.clone(),
            confidence,
        })
        .collect()
}

fn parse_playlist_metadata(stdout: &str) -> Result<YoutubePlaylistMetadata> {
    let json_line = stdout
        .lines()
        .rev()
        .find(|line| line.trim_start().starts_with('{'))
        .context("yt-dlp did not emit playlist JSON metadata")?;
    parse_playlist_metadata_value(
        serde_json::from_str(json_line).context("parsing yt-dlp playlist metadata JSON")?,
    )
}

fn parse_playlist_metadata_value(raw: Value) -> Result<YoutubePlaylistMetadata> {
    let id = raw
        .get("id")
        .or_else(|| raw.get("playlist_id"))
        .and_then(Value::as_str)
        .context("yt-dlp playlist metadata did not contain an id")?
        .to_string();
    let title = raw
        .get("title")
        .and_then(Value::as_str)
        .unwrap_or(&id)
        .to_string();
    let author = raw
        .get("uploader")
        .or_else(|| raw.get("channel"))
        .and_then(Value::as_str)
        .map(str::to_string);
    let webpage_url = raw
        .get("webpage_url")
        .or_else(|| raw.get("original_url"))
        .and_then(Value::as_str)
        .map(str::to_string);
    let entries = raw
        .get("entries")
        .and_then(Value::as_array)
        .context("yt-dlp playlist metadata did not contain entries")?
        .iter()
        .filter_map(parse_playlist_entry)
        .collect::<Vec<_>>();

    Ok(YoutubePlaylistMetadata {
        id,
        title,
        author,
        webpage_url,
        entries,
        raw,
    })
}

fn parse_playlist_entry(entry: &Value) -> Option<YoutubePlaylistEntry> {
    let id = entry
        .get("id")
        .and_then(Value::as_str)
        .or_else(|| {
            entry
                .get("url")
                .and_then(Value::as_str)
                .filter(|url| !url.starts_with("http"))
        })
        .map(str::to_string);
    let explicit_url = entry
        .get("webpage_url")
        .or_else(|| entry.get("original_url"))
        .and_then(Value::as_str)
        .or_else(|| {
            entry
                .get("url")
                .and_then(Value::as_str)
                .filter(|url| url.starts_with("http"))
        })
        .map(str::to_string);
    let url = explicit_url.or_else(|| id.as_deref().map(youtube_entry_url_from_id))?;

    Some(YoutubePlaylistEntry { id, url })
}

fn youtube_entry_url_from_id(id: &str) -> String {
    if id.to_ascii_uppercase().starts_with("PL") {
        format!("https://www.youtube.com/playlist?list={id}")
    } else {
        format!("https://www.youtube.com/watch?v={id}")
    }
}

fn discover_caption_candidates(
    incoming_dir: &Path,
    metadata: &Value,
) -> Result<Vec<CaptionCandidate>> {
    let mut candidates = Vec::new();
    let mut known_auto_by_language = HashMap::new();
    collect_known_languages(
        metadata.get("automatic_captions"),
        true,
        &mut known_auto_by_language,
    );
    collect_known_languages(
        metadata.get("subtitles"),
        false,
        &mut known_auto_by_language,
    );

    for path in list_caption_files(incoming_dir)? {
        let Some(format) = path
            .extension()
            .and_then(|extension| extension.to_str())
            .map(|extension| extension.to_ascii_lowercase())
        else {
            continue;
        };
        let language = infer_caption_language(&path, metadata).unwrap_or_else(|| "und".to_string());
        let is_auto = known_auto_by_language
            .get(&language)
            .copied()
            .unwrap_or_else(|| infer_auto_from_filename(&path));
        candidates.push(CaptionCandidate {
            path,
            language,
            format,
            is_auto,
        });
    }

    Ok(candidates)
}

fn collect_known_languages(
    subtitles: Option<&Value>,
    is_auto: bool,
    known: &mut HashMap<String, bool>,
) {
    let Some(object) = subtitles.and_then(Value::as_object) else {
        return;
    };
    for language in object.keys() {
        known.entry(language.to_string()).or_insert(is_auto);
    }
}

fn list_caption_files(root: &Path) -> Result<Vec<PathBuf>> {
    let mut files = Vec::new();
    if !root.exists() {
        return Ok(files);
    }

    for entry in fs::read_dir(root).with_context(|| format!("reading {}", root.display()))? {
        let entry = entry?;
        let path = entry.path();
        if path.is_dir() {
            files.extend(list_caption_files(&path)?);
        } else if path
            .extension()
            .and_then(|extension| extension.to_str())
            .map(|extension| matches!(extension.to_ascii_lowercase().as_str(), "vtt" | "srt"))
            .unwrap_or(false)
        {
            files.push(path);
        }
    }

    Ok(files)
}

fn infer_caption_language(path: &Path, metadata: &Value) -> Option<String> {
    let filename = path.file_name()?.to_string_lossy();
    let mut known_languages = metadata_languages(metadata);
    known_languages.sort_by_key(|language| std::cmp::Reverse(language.len()));
    known_languages
        .into_iter()
        .find(|language| filename.contains(&format!(".{language}.")))
        .or_else(|| {
            filename
                .split('.')
                .rev()
                .nth(1)
                .filter(|part| {
                    part.chars()
                        .all(|ch| ch.is_ascii_alphanumeric() || ch == '-' || ch == '_')
                })
                .map(str::to_string)
        })
}

fn metadata_languages(metadata: &Value) -> Vec<String> {
    let mut languages = Vec::new();
    for key in ["requested_subtitles", "subtitles", "automatic_captions"] {
        if let Some(object) = metadata.get(key).and_then(Value::as_object) {
            languages.extend(object.keys().cloned());
        }
    }
    languages.sort();
    languages.dedup();
    languages
}

fn infer_auto_from_filename(path: &Path) -> bool {
    path.file_name()
        .map(|name| name.to_string_lossy().to_ascii_lowercase())
        .is_some_and(|name| name.contains(".auto.") || name.contains("automatic"))
}

fn select_preferred_caption(
    candidates: &[CaptionCandidate],
    requested_language: &str,
) -> Option<CaptionCandidate> {
    let mut ranked = candidates.to_vec();
    ranked.sort_by_key(|candidate| {
        (
            language_rank(&candidate.language, requested_language),
            candidate.is_auto,
            format_rank(&candidate.format),
            candidate.path.to_string_lossy().to_string(),
        )
    });
    ranked
        .into_iter()
        .find(|candidate| language_rank(&candidate.language, requested_language) < 100)
}

fn language_rank(language: &str, requested_language: &str) -> u8 {
    if language == requested_language {
        return 0;
    }

    if requested_language == "en" {
        return match language {
            "en-US" => 1,
            "en-GB" => 2,
            other if other.starts_with("en-") || other.starts_with("en_") => 3,
            _ => 100,
        };
    }

    if language.starts_with(&format!("{requested_language}-"))
        || language.starts_with(&format!("{requested_language}_"))
    {
        1
    } else {
        100
    }
}

fn format_rank(format: &str) -> u8 {
    match format {
        "vtt" => 0,
        "srt" => 1,
        _ => 10,
    }
}

fn sanitize_path_component(input: &str) -> String {
    let sanitized = input
        .chars()
        .map(|ch| {
            if ch.is_ascii_alphanumeric() || ch == '-' || ch == '_' {
                ch
            } else {
                '_'
            }
        })
        .collect::<String>();
    if sanitized.is_empty() {
        "unknown".to_string()
    } else {
        sanitized
    }
}

fn sha256_hex(bytes: &[u8]) -> String {
    let digest = Sha256::digest(bytes);
    digest.iter().map(|byte| format!("{byte:02x}")).collect()
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::external_tool::{ExternalToolError, ToolOutput};
    use fim_core::CueDraft;
    use fim_query::{QueryMode, SearchOptions};
    use std::cell::RefCell;
    use std::collections::VecDeque;

    struct FakeRunner {
        calls: RefCell<Vec<Vec<String>>>,
        stdout: String,
        caption_name: Option<String>,
        caption_body: String,
    }

    struct FakeResponse {
        stdout: String,
        caption_name: Option<String>,
        caption_body: String,
    }

    struct SequentialFakeRunner {
        calls: RefCell<Vec<Vec<String>>>,
        responses: RefCell<VecDeque<FakeResponse>>,
    }

    struct PanicRunner;

    struct CancelAfterFirstCallRunner {
        calls: RefCell<usize>,
        stdout: String,
    }

    impl ToolRunner for PanicRunner {
        fn run(
            &self,
            program: &str,
            _args: &[String],
            _working_dir: Option<&Path>,
        ) -> Result<ToolOutput, ExternalToolError> {
            panic!("unexpected external tool call: {program}");
        }
    }

    impl ToolRunner for CancelAfterFirstCallRunner {
        fn run(
            &self,
            program: &str,
            _args: &[String],
            _working_dir: Option<&Path>,
        ) -> Result<ToolOutput, ExternalToolError> {
            let mut calls = self.calls.borrow_mut();
            *calls += 1;
            if *calls == 1 {
                Ok(ToolOutput {
                    status: 0,
                    stdout: self.stdout.clone(),
                    stderr: String::new(),
                })
            } else {
                Err(ExternalToolError::Canceled {
                    program: program.to_string(),
                })
            }
        }
    }

    impl ToolRunner for SequentialFakeRunner {
        fn run(
            &self,
            _program: &str,
            args: &[String],
            _working_dir: Option<&Path>,
        ) -> Result<ToolOutput, ExternalToolError> {
            self.calls.borrow_mut().push(args.to_vec());
            let response = self
                .responses
                .borrow_mut()
                .pop_front()
                .expect("missing fake response");
            if let (Some(caption_name), Some(output_index)) = (
                &response.caption_name,
                args.iter()
                    .position(|arg| arg == "--output")
                    .map(|index| index + 1),
            ) {
                let output_template = PathBuf::from(&args[output_index]);
                let caption_path = output_template
                    .parent()
                    .expect("output template parent")
                    .join(caption_name);
                fs::write(caption_path, &response.caption_body).unwrap();
            }

            Ok(ToolOutput {
                status: 0,
                stdout: response.stdout,
                stderr: String::new(),
            })
        }
    }

    impl ToolRunner for FakeRunner {
        fn run(
            &self,
            _program: &str,
            args: &[String],
            _working_dir: Option<&Path>,
        ) -> Result<ToolOutput, ExternalToolError> {
            self.calls.borrow_mut().push(args.to_vec());
            if let (Some(caption_name), Some(output_index)) = (
                &self.caption_name,
                args.iter()
                    .position(|arg| arg == "--output")
                    .map(|index| index + 1),
            ) {
                let output_template = PathBuf::from(&args[output_index]);
                let caption_path = output_template
                    .parent()
                    .expect("output template parent")
                    .join(caption_name);
                fs::write(caption_path, &self.caption_body).unwrap();
            }

            Ok(ToolOutput {
                status: 0,
                stdout: self.stdout.clone(),
                stderr: String::new(),
            })
        }
    }

    #[test]
    fn builds_safe_yt_dlp_argument_vectors() {
        let metadata_args = yt_dlp_video_metadata_args("https://www.youtube.com/watch?v=abc123");

        assert_eq!(metadata_args[0], "--skip-download");
        assert!(metadata_args.contains(&"--dump-json".to_string()));
        assert!(!metadata_args.contains(&"--write-subs".to_string()));
        assert_eq!(
            metadata_args.last().unwrap(),
            "https://www.youtube.com/watch?v=abc123"
        );

        let caption_args = yt_dlp_video_caption_args(
            "https://www.youtube.com/watch?v=abc123",
            "en",
            Path::new("/tmp/%(id)s.%(ext)s"),
        );

        assert_eq!(caption_args[0], "--skip-download");
        assert!(caption_args.contains(&"--write-subs".to_string()));
        assert!(caption_args.contains(&"--write-auto-subs".to_string()));
        assert!(caption_args.contains(&"en.*".to_string()));
        assert!(!caption_args.contains(&"--dump-json".to_string()));
        assert_eq!(
            caption_args.last().unwrap(),
            "https://www.youtube.com/watch?v=abc123"
        );
    }

    #[test]
    fn builds_safe_playlist_argument_vector() {
        let args = yt_dlp_playlist_args("https://www.youtube.com/playlist?list=PL123");

        assert_eq!(args[0], "--flat-playlist");
        assert!(args.contains(&"--dump-single-json".to_string()));
        assert_eq!(
            args.last().unwrap(),
            "https://www.youtube.com/playlist?list=PL123"
        );
    }

    #[test]
    fn detects_supported_youtube_video_urls() {
        assert!(is_supported_youtube_url(
            "https://www.youtube.com/watch?v=abc123"
        ));
        assert!(is_supported_youtube_url("https://youtu.be/abc123"));
        assert!(!is_supported_youtube_url(
            "https://www.youtube.com/playlist?list=PL123"
        ));
        assert!(!is_supported_youtube_url(
            "https://example.com/watch?v=abc123"
        ));
        assert_eq!(
            youtube_video_id_from_url("https://www.youtube.com/watch?v=abc123&feature=share"),
            Some("abc123".to_string())
        );
        assert_eq!(
            youtube_video_id_from_url("https://youtu.be/abc123"),
            Some("abc123".to_string())
        );
        assert_eq!(
            youtube_video_id_from_url("https://www.youtube.com/shorts/abc123"),
            Some("abc123".to_string())
        );
    }

    #[test]
    fn detects_supported_youtube_playlist_urls() {
        assert!(is_supported_youtube_playlist_url(
            "https://www.youtube.com/playlist?list=PL123"
        ));
        assert!(is_supported_youtube_playlist_url(
            "https://www.youtube.com/watch?list=PL123"
        ));
        assert!(is_supported_youtube_playlist_url(
            "https://www.youtube.com/@A9Videos/courses"
        ));
        assert!(!is_supported_youtube_playlist_url(
            "https://www.youtube.com/watch?v=abc123&list=PL123"
        ));
        assert!(!is_supported_youtube_playlist_url(
            "https://youtu.be/abc123"
        ));
    }

    #[test]
    fn imports_youtube_caption_with_fake_runner_and_searches_it() {
        let mut database = Database::open_in_memory().unwrap();
        let data_dir = tempfile::tempdir().unwrap();
        let metadata = serde_json::json!({
            "id": "abc123",
            "title": "Rollback Talk",
            "uploader": "Example Channel",
            "channel_id": "UC-example",
            "webpage_url": "https://www.youtube.com/watch?v=abc123",
            "duration": 10.0,
            "subtitles": {
                "en": [{"ext": "vtt"}]
            }
        });
        let runner = FakeRunner {
            calls: RefCell::new(Vec::new()),
            stdout: metadata.to_string(),
            caption_name: Some("abc123.en.vtt".to_string()),
            caption_body: "WEBVTT\n\n00:00:01.000 --> 00:00:03.000\nRollback\n\n00:00:03.000 --> 00:00:05.000\nnetworking works.\n".to_string(),
        };

        let summary = import_youtube_video_with_runner(
            &mut database,
            data_dir.path(),
            &runner,
            YoutubeImportOptions {
                url: "https://www.youtube.com/watch?v=abc123".to_string(),
                language: "en".to_string(),
                refresh: false,
            },
        )
        .unwrap();

        assert!(summary.indexed);
        assert_eq!(summary.cue_count, 2);
        assert!(summary
            .caption_artifact_path
            .unwrap()
            .ends_with("en.manual.vtt"));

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
        assert_eq!(results[0].title, "Rollback Talk");
        assert_eq!(
            results[0].open_url.as_deref(),
            Some("https://www.youtube.com/watch?v=abc123&t=1s")
        );
        let source_match = database
            .media_source_match(summary.media_id, &["Example Channel".to_string()])
            .unwrap()
            .unwrap();
        assert_eq!(source_match.source, "media_hint");
        assert_eq!(source_match.matched_label, "Example Channel");
        assert_eq!(source_match.confidence, 0.6);
        assert_eq!(runner.calls.borrow().len(), 2);
    }

    #[test]
    fn imports_youtube_auto_caption_with_rolling_text_deoverlapped() {
        let mut database = Database::open_in_memory().unwrap();
        let data_dir = tempfile::tempdir().unwrap();
        let metadata = serde_json::json!({
            "id": "auto123",
            "title": "Auto Caption Talk",
            "uploader": "Example Channel",
            "webpage_url": "https://www.youtube.com/watch?v=auto123",
            "duration": 12.0,
            "automatic_captions": {
                "en": [{"ext": "vtt"}]
            }
        });
        let runner = FakeRunner {
            calls: RefCell::new(Vec::new()),
            stdout: metadata.to_string(),
            caption_name: Some("auto123.en.auto.vtt".to_string()),
            caption_body: "WEBVTT\n\n00:00:01.000 --> 00:00:03.000\nfaster red black tree people tried for example bjarne and\n\n00:00:03.000 --> 00:00:04.000\npeople tried for example bjarne and\n\n00:00:04.000 --> 00:00:06.000\npeople tried for example bjarne and bunch of his colleagues\n".to_string(),
        };

        let summary = import_youtube_video_with_runner(
            &mut database,
            data_dir.path(),
            &runner,
            YoutubeImportOptions {
                url: "https://www.youtube.com/watch?v=auto123".to_string(),
                language: "en".to_string(),
                refresh: false,
            },
        )
        .unwrap();

        assert!(summary.indexed);
        assert!(summary
            .caption_artifact_path
            .unwrap()
            .ends_with("en.auto.vtt"));
        let results = database
            .search(&SearchOptions {
                query: "bjarne".to_string(),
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
        assert_eq!(results[0].title, "Auto Caption Talk");
        assert_eq!(results[0].snippet.matches("bjarne").count(), 1);
        assert!(!results[0]
            .snippet
            .contains("bjarne]] and people tried for example"));
    }

    #[test]
    fn skips_existing_indexed_youtube_video_without_refresh() {
        let mut database = Database::open_in_memory().unwrap();
        let data_dir = tempfile::tempdir().unwrap();
        let media_id = database
            .upsert_media(&NewMediaItem {
                source_kind: "youtube".to_string(),
                source_id: Some("abc123".to_string()),
                source_url: Some("https://www.youtube.com/watch?v=abc123".to_string()),
                canonical_url: Some("https://www.youtube.com/watch?v=abc123".to_string()),
                local_path: None,
                content_hash: None,
                title: "Already Indexed".to_string(),
                author: Some("Example Channel".to_string()),
                duration_ms: Some(TimeMs(5_000)),
                thumbnail_url: None,
                metadata_json: "{}".to_string(),
            })
            .unwrap();
        let cues = vec![CueDraft {
            start_ms: TimeMs(1_000),
            end_ms: TimeMs(3_000),
            text: "existing caption".to_string(),
            raw_text: "existing caption".to_string(),
        }];
        let (track_id, persisted) = database
            .insert_track_with_cues(
                &NewTextTrack {
                    media_id,
                    kind: "auto_captions".to_string(),
                    language: Some("en".to_string()),
                    format: "vtt".to_string(),
                    source_path: Some(
                        data_dir
                            .path()
                            .join("artifacts/youtube/abc123/captions/en.auto.vtt")
                            .to_string_lossy()
                            .into_owned(),
                    ),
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

        let summary = import_youtube_video_with_runner(
            &mut database,
            data_dir.path(),
            &PanicRunner,
            YoutubeImportOptions {
                url: "https://www.youtube.com/watch?v=abc123".to_string(),
                language: "en".to_string(),
                refresh: false,
            },
        )
        .unwrap();

        assert_eq!(summary.media_id, media_id);
        assert_eq!(summary.track_id, Some(track_id));
        assert_eq!(summary.cue_count, 1);
        assert_eq!(summary.segment_count, segments.len());
        assert!(summary.indexed);
    }

    #[test]
    fn creates_unindexed_media_when_no_caption_artifact_is_available() {
        let mut database = Database::open_in_memory().unwrap();
        let data_dir = tempfile::tempdir().unwrap();
        let metadata = serde_json::json!({
            "id": "abc123",
            "title": "No Captions",
            "webpage_url": "https://www.youtube.com/watch?v=abc123"
        });
        let runner = FakeRunner {
            calls: RefCell::new(Vec::new()),
            stdout: metadata.to_string(),
            caption_name: None,
            caption_body: String::new(),
        };

        let summary = import_youtube_video_with_runner(
            &mut database,
            data_dir.path(),
            &runner,
            YoutubeImportOptions {
                url: "https://www.youtube.com/watch?v=abc123".to_string(),
                language: "en".to_string(),
                refresh: false,
            },
        )
        .unwrap();

        assert!(!summary.indexed);
        assert_eq!(summary.track_id, None);
        assert_eq!(database.list_media().unwrap().len(), 1);
    }

    #[test]
    fn imports_playlist_links_collection_and_searches_with_scope() {
        let mut database = Database::open_in_memory().unwrap();
        let data_dir = tempfile::tempdir().unwrap();
        let playlist_metadata = serde_json::json!({
            "id": "PL123",
            "title": "Netcode Playlist",
            "webpage_url": "https://www.youtube.com/playlist?list=PL123",
            "entries": [
                {"id": "video1", "title": "First"},
                {"id": "video2", "title": "Second"}
            ]
        });
        let video1_metadata = serde_json::json!({
            "id": "video1",
            "title": "Rollback Talk",
            "webpage_url": "https://www.youtube.com/watch?v=video1",
            "subtitles": {"en": [{"ext": "vtt"}]}
        });
        let video2_metadata = serde_json::json!({
            "id": "video2",
            "title": "Prediction Talk",
            "webpage_url": "https://www.youtube.com/watch?v=video2",
            "subtitles": {"en": [{"ext": "vtt"}]}
        });
        let runner = SequentialFakeRunner {
            calls: RefCell::new(Vec::new()),
            responses: RefCell::new(VecDeque::from(vec![
                FakeResponse {
                    stdout: playlist_metadata.to_string(),
                    caption_name: None,
                    caption_body: String::new(),
                },
                FakeResponse {
                    stdout: video1_metadata.to_string(),
                    caption_name: None,
                    caption_body: String::new(),
                },
                FakeResponse {
                    stdout: String::new(),
                    caption_name: Some("video1.en.vtt".to_string()),
                    caption_body: "WEBVTT\n\n00:00:01.000 --> 00:00:03.000\nrollback networking.\n"
                        .to_string(),
                },
                FakeResponse {
                    stdout: video2_metadata.to_string(),
                    caption_name: None,
                    caption_body: String::new(),
                },
                FakeResponse {
                    stdout: String::new(),
                    caption_name: Some("video2.en.vtt".to_string()),
                    caption_body: "WEBVTT\n\n00:00:02.000 --> 00:00:04.000\nprediction works.\n"
                        .to_string(),
                },
            ])),
        };

        let summary = import_youtube_playlist_with_runner(
            &mut database,
            data_dir.path(),
            &runner,
            YoutubePlaylistImportOptions {
                url: "https://www.youtube.com/playlist?list=PL123".to_string(),
                language: "en".to_string(),
                refresh: false,
                limit: Some(2),
            },
        )
        .unwrap();

        assert_eq!(summary.title, "Netcode Playlist");
        assert_eq!(summary.imported_count, 2);
        assert_eq!(summary.failed_count, 0);
        assert_eq!(summary.videos.len(), 2);
        assert_eq!(
            database.list_collections().unwrap()[0].id,
            summary.collection_id
        );

        let scoped = database
            .search(&SearchOptions {
                query: "rollback".to_string(),
                mode: QueryMode::Auto,
                semantic_profile: None,
                explain: false,
                offline: true,
                media_id: None,
                collection_id: Some(summary.collection_id.0),
                limit: 10,
            })
            .unwrap();
        assert_eq!(scoped.len(), 1);
        assert_eq!(scoped[0].title, "Rollback Talk");
        assert!(scoped[0]
            .collection_titles
            .contains(&"Netcode Playlist".to_string()));
    }

    #[test]
    fn imports_channel_courses_by_expanding_nested_playlists() {
        let mut database = Database::open_in_memory().unwrap();
        let data_dir = tempfile::tempdir().unwrap();
        let courses_metadata = serde_json::json!({
            "id": "UC123",
            "title": "Example Channel - Courses",
            "webpage_url": "https://www.youtube.com/@Example/courses",
            "entries": [
                {
                    "id": "PLCOURSE1",
                    "title": "Course One",
                    "url": "https://www.youtube.com/playlist?list=PLCOURSE1",
                    "ie_key": "YoutubeTab"
                }
            ]
        });
        let course_metadata = serde_json::json!({
            "id": "PLCOURSE1",
            "title": "Course One",
            "webpage_url": "https://www.youtube.com/playlist?list=PLCOURSE1",
            "entries": [
                {
                    "id": "video1",
                    "title": "Course One Part 1",
                    "url": "https://www.youtube.com/watch?v=video1",
                    "ie_key": "Youtube"
                }
            ]
        });
        let video_metadata = serde_json::json!({
            "id": "video1",
            "title": "Course One Part 1",
            "webpage_url": "https://www.youtube.com/watch?v=video1",
            "subtitles": {"en": [{"ext": "vtt"}]}
        });
        let runner = SequentialFakeRunner {
            calls: RefCell::new(Vec::new()),
            responses: RefCell::new(VecDeque::from(vec![
                FakeResponse {
                    stdout: courses_metadata.to_string(),
                    caption_name: None,
                    caption_body: String::new(),
                },
                FakeResponse {
                    stdout: course_metadata.to_string(),
                    caption_name: None,
                    caption_body: String::new(),
                },
                FakeResponse {
                    stdout: video_metadata.to_string(),
                    caption_name: None,
                    caption_body: String::new(),
                },
                FakeResponse {
                    stdout: String::new(),
                    caption_name: Some("video1.en.vtt".to_string()),
                    caption_body: "WEBVTT\n\n00:00:01.000 --> 00:00:03.000\ncourse material.\n"
                        .to_string(),
                },
            ])),
        };

        let mut progress_updates = Vec::new();
        let summary = import_youtube_playlist_with_runner_and_progress(
            &mut database,
            data_dir.path(),
            &runner,
            YoutubePlaylistImportOptions {
                url: "https://www.youtube.com/@Example/courses".to_string(),
                language: "en".to_string(),
                refresh: false,
                limit: None,
            },
            &mut |progress| progress_updates.push(progress),
        )
        .unwrap();

        assert_eq!(summary.title, "Example Channel - Courses");
        assert_eq!(summary.imported_count, 1);
        assert_eq!(summary.failed_count, 0);
        assert_eq!(
            summary.videos[0].url,
            "https://www.youtube.com/watch?v=video1"
        );
        assert_eq!(
            database.list_collections().unwrap()[0].kind,
            "youtube_channel"
        );
        assert_eq!(runner.calls.borrow().len(), 4);
        assert_eq!(
            runner.calls.borrow()[1].last().unwrap(),
            "https://www.youtube.com/playlist?list=PLCOURSE1"
        );
        assert!(progress_updates.contains(&YoutubePlaylistImportProgress {
            label: "Importing YouTube videos".to_string(),
            completed: 0,
            total: 1,
        }));
        assert!(progress_updates.contains(&YoutubePlaylistImportProgress {
            label: "Importing YouTube videos".to_string(),
            completed: 1,
            total: 1,
        }));
    }

    #[test]
    fn playlist_import_propagates_cancellation() {
        let mut database = Database::open_in_memory().unwrap();
        let data_dir = tempfile::tempdir().unwrap();
        let playlist_metadata = serde_json::json!({
            "id": "PL123",
            "title": "Netcode Playlist",
            "webpage_url": "https://www.youtube.com/playlist?list=PL123",
            "entries": [
                {"id": "video1", "title": "First"},
                {"id": "video2", "title": "Second"}
            ]
        });
        let runner = CancelAfterFirstCallRunner {
            calls: RefCell::new(0),
            stdout: playlist_metadata.to_string(),
        };

        let error = import_youtube_playlist_with_runner(
            &mut database,
            data_dir.path(),
            &runner,
            YoutubePlaylistImportOptions {
                url: "https://www.youtube.com/playlist?list=PL123".to_string(),
                language: "en".to_string(),
                refresh: false,
                limit: None,
            },
        )
        .unwrap_err();

        assert!(is_canceled_import(&error));
        assert_eq!(*runner.calls.borrow(), 2);
    }

    #[test]
    fn playlist_import_without_limit_imports_all_entries() {
        let mut database = Database::open_in_memory().unwrap();
        let data_dir = tempfile::tempdir().unwrap();
        let playlist_metadata = serde_json::json!({
            "id": "PL123",
            "title": "Full Playlist",
            "webpage_url": "https://www.youtube.com/playlist?list=PL123",
            "entries": [
                {"id": "video1", "title": "First"},
                {"id": "video2", "title": "Second"},
                {"id": "video3", "title": "Third"}
            ]
        });
        let video1_metadata = serde_json::json!({
            "id": "video1",
            "title": "First",
            "webpage_url": "https://www.youtube.com/watch?v=video1"
        });
        let video2_metadata = serde_json::json!({
            "id": "video2",
            "title": "Second",
            "webpage_url": "https://www.youtube.com/watch?v=video2"
        });
        let video3_metadata = serde_json::json!({
            "id": "video3",
            "title": "Third",
            "webpage_url": "https://www.youtube.com/watch?v=video3"
        });
        let runner = SequentialFakeRunner {
            calls: RefCell::new(Vec::new()),
            responses: RefCell::new(VecDeque::from(vec![
                FakeResponse {
                    stdout: playlist_metadata.to_string(),
                    caption_name: None,
                    caption_body: String::new(),
                },
                FakeResponse {
                    stdout: video1_metadata.to_string(),
                    caption_name: None,
                    caption_body: String::new(),
                },
                FakeResponse {
                    stdout: String::new(),
                    caption_name: None,
                    caption_body: String::new(),
                },
                FakeResponse {
                    stdout: video2_metadata.to_string(),
                    caption_name: None,
                    caption_body: String::new(),
                },
                FakeResponse {
                    stdout: String::new(),
                    caption_name: None,
                    caption_body: String::new(),
                },
                FakeResponse {
                    stdout: video3_metadata.to_string(),
                    caption_name: None,
                    caption_body: String::new(),
                },
                FakeResponse {
                    stdout: String::new(),
                    caption_name: None,
                    caption_body: String::new(),
                },
            ])),
        };

        let summary = import_youtube_playlist_with_runner(
            &mut database,
            data_dir.path(),
            &runner,
            YoutubePlaylistImportOptions {
                url: "https://www.youtube.com/playlist?list=PL123".to_string(),
                language: "en".to_string(),
                refresh: false,
                limit: None,
            },
        )
        .unwrap();

        assert_eq!(summary.imported_count, 3);
        assert_eq!(summary.failed_count, 0);
        assert_eq!(summary.videos.len(), 3);
        assert_eq!(database.list_media().unwrap().len(), 3);
        assert_eq!(runner.calls.borrow().len(), 7);
        assert_eq!(
            summary
                .videos
                .iter()
                .map(|video| video.position)
                .collect::<Vec<_>>(),
            vec![0, 1, 2]
        );
    }

    #[test]
    fn playlist_import_skips_existing_video_without_refresh() {
        let mut database = Database::open_in_memory().unwrap();
        let data_dir = tempfile::tempdir().unwrap();
        let existing_media = database
            .upsert_media(&NewMediaItem {
                source_kind: "youtube".to_string(),
                source_id: Some("video1".to_string()),
                source_url: Some("https://www.youtube.com/watch?v=video1".to_string()),
                canonical_url: None,
                local_path: None,
                content_hash: None,
                title: "Existing".to_string(),
                author: None,
                duration_ms: None,
                thumbnail_url: None,
                metadata_json: "{}".to_string(),
            })
            .unwrap();
        let playlist_metadata = serde_json::json!({
            "id": "PL123",
            "title": "Netcode Playlist",
            "entries": [{"id": "video1", "title": "First"}]
        });
        let runner = SequentialFakeRunner {
            calls: RefCell::new(Vec::new()),
            responses: RefCell::new(VecDeque::from(vec![FakeResponse {
                stdout: playlist_metadata.to_string(),
                caption_name: None,
                caption_body: String::new(),
            }])),
        };

        let summary = import_youtube_playlist_with_runner(
            &mut database,
            data_dir.path(),
            &runner,
            YoutubePlaylistImportOptions {
                url: "https://www.youtube.com/playlist?list=PL123".to_string(),
                language: "en".to_string(),
                refresh: false,
                limit: None,
            },
        )
        .unwrap();

        assert_eq!(summary.imported_count, 0);
        assert_eq!(summary.skipped_count, 1);
        assert_eq!(summary.videos[0].media_id, Some(existing_media));
        assert_eq!(runner.calls.borrow().len(), 1);
    }
}
