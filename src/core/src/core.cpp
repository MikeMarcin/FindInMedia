#include "fim/core.hpp"

#include <algorithm>
#include <charconv>
#include <limits>

namespace fim {
namespace {
bool space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}
std::string_view trim(std::string_view s) {
    while (!s.empty() && space(s.front()))
        s.remove_prefix(1);
    while (!s.empty() && space(s.back()))
        s.remove_suffix(1);
    return s;
}
int number(std::string_view s) {
    int n{};
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), n);
    if (s.empty() || ec != std::errc{} || end != s.data() + s.size() || n < 0)
        throw Error("Invalid timestamp");
    return n;
}
std::string padded(std::int64_t n, std::size_t width) {
    auto s = std::to_string(n);
    if (s.size() < width)
        s.insert(0, width - s.size(), '0');
    return s;
}
void append_utf8(std::string &out, unsigned cp) {
    if (cp == 0 || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
        return;
    if (cp < 0x80)
        out += static_cast<char>(cp);
    else if (cp < 0x800) {
        out += static_cast<char>(0xc0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 63));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xe0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 63));
        out += static_cast<char>(0x80 | (cp & 63));
    } else {
        out += static_cast<char>(0xf0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 63));
        out += static_cast<char>(0x80 | ((cp >> 6) & 63));
        out += static_cast<char>(0x80 | (cp & 63));
    }
}
std::string quote(std::string_view s) {
    std::string out = "\"";
    for (char c : s) {
        out += c;
        if (c == '"')
            out += '"';
    }
    return out + '"';
}
} // namespace

Milliseconds parse_time(std::string_view text) {
    text = trim(text);
    const auto end = text.find_first_of(" \t");
    text = text.substr(0, end);
    const auto decimal = text.find_first_of(".,");
    if (decimal == std::string_view::npos || text.size() - decimal != 4)
        throw Error("Timestamp must have three decimal digits");
    const int ms = number(text.substr(decimal + 1));
    auto whole = text.substr(0, decimal);
    const auto first = whole.find(':');
    if (first == std::string_view::npos)
        throw Error("Invalid timestamp");
    const auto second = whole.find(':', first + 1);
    int hours{}, minutes{}, seconds{};
    if (second == std::string_view::npos) {
        minutes = number(whole.substr(0, first));
        seconds = number(whole.substr(first + 1));
    } else {
        hours = number(whole.substr(0, first));
        minutes = number(whole.substr(first + 1, second - first - 1));
        seconds = number(whole.substr(second + 1));
    }
    if (hours > 720 || minutes > 59 || seconds > 59)
        throw Error("Timestamp is out of range");
    return ((static_cast<Milliseconds>(hours) * 60 + minutes) * 60 + seconds) * 1000 + ms;
}

std::string timecode(Milliseconds time, bool milliseconds, char decimal) {
    time = std::max<Milliseconds>(0, time);
    const auto seconds = time / 1000;
    auto out = padded(seconds / 3600, 2) + ":" + padded(seconds / 60 % 60, 2) + ":" +
               padded(seconds % 60, 2);
    if (milliseconds)
        out += decimal + padded(time % 1000, 3);
    return out;
}

bool valid_utf8(std::string_view text) {
    for (std::size_t i = 0; i < text.size();) {
        const auto b = static_cast<unsigned char>(text[i++]);
        if (b < 128) {
            if (b == 0)
                return false;
            continue;
        }
        unsigned cp{}, count{}, minimum{};
        if (b >= 0xc2 && b <= 0xdf) {
            cp = b & 31;
            count = 1;
            minimum = 0x80;
        } else if (b >= 0xe0 && b <= 0xef) {
            cp = b & 15;
            count = 2;
            minimum = 0x800;
        } else if (b >= 0xf0 && b <= 0xf4) {
            cp = b & 7;
            count = 3;
            minimum = 0x10000;
        } else
            return false;
        if (i + count > text.size())
            return false;
        for (unsigned j = 0; j < count; ++j) {
            auto c = static_cast<unsigned char>(text[i++]);
            if ((c & 0xc0) != 0x80)
                return false;
            cp = (cp << 6) | (c & 63);
        }
        if (cp < minimum || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
            return false;
    }
    return true;
}

std::string clean_caption(std::string_view text) {
    std::string decoded;
    decoded.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        if (text[i] == '<') {
            const auto end = text.find('>', i);
            if (end != std::string_view::npos) {
                i = end + 1;
                continue;
            }
        }
        if (text[i] == '&') {
            const auto end = text.find(';', i + 1);
            if (end != std::string_view::npos && end - i <= 16) {
                auto entity = text.substr(i + 1, end - i - 1);
                std::string value;
                if (entity == "amp")
                    value = "&";
                else if (entity == "lt")
                    value = "<";
                else if (entity == "gt")
                    value = ">";
                else if (entity == "quot")
                    value = "\"";
                else if (entity == "apos" || entity == "#39")
                    value = "'";
                else if (entity == "nbsp")
                    value = " ";
                else if (entity.starts_with('#')) {
                    entity.remove_prefix(1);
                    int base = 10;
                    if (entity.starts_with('x') || entity.starts_with('X')) {
                        base = 16;
                        entity.remove_prefix(1);
                    }
                    unsigned cp{};
                    const auto [ptr, ec] =
                        std::from_chars(entity.data(), entity.data() + entity.size(), cp, base);
                    if (ec == std::errc{} && ptr == entity.data() + entity.size())
                        append_utf8(value, cp);
                }
                if (!value.empty()) {
                    decoded += value;
                    i = end + 1;
                    continue;
                }
            }
        }
        decoded += text[i++];
    }
    std::string out;
    bool pending_space{};
    for (std::size_t i = 0; i < decoded.size(); ++i) {
        char c = decoded[i];
        bool whitespace = space(c);
        if (static_cast<unsigned char>(c) == 0xc2 && i + 1 < decoded.size() &&
            static_cast<unsigned char>(decoded[i + 1]) == 0xa0) {
            whitespace = true;
            ++i;
        }
        if (whitespace) {
            pending_space = !out.empty();
            continue;
        }
        if (static_cast<unsigned char>(c) < 32)
            continue;
        if (pending_space)
            out += ' ';
        pending_space = false;
        out += c;
    }
    return out;
}

Track parse_captions(std::string_view bytes, CaptionFormat format) {
    if (bytes.size() > max_caption_bytes)
        throw Error("Caption exceeds the 32 MiB limit");
    if (!valid_utf8(bytes))
        throw Error("Captions must contain valid UTF-8 text");
    if (bytes.starts_with("\xef\xbb\xbf"))
        bytes.remove_prefix(3);
    std::vector<std::string_view> lines;
    for (std::size_t pos = 0; pos <= bytes.size();) {
        const auto end = bytes.find('\n', pos);
        if (lines.size() >= max_cues * 6)
            throw Error("Caption contains too many lines");
        lines.push_back(trim(
            bytes.substr(pos, end == std::string_view::npos ? bytes.size() - pos : end - pos)));
        if (end == std::string_view::npos)
            break;
        pos = end + 1;
    }
    if (format == CaptionFormat::vtt && (lines.empty() || !lines.front().starts_with("WEBVTT")))
        throw Error("A WebVTT file must begin with WEBVTT");
    Track track;
    std::size_t pos = format == CaptionFormat::vtt ? 1 : 0;
    while (pos < lines.size()) {
        if (lines[pos].empty()) {
            ++pos;
            continue;
        }
        const auto block_start = pos;
        while (pos < lines.size() && !lines[pos].empty())
            ++pos;
        const auto block_end = pos;
        if (format == CaptionFormat::vtt &&
            (lines[block_start].starts_with("NOTE") || lines[block_start] == "STYLE" ||
             lines[block_start] == "REGION"))
            continue;
        auto timing = block_start;
        if (lines[timing].find("-->") == std::string_view::npos && timing + 1 < block_end)
            ++timing;
        const auto arrow = lines[timing].find("-->");
        if (arrow == std::string_view::npos) {
            if (track.warnings.size() < 20)
                track.warnings.push_back("Skipped caption block at line " +
                                         std::to_string(block_start + 1));
            continue;
        }
        if (track.cues.size() >= max_cues)
            throw Error("Caption exceeds 200,000 cues");
        try {
            const auto start = parse_time(lines[timing].substr(0, arrow));
            const auto end = parse_time(lines[timing].substr(arrow + 3));
            if (end <= start)
                throw Error("Caption end must follow its start");
            std::string text;
            for (auto i = timing + 1; i < block_end; ++i) {
                if (text.size() + lines[i].size() + 1 > max_cue_bytes)
                    throw Error("Caption cue exceeds 16 KiB");
                if (!text.empty())
                    text += ' ';
                text += lines[i];
            }
            text = clean_caption(text);
            if (text.empty())
                continue;
            track.cues.push_back({0, start, end, std::move(text)});
        } catch (const Error &e) {
            if (track.warnings.size() < 20)
                track.warnings.push_back("Line " + std::to_string(timing + 1) + ": " + e.what());
        }
    }
    if (track.cues.empty())
        throw Error("No usable timestamped captions found");
    std::stable_sort(track.cues.begin(), track.cues.end(),
                     [](const Cue &a, const Cue &b) { return a.start_ms < b.start_ms; });
    for (std::size_t i = 0; i < track.cues.size(); ++i)
        track.cues[i].ordinal = static_cast<int>(i);
    return track;
}

std::vector<Passage> build_passages(const std::vector<Cue> &cues) {
    std::vector<Passage> passages;
    for (std::size_t start = 0; start < cues.size();) {
        Passage passage;
        auto end = start;
        while (end < cues.size()) {
            const auto &cue = cues[end];
            if (end > start && (end - start >= 24 || passage.text.size() + cue.text.size() > 4096 ||
                                cue.end_ms - cues[start].start_ms > 45'000 ||
                                cue.start_ms - cues[end - 1].end_ms > 15'000))
                break;
            if (!passage.text.empty())
                passage.text += ' ';
            const auto begin = passage.text.size();
            passage.text += cue.text;
            passage.spans.push_back({cue.ordinal, begin, passage.text.size()});
            ++end;
        }
        passages.push_back(std::move(passage));
        if (end == cues.size())
            break;
        // Overlap two cues, but always advance, including for a single long cue.
        start = std::max(start + 1, end > 2 ? end - 2 : end);
    }
    return passages;
}

bool caption_variants_eligible(std::string_view text, SearchMode mode) {
    text = trim(text);
    return mode != SearchMode::phrase && text.size() >= 3 && text.size() <= 12 &&
           std::all_of(text.begin(), text.end(), [](unsigned char c) {
               return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
           });
}

std::string_view match_class_name(MatchClass value) {
    switch (value) {
    case MatchClass::exact:
        return "exact";
    case MatchClass::prefix:
        return "prefix";
    case MatchClass::spelling:
        return "spelling";
    }
    return "exact";
}

VariantPlan plan_caption_variants(const Query &query, const std::vector<std::string> &vocabulary,
                                  bool vocabulary_capped) {
    if (!caption_variants_eligible(query.literal, query.mode))
        throw Error(
            "Caption variants require one ASCII word of 3–12 characters, outside Exact phrase");
    std::string word(trim(query.literal));
    for (auto &c : word)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    auto signature = [](std::string_view token) {
        std::string result;
        for (const auto c : token)
            if (std::string_view("aeiouy").find(c) == std::string_view::npos)
                result += c;
        return result;
    };
    const auto consonants = signature(word);
    VariantPlan plan{word, {}, vocabulary_capped || vocabulary.size() > max_variant_vocabulary};
    if (std::count_if(consonants.begin(), consonants.end(),
                      [](char c) { return c >= 'a' && c <= 'z'; }) < 2)
        return plan;
    std::vector<std::pair<int, std::string>> candidates;
    for (std::size_t i = 0; i < std::min(vocabulary.size(), max_variant_vocabulary); ++i) {
        const auto &token = vocabulary[i];
        if (token == word || token.starts_with(word) || token.size() < 3 || token.size() > 12 ||
            token.front() != word.front() ||
            !std::all_of(token.begin(), token.end(),
                         [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }) ||
            signature(token) != consonants)
            continue;
        int previous[13]{}, current[13]{};
        for (std::size_t j = 0; j <= word.size(); ++j)
            previous[j] = static_cast<int>(j);
        for (std::size_t row = 1; row <= token.size(); ++row) {
            current[0] = static_cast<int>(row);
            for (std::size_t column = 1; column <= word.size(); ++column)
                current[column] =
                    std::min({previous[column] + 1, current[column - 1] + 1,
                              previous[column - 1] + (token[row - 1] != word[column - 1])});
            std::copy(std::begin(current), std::end(current), std::begin(previous));
        }
        if (previous[word.size()] <= 2)
            candidates.emplace_back(previous[word.size()], token);
    }
    std::sort(candidates.begin(), candidates.end());
    candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());
    plan.incomplete = plan.incomplete || candidates.size() > 8;
    for (std::size_t i = 0; i < std::min<std::size_t>(candidates.size(), 8); ++i)
        plan.spellings.push_back(std::move(candidates[i].second));
    return plan;
}

Query plan_query(std::string_view text, SearchMode mode, MediaId media_id, std::size_t limit,
                 bool caption_variants) {
    text = trim(text);
    if (text.empty())
        throw Error("Enter a word or phrase to search");
    if (text.size() > 512 || !valid_utf8(text))
        throw Error("Search must be valid UTF-8 and at most 512 bytes");
    if (caption_variants && !caption_variants_eligible(text, mode))
        throw Error(
            "Caption variants require one ASCII word of 3–12 characters, outside Exact phrase");
    std::vector<std::string> terms;
    std::string term;
    for (unsigned char c : text) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c >= 128)
            term += static_cast<char>(c);
        else if (!term.empty()) {
            terms.push_back(std::move(term));
            term.clear();
        }
    }
    if (!term.empty())
        terms.push_back(std::move(term));
    if (terms.empty())
        throw Error("Search must include a word or number");
    if (terms.size() > 32)
        throw Error("Search supports at most 32 terms");
    std::string match;
    if (mode == SearchMode::phrase) {
        std::string phrase;
        for (const auto &t : terms) {
            if (!phrase.empty())
                phrase += ' ';
            phrase += t;
        }
        match = quote(phrase);
    } else {
        for (const auto &t : terms) {
            if (!match.empty())
                match += mode == SearchMode::any_word ? " OR " : " AND ";
            match += quote(t);
        }
    }
    return {std::string(text),
            std::move(match),
            mode,
            std::clamp<std::size_t>(limit, 1, max_results),
            std::max<MediaId>(0, media_id),
            caption_variants};
}

std::string export_transcript(const Media &media, const std::vector<Cue> &cues,
                              std::string_view format) {
    if (format != "txt" && format != "md" && format != "vtt" && format != "srt")
        throw Error("Export format must be txt, md, vtt or srt");
    std::string out;
    if (format == "md")
        out = "# " + media.title + "\n\n";
    if (format == "vtt")
        out = "WEBVTT\n\n";
    for (std::size_t i = 0; i < cues.size(); ++i) {
        const auto &c = cues[i];
        if (format == "srt")
            out += std::to_string(i + 1) + "\n";
        if (format == "srt" || format == "vtt") {
            const char decimal = format == "srt" ? ',' : '.';
            out += timecode(c.start_ms, true, decimal) + " --> " +
                   timecode(c.end_ms, true, decimal) + "\n" + c.text + "\n\n";
        } else {
            out += (format == "md" ? "**" : "[") + timecode(c.start_ms) +
                   (format == "md" ? "** " : "] ") + c.text + "\n";
        }
    }
    return out;
}

bool valid_caption_language(std::string_view language) {
    return language.size() >= 2 && language.size() <= 16 &&
           std::all_of(language.begin(), language.end(),
                       [](char c) {
                           return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                                  (c >= '0' && c <= '9') || c == '-';
                       }) &&
           language.front() != '-' && language.back() != '-';
}
void validate_settings(const Settings &settings) {
    if (settings.search_mode != SearchMode::all_words &&
        settings.search_mode != SearchMode::phrase && settings.search_mode != SearchMode::any_word)
        throw Error("Choose a valid search mode");
    if (settings.result_limit < 1 || settings.result_limit > 100)
        throw Error("Search results must be between 1 and 100");
    if (settings.playback_lead_in_seconds < 0 || settings.playback_lead_in_seconds > 30)
        throw Error("Playback lead-in must be between 0 and 30 seconds");
    if (!valid_caption_language(settings.caption_language))
        throw Error("Use a caption language code such as en, es or pt-BR");
    if (settings.export_format != "md" && settings.export_format != "txt" &&
        settings.export_format != "vtt" && settings.export_format != "srt")
        throw Error("Export format must be txt, md, vtt or srt");
}
Milliseconds playback_start(Milliseconds timestamp, int lead_in_seconds) {
    const auto lead = static_cast<Milliseconds>(std::clamp(lead_in_seconds, 0, 30)) * 1000;
    return timestamp > lead ? timestamp - lead : 0;
}

Ticket Session::begin(Channel channel) {
    const auto index = static_cast<std::size_t>(channel);
    if (!alive_ || index >= static_cast<std::size_t>(Channel::count))
        return {channel, 0};
    if ((channel == Channel::mutation || channel == Channel::settings) && pending_[index])
        return {channel, 0};
    pending_[index] = true;
    return {channel, ++generations_[index]};
}
bool Session::current(Ticket ticket) const {
    const auto index = static_cast<std::size_t>(ticket.channel);
    return alive_ && ticket.generation != 0 && index < static_cast<std::size_t>(Channel::count) &&
           pending_[index] && ticket.generation == generations_[index];
}
bool Session::pending(Channel channel) const {
    const auto index = static_cast<std::size_t>(channel);
    return alive_ && index < static_cast<std::size_t>(Channel::count) && pending_[index];
}
bool Session::complete(Ticket ticket) {
    if (!current(ticket))
        return false;
    pending_[static_cast<std::size_t>(ticket.channel)] = false;
    return true;
}
void Session::cancel(Channel channel) {
    const auto index = static_cast<std::size_t>(channel);
    if (index >= static_cast<std::size_t>(Channel::count))
        return;
    ++generations_[index];
    pending_[index] = false;
}
void Session::shutdown() {
    alive_ = false;
    for (std::size_t i = 0; i < static_cast<std::size_t>(Channel::count); ++i) {
        ++generations_[i];
        pending_[i] = false;
    }
}
} // namespace fim
