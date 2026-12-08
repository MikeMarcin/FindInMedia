#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace fim {
using MediaId = std::int64_t;
using Milliseconds = std::int64_t;

inline constexpr std::size_t max_caption_bytes = 32 * 1024 * 1024;
inline constexpr std::size_t max_cues = 200'000;
inline constexpr std::size_t max_cue_bytes = 16 * 1024;
inline constexpr std::size_t max_results = 200;
inline constexpr std::size_t max_variant_vocabulary = 4096;
inline constexpr std::size_t max_search_candidates = 2001;

class Error : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

enum class CaptionFormat { vtt, srt };
enum class SearchMode { all_words, phrase, any_word };
enum class MatchClass { exact, prefix, spelling };
std::string_view match_class_name(MatchClass value);

struct Settings {
    SearchMode search_mode{SearchMode::all_words};
    bool search_as_you_type{true};
    std::size_t result_limit{100};
    int playback_lead_in_seconds{};
    std::string caption_language{"en"};
    std::string export_format{"md"};
    bool operator==(const Settings &) const = default;
};

bool valid_caption_language(std::string_view language);
void validate_settings(const Settings &settings);
Milliseconds playback_start(Milliseconds timestamp, int lead_in_seconds);

struct Cue {
    int ordinal{};
    Milliseconds start_ms{};
    Milliseconds end_ms{};
    std::string text;
    bool operator==(const Cue &) const = default;
};

struct Track {
    std::vector<Cue> cues;
    std::vector<std::string> warnings;
};

struct CueSpan {
    int ordinal{};
    std::size_t begin{};
    std::size_t end{};
};

struct Passage {
    std::string text;
    std::vector<CueSpan> spans;
};

struct Query {
    std::string literal;
    std::string match;
    SearchMode mode{SearchMode::all_words};
    std::size_t limit{100};
    MediaId media_id{};
    bool caption_variants{};
};

struct VariantPlan {
    std::string word;
    std::vector<std::string> spellings;
    bool incomplete{};
};
bool caption_variants_eligible(std::string_view text, SearchMode mode);
VariantPlan plan_caption_variants(const Query &query, const std::vector<std::string> &vocabulary,
                                  bool vocabulary_capped = false);

struct ResultKey {
    MediaId media_id{};
    int cue_ordinal{};
    int byte_offset{};
    bool operator==(const ResultKey &) const = default;
};

struct Media {
    MediaId id{};
    std::string title;
    std::string source_key;
    std::string playback_uri;
    int cue_count{};
    Milliseconds duration_ms{};
    bool operator==(const Media &) const = default;
};

struct Hit {
    ResultKey key;
    std::string title;
    std::string text;
    std::string playback_uri;
    Milliseconds start_ms{};
    Milliseconds end_ms{};
    int match_begin{};
    int match_end{};
    double rank{};
    MatchClass match_class{MatchClass::exact};
    std::string matched_term;
    bool operator==(const Hit &) const = default;
};

enum class Channel : std::size_t {
    search,
    context,
    library,
    mutation,
    opening,
    settings,
    discovery,
    collections,
    count
};
struct Ticket {
    Channel channel{Channel::search};
    std::uint64_t generation{};
    bool operator==(const Ticket &) const = default;
};

// Compact deterministic interaction authority. No effects or result pages live here.
class Session {
  public:
    Ticket begin(Channel channel);
    bool current(Ticket ticket) const;
    bool pending(Channel channel) const;
    bool complete(Ticket ticket);
    void cancel(Channel channel);
    void shutdown();
    bool alive() const {
        return alive_;
    }

  private:
    std::uint64_t generations_[static_cast<std::size_t>(Channel::count)]{};
    bool pending_[static_cast<std::size_t>(Channel::count)]{};
    bool alive_{true};
};

Milliseconds parse_time(std::string_view text);
std::string timecode(Milliseconds time, bool milliseconds = false, char decimal = '.');
bool valid_utf8(std::string_view text);
std::string clean_caption(std::string_view text);
Track parse_captions(std::string_view bytes, CaptionFormat format);
std::vector<Passage> build_passages(const std::vector<Cue> &cues);
Query plan_query(std::string_view text, SearchMode mode = SearchMode::all_words,
                 MediaId media_id = 0, std::size_t limit = 100, bool caption_variants = false);
std::string export_transcript(const Media &media, const std::vector<Cue> &cues,
                              std::string_view format);
} // namespace fim
