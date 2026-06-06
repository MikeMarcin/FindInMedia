pub fn strip_caption_markup(input: &str) -> String {
    let mut output = String::with_capacity(input.len());
    let mut in_tag = false;

    for ch in input.chars() {
        match ch {
            '<' => in_tag = true,
            '>' if in_tag => in_tag = false,
            _ if !in_tag => output.push(ch),
            _ => {}
        }
    }

    output
}

pub fn normalize_display_text(input: &str) -> String {
    normalize_whitespace(&decode_basic_entities(input))
}

pub fn normalize_search_text(input: &str) -> String {
    let normalized_quotes = input
        .replace(['\u{2018}', '\u{2019}', '\u{201B}'], "'")
        .replace(['\u{201C}', '\u{201D}'], "\"")
        .replace(['\u{200B}', '\u{200C}', '\u{200D}', '\u{FEFF}'], "");
    normalize_whitespace(&normalized_quotes).to_lowercase()
}

fn normalize_whitespace(input: &str) -> String {
    input.split_whitespace().collect::<Vec<_>>().join(" ")
}

fn decode_basic_entities(input: &str) -> String {
    input
        .replace("&nbsp;", " ")
        .replace("&amp;", "&")
        .replace("&lt;", "<")
        .replace("&gt;", ">")
        .replace("&quot;", "\"")
        .replace("&#39;", "'")
        .replace("&apos;", "'")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn strips_webvtt_markup_and_normalizes_text() {
        let raw = "<v Speaker>Rollback&nbsp;<i>networking</i></v>\nworks";
        let stripped = strip_caption_markup(raw);
        assert_eq!(
            normalize_display_text(&stripped),
            "Rollback networking works"
        );
    }

    #[test]
    fn normalizes_search_text() {
        assert_eq!(
            normalize_search_text("Rollback \u{201C}Networking\u{201D}\nWorks"),
            "rollback \"networking\" works"
        );
    }
}
