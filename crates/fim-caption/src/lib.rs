pub mod normalize;
pub mod segment;
pub mod srt;
pub mod vtt;

use fim_core::CueDraft;
use std::path::Path;
use thiserror::Error;

pub use normalize::{normalize_display_text, normalize_search_text, strip_caption_markup};
pub use segment::{build_segments, SegmentOptions, SEGMENTER_VERSION};
pub use srt::parse_srt;
pub use vtt::{parse_vtt, vtt_voice_tag_speaker};

#[derive(Debug, Error)]
pub enum CaptionError {
    #[error("unsupported caption format: {0}")]
    UnsupportedFormat(String),
    #[error("caption parse failed at line {line}: {message}")]
    Parse { line: usize, message: String },
    #[error(transparent)]
    Time(#[from] fim_core::TimeParseError),
}

pub fn parse_caption_by_extension(path: &Path, input: &str) -> Result<Vec<CueDraft>, CaptionError> {
    match path
        .extension()
        .and_then(|extension| extension.to_str())
        .map(|extension| extension.to_ascii_lowercase())
        .as_deref()
    {
        Some("vtt") => parse_vtt(input),
        Some("srt") => parse_srt(input),
        Some(other) => Err(CaptionError::UnsupportedFormat(other.to_string())),
        None => Err(CaptionError::UnsupportedFormat("<none>".to_string())),
    }
}

pub fn caption_format_for_path(path: &Path) -> Result<&'static str, CaptionError> {
    match path
        .extension()
        .and_then(|extension| extension.to_str())
        .map(|extension| extension.to_ascii_lowercase())
        .as_deref()
    {
        Some("vtt") => Ok("vtt"),
        Some("srt") => Ok("srt"),
        Some(other) => Err(CaptionError::UnsupportedFormat(other.to_string())),
        None => Err(CaptionError::UnsupportedFormat("<none>".to_string())),
    }
}
