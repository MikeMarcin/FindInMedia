use crate::normalize::{normalize_display_text, strip_caption_markup};
use crate::CaptionError;
use fim_core::{CueDraft, TimeMs};

pub fn parse_vtt(input: &str) -> Result<Vec<CueDraft>, CaptionError> {
    let input = input.trim_start_matches('\u{FEFF}').replace("\r\n", "\n");
    let mut cues = Vec::new();
    let mut line_offset = 1;

    for block in input.split("\n\n") {
        let block = block.trim_matches('\n');
        if block.trim().is_empty() {
            line_offset += 1;
            continue;
        }

        let lines: Vec<&str> = block.lines().collect();
        let first = lines.first().map(|line| line.trim()).unwrap_or_default();

        if first.starts_with("WEBVTT")
            || first.starts_with("NOTE")
            || first == "STYLE"
            || first == "REGION"
        {
            line_offset += lines.len() + 1;
            continue;
        }

        if let Some((timing_index, timing_line)) = lines
            .iter()
            .enumerate()
            .find(|(_, line)| line.contains("-->"))
        {
            let (start_ms, end_ms) = parse_timing_line(timing_line, line_offset + timing_index)?;
            let raw_text = lines
                .iter()
                .skip(timing_index + 1)
                .copied()
                .collect::<Vec<_>>()
                .join("\n");
            let text = normalize_display_text(&strip_caption_markup(&raw_text));

            if !text.is_empty() {
                cues.push(CueDraft {
                    start_ms,
                    end_ms,
                    text,
                    raw_text,
                });
            }
        }

        line_offset += lines.len() + 1;
    }

    Ok(cues)
}

pub fn vtt_voice_tag_speaker(raw_text: &str) -> Option<String> {
    let lower = raw_text.to_ascii_lowercase();
    let start = lower.find("<v")?;
    let marker_end = start + 2;
    let next = raw_text[marker_end..].chars().next()?;
    if !(next.is_whitespace() || next == '.' || next == '>') {
        return None;
    }

    let after_v = &raw_text[marker_end..];
    let end = after_v.find('>')?;
    let speaker = after_v[..end]
        .trim()
        .trim_start_matches('.')
        .trim()
        .to_string();
    (!speaker.is_empty()).then_some(speaker)
}

fn parse_timing_line(line: &str, line_number: usize) -> Result<(TimeMs, TimeMs), CaptionError> {
    let (start, end_with_settings) = line.split_once("-->").ok_or_else(|| CaptionError::Parse {
        line: line_number,
        message: "missing timing separator".to_string(),
    })?;
    let end = end_with_settings
        .split_whitespace()
        .next()
        .ok_or_else(|| CaptionError::Parse {
            line: line_number,
            message: "missing cue end timestamp".to_string(),
        })?;
    let start = TimeMs::parse_vtt(start.trim())?;
    let end = TimeMs::parse_vtt(end.trim())?;

    if end <= start {
        return Err(CaptionError::Parse {
            line: line_number,
            message: "cue end must be after cue start".to_string(),
        });
    }

    Ok((start, end))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_common_youtube_vtt() {
        let input = "WEBVTT\n\n00:00:01.000 --> 00:00:03.000 align:start position:0%\n<v Speaker>Rollback networking</v> lets the client predict.\n\n00:00:03.000 --> 00:00:05.000\nThen the server corrects mistakes.\n";
        let cues = parse_vtt(input).unwrap();

        assert_eq!(cues.len(), 2);
        assert_eq!(cues[0].start_ms, TimeMs(1000));
        assert_eq!(cues[0].end_ms, TimeMs(3000));
        assert_eq!(cues[0].text, "Rollback networking lets the client predict.");
        assert_eq!(cues[1].text, "Then the server corrects mistakes.");
    }

    #[test]
    fn supports_cue_identifier() {
        let input = "WEBVTT\n\ncue-1\n00:00:01.000 --> 00:00:02.000\nHello";
        let cues = parse_vtt(input).unwrap();

        assert_eq!(cues.len(), 1);
        assert_eq!(cues[0].text, "Hello");
    }

    #[test]
    fn extracts_common_voice_tag_speakers() {
        assert_eq!(
            vtt_voice_tag_speaker("<v Alex>hello</v>"),
            Some("Alex".to_string())
        );
        assert_eq!(
            vtt_voice_tag_speaker("<v.speaker-Alex>hello</v>"),
            Some("speaker-Alex".to_string())
        );
        assert_eq!(
            vtt_voice_tag_speaker("<v Alex Smith>hello</v>"),
            Some("Alex Smith".to_string())
        );
    }

    #[test]
    fn ignores_non_voice_markup() {
        assert_eq!(vtt_voice_tag_speaker("<video>hello</video>"), None);
        assert_eq!(vtt_voice_tag_speaker("<v>hello</v>"), None);
    }
}
