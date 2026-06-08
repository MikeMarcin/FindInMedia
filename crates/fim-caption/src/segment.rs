use crate::normalize::normalize_search_text;
use fim_core::{PersistedCue, SegmentDraft};

pub const SEGMENTER_VERSION: &str = "fim-overlap-v1";

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct SegmentOptions {
    pub target_duration_ms: i64,
    pub max_duration_ms: i64,
    pub min_duration_ms: i64,
    pub target_chars: usize,
    pub max_chars: usize,
    pub overlap_cues: usize,
    pub overlap_ms: i64,
    pub deoverlap_rolling_captions: bool,
}

impl Default for SegmentOptions {
    fn default() -> Self {
        Self {
            target_duration_ms: 30_000,
            max_duration_ms: 45_000,
            min_duration_ms: 8_000,
            target_chars: 700,
            max_chars: 1_200,
            overlap_cues: 2,
            overlap_ms: 5_000,
            deoverlap_rolling_captions: false,
        }
    }
}

pub fn build_segments(cues: &[PersistedCue], options: SegmentOptions) -> Vec<SegmentDraft> {
    if cues.is_empty() {
        return Vec::new();
    }

    let mut segments = Vec::new();
    let mut start_index = 0;

    while start_index < cues.len() {
        let mut end_index = start_index;

        while end_index < cues.len() {
            let cue = &cues[end_index];
            let text = segment_text(&cues[start_index..=end_index], options);
            let duration = cue.end_ms.0 - cues[start_index].start_ms.0;
            let sentence_boundary = ends_with_sentence_punctuation(&cue.text);
            let should_stop = (duration >= options.min_duration_ms
                && (duration >= options.target_duration_ms || text.len() >= options.target_chars)
                && sentence_boundary)
                || duration >= options.max_duration_ms
                || text.len() >= options.max_chars
                || end_index + 1 == cues.len();

            if should_stop {
                break;
            }

            end_index += 1;
        }

        let text = segment_text(&cues[start_index..=end_index], options);

        segments.push(SegmentDraft {
            position: segments.len() as i64,
            start_ms: cues[start_index].start_ms,
            end_ms: cues[end_index].end_ms,
            normalized_text: normalize_search_text(&text),
            text,
            cue_start_id: cues[start_index].id,
            cue_end_id: cues[end_index].id,
            segmenter_version: SEGMENTER_VERSION.to_string(),
        });

        let next_after_end = end_index + 1;
        if next_after_end >= cues.len() {
            break;
        }

        let by_cue_overlap = if options.overlap_cues == 0 || end_index < options.overlap_cues {
            next_after_end
        } else {
            end_index + 1 - options.overlap_cues
        };
        let overlap_start_ms = cues[end_index].end_ms.0 - options.overlap_ms;
        let by_time_overlap = cues
            .iter()
            .enumerate()
            .skip(start_index + 1)
            .find(|(_, cue)| cue.start_ms.0 >= overlap_start_ms)
            .map(|(index, _)| index)
            .unwrap_or(next_after_end);

        start_index = by_cue_overlap.max(by_time_overlap).max(start_index + 1);
    }

    segments
}

fn ends_with_sentence_punctuation(text: &str) -> bool {
    text.trim_end()
        .chars()
        .next_back()
        .is_some_and(|ch| matches!(ch, '.' | '!' | '?' | ':' | ';'))
}

fn segment_text(cues: &[PersistedCue], options: SegmentOptions) -> String {
    if !options.deoverlap_rolling_captions {
        return cues
            .iter()
            .map(|cue| cue.text.as_str())
            .collect::<Vec<_>>()
            .join(" ");
    }

    let mut parts = Vec::new();
    let mut previous = "";
    for cue in cues {
        let suffix = rolling_caption_suffix(previous, &cue.text);
        if !suffix.is_empty() {
            parts.push(suffix);
        }
        previous = &cue.text;
    }
    parts.join(" ")
}

fn rolling_caption_suffix(previous: &str, current: &str) -> String {
    let previous_words = previous.split_whitespace().collect::<Vec<_>>();
    let current_words = current.split_whitespace().collect::<Vec<_>>();
    let max_overlap = previous_words.len().min(current_words.len());

    for overlap in (1..=max_overlap).rev() {
        let previous_suffix = &previous_words[previous_words.len() - overlap..];
        let current_prefix = &current_words[..overlap];
        if words_match(previous_suffix, current_prefix) {
            return current_words[overlap..].join(" ");
        }
    }

    current.to_string()
}

fn words_match(left: &[&str], right: &[&str]) -> bool {
    left.iter()
        .zip(right)
        .all(|(left, right)| left.eq_ignore_ascii_case(right))
}

#[cfg(test)]
mod tests {
    use super::*;
    use fim_core::{CueId, PersistedCue, TimeMs, TrackId};

    #[test]
    fn builds_overlapping_segments_that_cross_cue_boundaries() {
        let cues = (0..8)
            .map(|index| PersistedCue {
                id: CueId(index + 1),
                track_id: TrackId(1),
                position: index,
                start_ms: TimeMs(index * 4_000),
                end_ms: TimeMs((index + 1) * 4_000),
                text: match index {
                    1 => "rollback".to_string(),
                    2 => "networking is useful.".to_string(),
                    _ => format!("cue {index}."),
                },
                raw_text: String::new(),
            })
            .collect::<Vec<_>>();

        let options = SegmentOptions {
            target_duration_ms: 10_000,
            max_duration_ms: 12_000,
            min_duration_ms: 1_000,
            target_chars: 80,
            max_chars: 120,
            overlap_cues: 2,
            overlap_ms: 5_000,
            deoverlap_rolling_captions: false,
        };
        let segments = build_segments(&cues, options);

        assert!(segments
            .iter()
            .any(|segment| segment.normalized_text.contains("rollback networking")));
        assert!(segments.len() > 1);
    }

    #[test]
    fn deoverlaps_rolling_caption_cues_when_enabled() {
        let cues = [
            "faster red black tree people tried for example bjarne and",
            "people tried for example bjarne and",
            "people tried for example bjarne and bunch of his colleagues",
        ]
        .into_iter()
        .enumerate()
        .map(|(index, text)| PersistedCue {
            id: CueId(index as i64 + 1),
            track_id: TrackId(1),
            position: index as i64,
            start_ms: TimeMs(index as i64 * 1_000),
            end_ms: TimeMs(index as i64 * 1_000 + 1_000),
            text: text.to_string(),
            raw_text: text.to_string(),
        })
        .collect::<Vec<_>>();

        let options = SegmentOptions {
            min_duration_ms: 1_000,
            deoverlap_rolling_captions: true,
            ..SegmentOptions::default()
        };
        let segments = build_segments(&cues, options);

        assert_eq!(
            segments[0].text,
            "faster red black tree people tried for example bjarne and bunch of his colleagues"
        );
        assert_eq!(segments[0].text.matches("bjarne").count(), 1);
    }

    #[test]
    fn preserves_rolling_caption_repeats_when_disabled() {
        let cues = [
            "people tried for example bjarne and",
            "people tried for example bjarne and bunch",
        ]
        .into_iter()
        .enumerate()
        .map(|(index, text)| PersistedCue {
            id: CueId(index as i64 + 1),
            track_id: TrackId(1),
            position: index as i64,
            start_ms: TimeMs(index as i64 * 1_000),
            end_ms: TimeMs(index as i64 * 1_000 + 1_000),
            text: text.to_string(),
            raw_text: text.to_string(),
        })
        .collect::<Vec<_>>();

        let segments = build_segments(
            &cues,
            SegmentOptions {
                min_duration_ms: 1_000,
                ..SegmentOptions::default()
            },
        );

        assert_eq!(segments[0].text.matches("bjarne").count(), 2);
    }
}
