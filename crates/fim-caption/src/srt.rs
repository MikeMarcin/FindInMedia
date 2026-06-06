use crate::normalize::{normalize_display_text, strip_caption_markup};
use crate::CaptionError;
use fim_core::{CueDraft, TimeMs};

pub fn parse_srt(input: &str) -> Result<Vec<CueDraft>, CaptionError> {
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
        let timing_index = if lines
            .first()
            .map(|line| line.trim().chars().all(|ch| ch.is_ascii_digit()))
            .unwrap_or(false)
        {
            1
        } else {
            0
        };

        let timing_line = lines.get(timing_index).ok_or_else(|| CaptionError::Parse {
            line: line_offset,
            message: "missing SRT timing line".to_string(),
        })?;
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

        line_offset += lines.len() + 1;
    }

    Ok(cues)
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
    let start = TimeMs::parse_srt(start.trim())?;
    let end = TimeMs::parse_srt(end.trim())?;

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
    fn parses_multiline_srt() {
        let input = "1\n00:00:01,000 --> 00:00:03,500\nRollback\nnetworking\n\n2\n00:00:04,000 --> 00:00:05,000\nworks.";
        let cues = parse_srt(input).unwrap();

        assert_eq!(cues.len(), 2);
        assert_eq!(cues[0].start_ms, TimeMs(1000));
        assert_eq!(cues[0].end_ms, TimeMs(3500));
        assert_eq!(cues[0].text, "Rollback networking");
    }
}
