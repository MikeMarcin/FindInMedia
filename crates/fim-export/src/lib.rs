use anyhow::{bail, Context, Result};
use fim_core::{PersistedCue, TimeMs, TranscriptDocument};
use std::io::Write;
use std::process::{Command, Stdio};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum TranscriptFormat {
    Markdown,
    Text,
    Json,
    Vtt,
    Srt,
}

impl TranscriptFormat {
    fn supports_cleanup(self) -> bool {
        matches!(self, Self::Markdown | Self::Text)
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct CleanupRequest {
    pub input: String,
    pub format: TranscriptFormat,
    pub media_title: String,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct CleanupResponse {
    pub text: String,
    pub provider: String,
    pub model: Option<String>,
}

pub trait TranscriptCleanupProvider {
    fn cleanup(&self, input: CleanupRequest) -> Result<CleanupResponse>;
}

#[derive(Debug, Clone)]
pub struct CommandTranscriptCleanupProvider {
    program: String,
    args: Vec<String>,
    model: Option<String>,
}

impl CommandTranscriptCleanupProvider {
    pub fn new(program: String, args: Vec<String>, model: Option<String>) -> Self {
        Self {
            program,
            args,
            model,
        }
    }
}

impl TranscriptCleanupProvider for CommandTranscriptCleanupProvider {
    fn cleanup(&self, input: CleanupRequest) -> Result<CleanupResponse> {
        let mut child = Command::new(&self.program)
            .args(&self.args)
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .stderr(Stdio::piped())
            .spawn()
            .with_context(|| format!("spawning cleanup command {}", self.program))?;

        let mut stdin = child
            .stdin
            .take()
            .context("opening cleanup command stdin")?;
        stdin
            .write_all(input.input.as_bytes())
            .context("writing transcript to cleanup command")?;
        drop(stdin);

        let output = child
            .wait_with_output()
            .context("waiting for cleanup command")?;
        if !output.status.success() {
            bail!(
                "cleanup command failed with status {}{}",
                output.status,
                format_stderr(&output.stderr)
            );
        }

        let text =
            String::from_utf8(output.stdout).context("cleanup command output was not UTF-8")?;
        if text.trim().is_empty() {
            bail!("cleanup command returned empty output");
        }

        Ok(CleanupResponse {
            text,
            provider: "local-command".to_string(),
            model: self.model.clone(),
        })
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
struct Paragraph {
    start_ms: TimeMs,
    end_ms: TimeMs,
    text: String,
}

pub fn render_transcript(
    document: &TranscriptDocument,
    format: TranscriptFormat,
) -> Result<String> {
    match format {
        TranscriptFormat::Markdown => Ok(render_markdown(document)),
        TranscriptFormat::Text => Ok(render_text(document)),
        TranscriptFormat::Json => Ok(serde_json::to_string_pretty(document)?),
        TranscriptFormat::Vtt => Ok(render_vtt(document)),
        TranscriptFormat::Srt => Ok(render_srt(document)),
    }
}

pub fn render_transcript_with_cleanup(
    document: &TranscriptDocument,
    format: TranscriptFormat,
    provider: &dyn TranscriptCleanupProvider,
) -> Result<CleanupResponse> {
    if !format.supports_cleanup() {
        bail!("AI cleanup is only supported for markdown and text transcript exports");
    }

    let input = render_transcript(document, format)?;
    provider.cleanup(CleanupRequest {
        input,
        format,
        media_title: document.media.title.clone(),
    })
}

fn render_markdown(document: &TranscriptDocument) -> String {
    let mut output = String::new();
    output.push_str(&format!("# {}\n\n", document.media.title));
    if let Some(source_url) = &document.media.source_url {
        output.push_str(&format!("Source: {source_url}  \n"));
    }
    if let Some(author) = &document.media.author {
        output.push_str(&format!("Author: {author}  \n"));
    }
    if let Some(duration_ms) = document.media.duration_ms {
        output.push_str(&format!("Duration: {}  \n", duration_ms.format_display()));
    }
    output.push_str("\n## Transcript\n\n");

    for paragraph in build_paragraphs(&document.cues) {
        output.push_str(&format!(
            "[{}] {}\n\n",
            paragraph.start_ms.format_display(),
            paragraph.text
        ));
    }

    output
}

fn render_text(document: &TranscriptDocument) -> String {
    let mut output = String::new();
    output.push_str(&document.media.title);
    output.push_str("\n\n");

    for paragraph in build_paragraphs(&document.cues) {
        output.push_str(&format!(
            "[{}] {}\n\n",
            paragraph.start_ms.format_display(),
            paragraph.text
        ));
    }

    output
}

fn render_vtt(document: &TranscriptDocument) -> String {
    let mut output = String::from("WEBVTT\n\n");
    for cue in &document.cues {
        output.push_str(&format!(
            "{} --> {}\n{}\n\n",
            cue.start_ms.format_vtt(),
            cue.end_ms.format_vtt(),
            cue.text
        ));
    }
    output
}

fn render_srt(document: &TranscriptDocument) -> String {
    let mut output = String::new();
    for (index, cue) in document.cues.iter().enumerate() {
        output.push_str(&format!(
            "{}\n{} --> {}\n{}\n\n",
            index + 1,
            cue.start_ms.format_srt(),
            cue.end_ms.format_srt(),
            cue.text
        ));
    }
    output
}

fn build_paragraphs(cues: &[PersistedCue]) -> Vec<Paragraph> {
    let mut paragraphs = Vec::new();
    let mut current: Option<Paragraph> = None;

    for cue in cues {
        match &mut current {
            None => {
                current = Some(Paragraph {
                    start_ms: cue.start_ms,
                    end_ms: cue.end_ms,
                    text: cue.text.clone(),
                });
            }
            Some(paragraph) => {
                let gap_ms = cue.start_ms.0 - paragraph.end_ms.0;
                let paragraph_duration_ms = paragraph.end_ms.0 - paragraph.start_ms.0;
                let should_break = gap_ms > 1_200
                    || (paragraph.text.len() > 800
                        && ends_with_sentence_punctuation(&paragraph.text))
                    || paragraph_duration_ms > 60_000;

                if should_break {
                    paragraphs.push(paragraph.clone());
                    current = Some(Paragraph {
                        start_ms: cue.start_ms,
                        end_ms: cue.end_ms,
                        text: cue.text.clone(),
                    });
                } else {
                    paragraph.text.push(' ');
                    paragraph.text.push_str(&cue.text);
                    paragraph.end_ms = cue.end_ms;
                }
            }
        }
    }

    if let Some(paragraph) = current {
        paragraphs.push(paragraph);
    }

    paragraphs
}

fn ends_with_sentence_punctuation(text: &str) -> bool {
    text.trim_end()
        .chars()
        .next_back()
        .is_some_and(|ch| matches!(ch, '.' | '!' | '?' | ':' | ';'))
}

fn format_stderr(stderr: &[u8]) -> String {
    let stderr = String::from_utf8_lossy(stderr).trim().to_string();
    if stderr.is_empty() {
        String::new()
    } else {
        format!(": {stderr}")
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use fim_core::{
        CueId, MediaId, MediaSummary, PersistedCue, TextTrackSummary, TimeMs, TrackId,
        TranscriptDocument,
    };

    #[test]
    fn renders_markdown_transcript_with_timestamps() {
        let document = fixture_document();
        let rendered = render_transcript(&document, TranscriptFormat::Markdown).unwrap();

        assert!(rendered.contains("# Demo"));
        assert!(rendered.contains("[00:01] Rollback networking works."));
    }

    #[test]
    fn renders_vtt_export() {
        let document = fixture_document();
        let rendered = render_transcript(&document, TranscriptFormat::Vtt).unwrap();

        assert!(rendered.starts_with("WEBVTT"));
        assert!(rendered.contains("00:00:01.000 --> 00:00:02.000"));
    }

    #[test]
    fn cleanup_provider_receives_deterministic_markdown_export() {
        let document = fixture_document();
        let rendered =
            render_transcript_with_cleanup(&document, TranscriptFormat::Markdown, &FakeCleanup)
                .unwrap();

        assert_eq!(rendered.provider, "fake");
        assert_eq!(rendered.model, Some("fake-model".to_string()));
        assert!(rendered.text.contains("Cleaned rollback networking works."));
    }

    #[test]
    fn cleanup_rejects_timed_and_structured_exports() {
        let document = fixture_document();
        let error = render_transcript_with_cleanup(&document, TranscriptFormat::Vtt, &FakeCleanup)
            .unwrap_err()
            .to_string();

        assert!(error.contains("only supported for markdown and text"));
    }

    fn fixture_document() -> TranscriptDocument {
        TranscriptDocument {
            media: MediaSummary {
                id: MediaId(1),
                source_kind: "manual_caption".to_string(),
                source_url: Some("https://example.com".to_string()),
                title: "Demo".to_string(),
                author: None,
                duration_ms: Some(TimeMs(2_000)),
            },
            track: TextTrackSummary {
                id: TrackId(1),
                media_id: MediaId(1),
                kind: "manual_captions".to_string(),
                language: Some("en".to_string()),
                format: "vtt".to_string(),
                source_path: None,
            },
            cues: vec![PersistedCue {
                id: CueId(1),
                track_id: TrackId(1),
                position: 0,
                start_ms: TimeMs(1_000),
                end_ms: TimeMs(2_000),
                text: "Rollback networking works.".to_string(),
                raw_text: "Rollback networking works.".to_string(),
            }],
        }
    }

    struct FakeCleanup;

    impl TranscriptCleanupProvider for FakeCleanup {
        fn cleanup(&self, input: CleanupRequest) -> Result<CleanupResponse> {
            assert_eq!(input.format, TranscriptFormat::Markdown);
            assert_eq!(input.media_title, "Demo");
            assert!(input.input.contains("[00:01] Rollback networking works."));

            Ok(CleanupResponse {
                text: input.input.replace(
                    "Rollback networking works.",
                    "Cleaned rollback networking works.",
                ),
                provider: "fake".to_string(),
                model: Some("fake-model".to_string()),
            })
        }
    }
}
