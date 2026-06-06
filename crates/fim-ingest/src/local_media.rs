use crate::external_tool::{ExternalToolRunner, ToolRunner};
use anyhow::{bail, Context, Result};
use fim_caption::{build_segments, parse_vtt, SegmentOptions};
use fim_core::ImportSummary;
use fim_db::{Database, NewMediaItem, NewTextTrack};
use sha2::{Digest, Sha256};
use std::fs;
use std::path::{Path, PathBuf};

#[derive(Debug, Clone)]
pub struct ImportLocalMediaOptions {
    pub path: PathBuf,
    pub title: Option<String>,
    pub language: Option<String>,
    pub ffmpeg_command: String,
    pub whisper_command: String,
    pub whisper_model: PathBuf,
}

pub fn is_supported_media_path(path: &Path) -> bool {
    path.extension()
        .and_then(|extension| extension.to_str())
        .map(|extension| {
            matches!(
                extension.to_ascii_lowercase().as_str(),
                "mp3" | "mp4" | "m4a" | "mov" | "mkv" | "wav" | "webm" | "aac" | "flac" | "ogg"
            )
        })
        .unwrap_or(false)
}

pub fn import_local_media(
    database: &mut Database,
    data_dir: &Path,
    options: ImportLocalMediaOptions,
) -> Result<ImportSummary> {
    import_local_media_with_runner(database, data_dir, &ExternalToolRunner, options)
}

pub fn import_local_media_with_runner<R: ToolRunner>(
    database: &mut Database,
    data_dir: &Path,
    runner: &R,
    options: ImportLocalMediaOptions,
) -> Result<ImportSummary> {
    if !is_supported_media_path(&options.path) {
        bail!("unsupported local media file: {}", options.path.display());
    }
    if !options.whisper_model.exists() {
        bail!(
            "whisper model not found: {}",
            options.whisper_model.display()
        );
    }

    let media_bytes = fs::read(&options.path)
        .with_context(|| format!("reading media file {}", options.path.display()))?;
    let content_hash = sha256_hex(&media_bytes);
    let artifact_dir = data_dir
        .join("artifacts")
        .join("local_media")
        .join(&content_hash);
    fs::create_dir_all(&artifact_dir)
        .with_context(|| format!("creating {}", artifact_dir.display()))?;

    let audio_path = artifact_dir.join("audio.wav");
    let transcript_prefix = artifact_dir.join("asr");
    let transcript_path = artifact_dir.join("asr.vtt");
    let transcript_json_path = artifact_dir.join("asr.json");

    let ffmpeg_args = ffmpeg_extract_audio_args(&options.path, &audio_path);
    runner
        .run(&options.ffmpeg_command, &ffmpeg_args, None)
        .context("ffmpeg failed while extracting local media audio")?;

    let whisper_args = whisper_vtt_args(&options.whisper_model, &audio_path, &transcript_prefix);
    runner
        .run(&options.whisper_command, &whisper_args, Some(&artifact_dir))
        .context("whisper.cpp failed while transcribing local media")?;

    let asr_vtt = fs::read_to_string(&transcript_path)
        .with_context(|| format!("reading ASR VTT {}", transcript_path.display()))?;
    let asr_json = fs::read(&transcript_json_path)
        .with_context(|| format!("reading raw ASR JSON {}", transcript_json_path.display()))?;
    let cues = parse_vtt(&asr_vtt)?;
    if cues.is_empty() {
        bail!("ASR output did not contain any parseable cues");
    }

    let title = options
        .title
        .or_else(|| infer_title_from_path(&options.path))
        .unwrap_or_else(|| content_hash.clone());
    let duration_ms = cues.iter().map(|cue| cue.end_ms).max();
    let media_id = database.upsert_media(&NewMediaItem {
        source_kind: "local_file".to_string(),
        source_id: Some(content_hash.clone()),
        source_url: None,
        canonical_url: None,
        local_path: Some(options.path.to_string_lossy().into_owned()),
        content_hash: Some(content_hash.clone()),
        title,
        author: None,
        duration_ms,
        thumbnail_url: None,
        metadata_json: serde_json::json!({
            "importer": "local-media-asr",
            "whisper_command": options.whisper_command,
            "whisper_model": options.whisper_model.to_string_lossy()
        })
        .to_string(),
    })?;

    database.clear_media_tracks_by_kind(media_id, "asr")?;
    database.insert_artifact(
        Some(media_id),
        "audio_extract",
        &audio_path.to_string_lossy(),
        None,
    )?;
    database.insert_artifact(
        Some(media_id),
        "asr_output",
        &transcript_json_path.to_string_lossy(),
        Some(&sha256_hex(&asr_json)),
    )?;

    let (track_id, persisted_cues) = database.insert_track_with_cues(
        &NewTextTrack {
            media_id,
            kind: "asr".to_string(),
            language: options.language,
            format: "vtt".to_string(),
            source_path: Some(transcript_path.to_string_lossy().into_owned()),
            is_preferred: true,
            metadata_json: serde_json::json!({
                "transcriber": "whisper.cpp",
                "model": options.whisper_model.to_string_lossy()
            })
            .to_string(),
        },
        &cues,
    )?;
    let segments = build_segments(&persisted_cues, SegmentOptions::default());
    database.replace_segments(media_id, track_id, &segments)?;

    Ok(ImportSummary {
        media_id,
        track_id,
        cue_count: cues.len(),
        segment_count: segments.len(),
        indexed: true,
        artifact_path: transcript_path.to_string_lossy().into_owned(),
    })
}

pub fn ffmpeg_extract_audio_args(input: &Path, output: &Path) -> Vec<String> {
    vec![
        "-y".to_string(),
        "-i".to_string(),
        input.to_string_lossy().into_owned(),
        "-vn".to_string(),
        "-ac".to_string(),
        "1".to_string(),
        "-ar".to_string(),
        "16000".to_string(),
        "-f".to_string(),
        "wav".to_string(),
        output.to_string_lossy().into_owned(),
    ]
}

pub fn whisper_vtt_args(model: &Path, audio: &Path, output_prefix: &Path) -> Vec<String> {
    vec![
        "-m".to_string(),
        model.to_string_lossy().into_owned(),
        "-f".to_string(),
        audio.to_string_lossy().into_owned(),
        "-ovtt".to_string(),
        "-oj".to_string(),
        "-of".to_string(),
        output_prefix.to_string_lossy().into_owned(),
    ]
}

fn infer_title_from_path(path: &Path) -> Option<String> {
    path.file_stem()
        .and_then(|stem| stem.to_str())
        .map(|stem| stem.replace(['_', '-'], " "))
}

fn sha256_hex(bytes: &[u8]) -> String {
    let digest = Sha256::digest(bytes);
    digest.iter().map(|byte| format!("{byte:02x}")).collect()
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::external_tool::{ExternalToolError, ToolOutput};
    use fim_query::{QueryMode, SearchOptions};
    use std::cell::RefCell;

    struct FakeRunner {
        calls: RefCell<Vec<(String, Vec<String>)>>,
    }

    impl ToolRunner for FakeRunner {
        fn run(
            &self,
            program: &str,
            args: &[String],
            _working_dir: Option<&Path>,
        ) -> Result<ToolOutput, ExternalToolError> {
            self.calls
                .borrow_mut()
                .push((program.to_string(), args.to_vec()));
            if program == "fake-ffmpeg" {
                let output = PathBuf::from(args.last().expect("ffmpeg output path"));
                fs::write(output, b"wav").unwrap();
            } else if program == "fake-whisper" {
                let prefix_index = args.iter().position(|arg| arg == "-of").unwrap() + 1;
                let output_prefix = PathBuf::from(&args[prefix_index]);
                let output = output_prefix.with_extension("vtt");
                fs::write(
                    output,
                    "WEBVTT\n\n00:00:01.000 --> 00:00:03.000\nrollback networking from audio.\n",
                )
                .unwrap();
                fs::write(
                    output_prefix.with_extension("json"),
                    r#"{"systeminfo":"fake whisper","transcription":[{"offsets":{"from":1000,"to":3000},"text":"rollback networking from audio."}]}"#,
                )
                .unwrap();
            }

            Ok(ToolOutput {
                status: 0,
                stdout: String::new(),
                stderr: String::new(),
            })
        }
    }

    #[test]
    fn builds_ffmpeg_and_whisper_argument_vectors() {
        assert_eq!(
            ffmpeg_extract_audio_args(Path::new("input.mp4"), Path::new("audio.wav")),
            vec![
                "-y",
                "-i",
                "input.mp4",
                "-vn",
                "-ac",
                "1",
                "-ar",
                "16000",
                "-f",
                "wav",
                "audio.wav"
            ]
        );
        assert_eq!(
            whisper_vtt_args(
                Path::new("ggml.bin"),
                Path::new("audio.wav"),
                Path::new("asr")
            ),
            vec![
                "-m",
                "ggml.bin",
                "-f",
                "audio.wav",
                "-ovtt",
                "-oj",
                "-of",
                "asr"
            ]
        );
    }

    #[test]
    fn imports_local_media_with_fake_asr_and_searches_it() {
        let mut database = Database::open_in_memory().unwrap();
        let data_dir = tempfile::tempdir().unwrap();
        let media_path = data_dir.path().join("video_without_captions.mp4");
        let model_path = data_dir.path().join("ggml-model.bin");
        fs::write(&media_path, b"media").unwrap();
        fs::write(&model_path, b"model").unwrap();
        let runner = FakeRunner {
            calls: RefCell::new(Vec::new()),
        };

        let summary = import_local_media_with_runner(
            &mut database,
            data_dir.path(),
            &runner,
            ImportLocalMediaOptions {
                path: media_path.clone(),
                title: Some("Local Talk".to_string()),
                language: Some("en".to_string()),
                ffmpeg_command: "fake-ffmpeg".to_string(),
                whisper_command: "fake-whisper".to_string(),
                whisper_model: model_path,
            },
        )
        .unwrap();

        assert!(summary.indexed);
        assert_eq!(summary.cue_count, 1);
        assert!(summary.artifact_path.ends_with("asr.vtt"));
        let asr_json_path = PathBuf::from(&summary.artifact_path).with_extension("json");
        assert!(asr_json_path.exists());
        assert_eq!(runner.calls.borrow().len(), 2);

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
        assert_eq!(results[0].title, "Local Talk");
    }
}
