use serde::{Deserialize, Serialize};
use std::fmt;
use thiserror::Error;

#[derive(Debug, Clone, Copy, PartialEq, Eq, PartialOrd, Ord, Hash, Serialize, Deserialize)]
pub struct TimeMs(pub i64);

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
pub struct TimeRange {
    pub start: TimeMs,
    pub end: TimeMs,
}

#[derive(Debug, Error, PartialEq, Eq)]
pub enum TimeParseError {
    #[error("empty timestamp")]
    Empty,
    #[error("invalid timestamp: {0}")]
    Invalid(String),
    #[error("negative timestamps are not supported: {0}")]
    Negative(String),
}

impl TimeMs {
    pub fn new(value: i64) -> Result<Self, TimeParseError> {
        if value < 0 {
            Err(TimeParseError::Negative(value.to_string()))
        } else {
            Ok(Self(value))
        }
    }

    pub fn seconds_floor(self) -> i64 {
        self.0 / 1000
    }

    pub fn parse_vtt(input: &str) -> Result<Self, TimeParseError> {
        parse_timestamp(input.trim(), '.')
    }

    pub fn parse_srt(input: &str) -> Result<Self, TimeParseError> {
        parse_timestamp(input.trim(), ',')
    }

    pub fn parse_display(input: &str) -> Result<Self, TimeParseError> {
        let trimmed = input.trim();
        if trimmed.is_empty() {
            return Err(TimeParseError::Empty);
        }

        let parts: Vec<&str> = trimmed.split(':').collect();
        match parts.as_slice() {
            [minutes, seconds] => {
                let minutes = parse_i64_component(minutes, trimmed)?;
                let seconds = parse_i64_component(seconds, trimmed)?;
                Self::new((minutes * 60 + seconds) * 1000)
            }
            [hours, minutes, seconds] => {
                let hours = parse_i64_component(hours, trimmed)?;
                let minutes = parse_i64_component(minutes, trimmed)?;
                let seconds = parse_i64_component(seconds, trimmed)?;
                Self::new((hours * 3600 + minutes * 60 + seconds) * 1000)
            }
            _ => Err(TimeParseError::Invalid(trimmed.to_string())),
        }
    }

    pub fn format_display(self) -> String {
        let total_seconds = self.seconds_floor().max(0);
        let hours = total_seconds / 3600;
        let minutes = (total_seconds % 3600) / 60;
        let seconds = total_seconds % 60;
        if hours > 0 {
            format!("{hours:02}:{minutes:02}:{seconds:02}")
        } else {
            format!("{minutes:02}:{seconds:02}")
        }
    }

    pub fn format_vtt(self) -> String {
        format_exact(self, '.')
    }

    pub fn format_srt(self) -> String {
        format_exact(self, ',')
    }
}

impl fmt::Display for TimeMs {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{}", self.format_display())
    }
}

fn parse_timestamp(input: &str, millis_separator: char) -> Result<TimeMs, TimeParseError> {
    if input.is_empty() {
        return Err(TimeParseError::Empty);
    }
    if input.starts_with('-') {
        return Err(TimeParseError::Negative(input.to_string()));
    }

    let (clock, millis) = input
        .rsplit_once(millis_separator)
        .ok_or_else(|| TimeParseError::Invalid(input.to_string()))?;
    let millis = parse_millis(millis, input)?;
    let parts: Vec<&str> = clock.split(':').collect();

    let (hours, minutes, seconds) = match parts.as_slice() {
        [minutes, seconds] => (
            0,
            parse_i64_component(minutes, input)?,
            parse_i64_component(seconds, input)?,
        ),
        [hours, minutes, seconds] => (
            parse_i64_component(hours, input)?,
            parse_i64_component(minutes, input)?,
            parse_i64_component(seconds, input)?,
        ),
        _ => return Err(TimeParseError::Invalid(input.to_string())),
    };

    if minutes >= 60 || seconds >= 60 {
        return Err(TimeParseError::Invalid(input.to_string()));
    }

    TimeMs::new(((hours * 3600 + minutes * 60 + seconds) * 1000) + millis)
}

fn parse_i64_component(value: &str, original: &str) -> Result<i64, TimeParseError> {
    if value.is_empty() || !value.chars().all(|ch| ch.is_ascii_digit()) {
        return Err(TimeParseError::Invalid(original.to_string()));
    }
    value
        .parse::<i64>()
        .map_err(|_| TimeParseError::Invalid(original.to_string()))
}

fn parse_millis(value: &str, original: &str) -> Result<i64, TimeParseError> {
    if value.is_empty() || value.len() > 3 || !value.chars().all(|ch| ch.is_ascii_digit()) {
        return Err(TimeParseError::Invalid(original.to_string()));
    }
    let mut padded = value.to_string();
    while padded.len() < 3 {
        padded.push('0');
    }
    padded
        .parse::<i64>()
        .map_err(|_| TimeParseError::Invalid(original.to_string()))
}

fn format_exact(value: TimeMs, millis_separator: char) -> String {
    let value = value.0.max(0);
    let total_seconds = value / 1000;
    let millis = value % 1000;
    let hours = total_seconds / 3600;
    let minutes = (total_seconds % 3600) / 60;
    let seconds = total_seconds % 60;
    format!("{hours:02}:{minutes:02}:{seconds:02}{millis_separator}{millis:03}")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_vtt_timestamps() {
        assert_eq!(TimeMs::parse_vtt("00:00:01.234").unwrap(), TimeMs(1234));
        assert_eq!(
            TimeMs::parse_vtt("01:02:03.456").unwrap(),
            TimeMs(3_723_456)
        );
        assert_eq!(TimeMs::parse_vtt("01:02.003").unwrap(), TimeMs(62_003));
    }

    #[test]
    fn parses_srt_timestamps() {
        assert_eq!(TimeMs::parse_srt("00:01:02,003").unwrap(), TimeMs(62_003));
    }

    #[test]
    fn formats_display_timestamps() {
        assert_eq!(TimeMs(62_003).format_display(), "01:02");
        assert_eq!(TimeMs(3_723_456).format_display(), "01:02:03");
    }

    #[test]
    fn formats_export_timestamps() {
        assert_eq!(TimeMs(62_003).format_vtt(), "00:01:02.003");
        assert_eq!(TimeMs(62_003).format_srt(), "00:01:02,003");
    }
}
