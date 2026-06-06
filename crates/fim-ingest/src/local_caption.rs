use anyhow::{bail, Context, Result};
use fim_caption::{
    build_segments, caption_format_for_path, parse_caption_by_extension, SegmentOptions,
};
use fim_core::{ImportSummary, TimeMs};
use fim_db::{Database, NewMediaItem, NewTextTrack};
use sha2::{Digest, Sha256};
use std::fs;
use std::path::{Path, PathBuf};

#[derive(Debug, Clone)]
pub struct ImportCaptionOptions {
    pub path: PathBuf,
    pub title: String,
    pub source_kind: Option<String>,
    pub source_url: Option<String>,
    pub language: Option<String>,
}

pub fn import_local_caption(
    database: &mut Database,
    data_dir: &Path,
    options: ImportCaptionOptions,
) -> Result<ImportSummary> {
    let input_bytes = fs::read(&options.path)
        .with_context(|| format!("reading caption file {}", options.path.display()))?;
    let input = String::from_utf8(input_bytes.clone())
        .with_context(|| format!("caption file {} is not valid UTF-8", options.path.display()))?;
    let format = caption_format_for_path(&options.path)?;
    let cues = parse_caption_by_extension(&options.path, &input)?;

    if cues.is_empty() {
        bail!("caption file did not contain any parseable cues");
    }

    let hash = sha256_hex(&input_bytes);
    let artifact_path = copy_caption_artifact(data_dir, &options.path, &hash)?;
    let duration_ms = cues.iter().map(|cue| cue.end_ms).max();
    let source_kind = options
        .source_kind
        .as_deref()
        .unwrap_or("manual_caption")
        .to_string();
    validate_local_caption_source_kind(&source_kind)?;

    let media_id = database.upsert_media(&NewMediaItem {
        source_kind: source_kind.clone(),
        source_id: Some(hash.clone()),
        source_url: options.source_url.clone(),
        canonical_url: options.source_url.clone(),
        local_path: Some(options.path.to_string_lossy().into_owned()),
        content_hash: Some(hash.clone()),
        title: options.title,
        author: None,
        duration_ms,
        thumbnail_url: None,
        metadata_json: serde_json::json!({
            "importer": "import-caption",
            "original_path": options.path.to_string_lossy(),
            "source_kind": source_kind
        })
        .to_string(),
    })?;

    database.clear_media_tracks(media_id)?;
    database.insert_artifact(
        Some(media_id),
        "caption_raw",
        &artifact_path.to_string_lossy(),
        Some(&hash),
    )?;

    let (track_id, persisted_cues) = database.insert_track_with_cues(
        &NewTextTrack {
            media_id,
            kind: "manual_captions".to_string(),
            language: options.language,
            format: format.to_string(),
            source_path: Some(artifact_path.to_string_lossy().into_owned()),
            is_preferred: true,
            metadata_json: "{}".to_string(),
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
        artifact_path: artifact_path.to_string_lossy().into_owned(),
    })
}

fn copy_caption_artifact(data_dir: &Path, source_path: &Path, hash: &str) -> Result<PathBuf> {
    let extension = source_path
        .extension()
        .and_then(|extension| extension.to_str())
        .unwrap_or("caption");
    let artifact_dir = data_dir.join("artifacts").join("manual_caption");
    fs::create_dir_all(&artifact_dir)
        .with_context(|| format!("creating artifact directory {}", artifact_dir.display()))?;

    let artifact_path = artifact_dir.join(format!("{hash}.{extension}"));
    fs::copy(source_path, &artifact_path).with_context(|| {
        format!(
            "copying caption artifact from {} to {}",
            source_path.display(),
            artifact_path.display()
        )
    })?;
    Ok(artifact_path)
}

fn sha256_hex(bytes: &[u8]) -> String {
    let digest = Sha256::digest(bytes);
    digest.iter().map(|byte| format!("{byte:02x}")).collect()
}

fn validate_local_caption_source_kind(source_kind: &str) -> Result<()> {
    match source_kind {
        "youtube" | "local_file" | "remote_media" | "manual_caption" => Ok(()),
        other => bail!("unsupported local caption source kind: {other}"),
    }
}

#[allow(dead_code)]
fn _duration_from_cues(cues: &[fim_core::CueDraft]) -> Option<TimeMs> {
    cues.iter().map(|cue| cue.end_ms).max()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn local_caption_source_kind_defaults_and_can_be_overridden() {
        let mut database = Database::open_in_memory().unwrap();
        let data_dir = tempfile::tempdir().unwrap();
        let caption_path = data_dir.path().join("source.vtt");
        let youtube_caption_path = data_dir.path().join("youtube-source.vtt");
        fs::write(
            &caption_path,
            "WEBVTT\n\n00:00:01.000 --> 00:00:03.000\nrollback networking\n",
        )
        .unwrap();
        fs::write(
            &youtube_caption_path,
            "WEBVTT\n\n00:00:04.000 --> 00:00:06.000\nyoutube source caption\n",
        )
        .unwrap();

        import_local_caption(
            &mut database,
            data_dir.path(),
            ImportCaptionOptions {
                path: caption_path.clone(),
                title: "Manual Caption".to_string(),
                source_kind: None,
                source_url: None,
                language: Some("en".to_string()),
            },
        )
        .unwrap();
        assert_eq!(
            database.list_media().unwrap()[0].source_kind,
            "manual_caption"
        );

        import_local_caption(
            &mut database,
            data_dir.path(),
            ImportCaptionOptions {
                path: youtube_caption_path,
                title: "YouTube Caption".to_string(),
                source_kind: Some("youtube".to_string()),
                source_url: Some("https://www.youtube.com/watch?v=demo".to_string()),
                language: Some("en".to_string()),
            },
        )
        .unwrap();

        let media = database.list_media().unwrap();
        assert!(media.iter().any(|item| item.source_kind == "youtube"));
    }
}
