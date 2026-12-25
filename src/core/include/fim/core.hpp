#ifndef FIM_SRC_CORE_INCLUDE_FIM_CORE_HPP
#define FIM_SRC_CORE_INCLUDE_FIM_CORE_HPP

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace fim {
	/// \brief Stable library identifier of one imported media item.
	using media_id = std::int64_t;
	/// \brief A media timestamp or duration in milliseconds.
	using milliseconds = std::int64_t;

	/// \brief Largest caption file, in bytes, that import accepts.
	inline constexpr std::size_t max_caption_bytes = 32 * 1024 * 1024;
	/// \brief Most cues one caption track may hold.
	inline constexpr std::size_t max_cues = 200'000;
	/// \brief Largest single cue text, in bytes.
	inline constexpr std::size_t max_cue_bytes = 16 * 1024;
	/// \brief Most hits one search page may request.
	inline constexpr std::size_t max_results = 200;
	/// \brief Most vocabulary words considered when planning caption variants.
	inline constexpr std::size_t max_variant_vocabulary = 4096;
	/// \brief Most candidate passages one search examines before ranking.
	inline constexpr std::size_t max_search_candidates = 2001;

	/// \brief Domain failure with a user-presentable message.
	class error : public std::runtime_error
	{
	public:
		using std::runtime_error::runtime_error;
	};

	/// \brief Caption file syntax accepted by the parser.
	enum class caption_format { vtt,
								srt };
	/// \brief How the words of a query combine.
	enum class search_mode { all_words,
							 phrase,
							 any_word };
	/// \brief Why a hit matched: the literal word, a prefix of it, or a caption spelling variant.
	enum class match_class { exact,
							 prefix,
							 spelling };
	/// \brief Stable lowercase name of a match class, used in JSON and presentation.
	std::string_view match_class_name(match_class aValue);

	/// \brief User preferences persisted by the host and validated by the core.
	struct settings
	{
		search_mode SearchMode{ search_mode::all_words };
		bool        SearchAsYouType{ true };
		std::size_t ResultLimit{ 100 };
		int         PlaybackLeadInSeconds{ };
		std::string CaptionLanguage{ "en" };
		std::string ExportFormat{ "md" };
		/// Theme id: system, light, dark, high_contrast_system, high_contrast_light or high_contrast_dark.
		std::string Theme{ "system" };
		/// Whether thumbnails of YouTube videos may be fetched; thumbnails already kept are shown either way.
		bool YoutubeThumbnails{ true };
		/// Library-wide chess storage ceiling. Changing it never discards saved positions.
		static constexpr int MaxChessIndexGiB = 64;
		int                  ChessIndexGiB{ 4 };
		/// Retain frame samples for detailed review after successful automatic indexing.
		bool KeepChessEvidence{ };
		/// The command-line agent that finds topics: claude or codex.
		std::string Agent{ "claude" };
		/// The model it uses; empty leaves the choice to the agent.
		std::string AgentModel{ };
		/// Replaces the built-in instructions for finding topics when not empty.
		std::string TopicInstructions{ };
		bool        operator==(const settings&) const = default;
	};

	/// \brief Whether a caption language code is 2 to 16 letters, digits and inner hyphens.
	bool valid_caption_language(std::string_view aLanguage);
	/// \brief Throws fim::error when any setting is outside its allowed range.
	void validate_settings(const settings& aSettings);
	/// \brief Playback position for a hit: the timestamp less a lead-in clamped to 0..30 seconds, never before zero.
	milliseconds playback_start(milliseconds aTimestamp, int aLeadInSeconds);

	/// \brief One timed caption.
	struct cue
	{
		int          Ordinal{ };
		milliseconds StartMs{ };
		milliseconds EndMs{ };
		std::string  Text;
		bool         operator==(const cue&) const = default;
	};

	/// \brief A parsed caption track and the recoverable problems found while parsing it.
	struct track
	{
		std::vector<cue>         Cues;
		std::vector<std::string> Warnings;
	};

	/// \brief The byte range one cue occupies inside a passage.
	struct cue_span
	{
		int         Ordinal{ };
		std::size_t Begin{ };
		std::size_t End{ };
	};

	/// \brief A byte range in some text.
	struct text_range
	{
		std::size_t Begin{ };
		std::size_t End{ };
		bool        operator==(const text_range&) const = default;
	};

	/// \brief Adjacent cues joined into one searchable text, with the span of each cue.
	struct passage
	{
		std::string           Text;
		std::vector<cue_span> Spans;
	};

	/// \brief A planned search: the literal text, the FTS match expression and its scope.
	struct query
	{
		std::string Literal;
		std::string Match;
		/// Finds the words of an all-words search close together; empty when that has no meaning. Its first Terms
		/// phrases are the close words and the next Terms are every occurrence of the same words.
		std::string Nearby;
		int         Terms{ 1 }; ///< How many distinct index terms a match must hold.
		search_mode Mode{ search_mode::all_words };
		std::size_t Limit{ 100 };
		media_id    MediaId{ };
		bool        CaptionVariants{ };
	};

	/// \brief Caption spelling variants chosen for a single-word query.
	struct variant_plan
	{
		std::string              Word;
		std::vector<std::string> Spellings;
		bool                     Incomplete{ };
	};
	/// \brief Whether a query may be widened with caption spelling variants.
	bool caption_variants_eligible(std::string_view aText, search_mode aMode);
	/// \brief Selects spelling variants of the query word from a bounded caption vocabulary.
	variant_plan plan_caption_variants(const query& aQuery, const std::vector<std::string>& aVocabulary,
									   bool aVocabularyCapped = false);

	/// \brief Semantic identity of a hit, used to preserve selection across result pages.
	struct result_key
	{
		media_id MediaId{ };
		int      CueOrdinal{ };
		int      ByteOffset{ };
		/// The topic it stands for; zero for spoken words.
		std::int64_t Topic{ };
		bool         operator==(const result_key&) const = default;
	};

	/// \brief Origin and reproducibility metadata for retained captions.
	struct caption_provenance
	{
		std::string SourceKind;
		std::string Engine;
		std::string ModelSha256;
		std::string Language;
		bool        operator==(const caption_provenance&) const = default;
	};

	/// \brief One imported media item as listed in the library.
	struct media
	{
		media_id           Id{ };
		std::string        Title;
		std::string        SourceKey;
		std::string        PlaybackUri;
		int                CueCount{ };
		milliseconds       DurationMs{ };
		caption_provenance Provenance{ };
		bool               operator==(const media&) const = default;
	};

	/// \brief Most highlighted ranges one search result carries.
	inline constexpr std::size_t max_hit_marks = 64;
	/// \brief One search result: a moment to play from, the passage around it and why it matched.
	struct hit
	{
		result_key   Key;
		std::string  Title;
		std::string  Text;
		std::string  PlaybackUri;
		milliseconds StartMs{ };
		milliseconds EndMs{ };
		int          MatchBegin{ };
		int          MatchEnd{ };
		double       Rank{ };
		match_class  MatchClass{ match_class::exact };
		std::string  MatchedTerm;
		/// Whether every searched word falls in one short stretch.
		bool Together{ true };
		/// The words that matched in Text around this moment, in order.
		std::vector<text_range> Marks;
		/// For a topic, words said there that show it.
		std::string Quote{ };
		bool        operator==(const hit&) const = default;
	};

	/// \brief Independent interaction lanes; each tracks its own request generation.
	enum class channel : std::size_t {
		search,
		context,
		library,
		mutation,
		opening,
		settings,
		discovery,
		collections,
		previews,
		moments,
		shelves,
		topics,
		plans,
		coverage,
		contents,
		agent,
		count
	};
	/// \brief Identifies one request on a channel so stale completions can be discarded.
	struct ticket
	{
		channel       Channel{ channel::search };
		std::uint64_t Generation{ };
		bool          operator==(const ticket&) const = default;
	};

	/// \brief Compact deterministic interaction authority.
	///
	/// Compact deterministic interaction authority. No effects or result pages live here.
	class session
	{
	public:
		/// \brief Starts a request on a channel, superseding any earlier one.
		ticket begin(channel aChannel);
		/// \brief Whether a ticket is still the latest request on its channel.
		bool current(ticket aTicket) const;
		/// \brief Whether a channel has a request that has not completed.
		bool pending(channel aChannel) const;
		/// \brief Marks a ticket's request complete; returns false when it was superseded.
		bool complete(ticket aTicket);
		/// \brief Supersedes any pending request on a channel.
		void cancel(channel aChannel);
		/// \brief Stops accepting completions; every ticket becomes stale.
		void shutdown();
		/// \brief Whether the session has not been shut down.
		bool alive() const
		{
			return Alive;
		}

	private:
		std::uint64_t Generations[static_cast<std::size_t>(channel::count)]{ };
		bool          Pending[static_cast<std::size_t>(channel::count)]{ };
		bool          Alive{ true };
	};

	/// \brief Parses a VTT or SRT timestamp; throws fim::error when malformed.
	milliseconds parse_time(std::string_view aText);
	/// \brief Formats a time as HH:MM:SS, optionally with milliseconds after the given separator.
	std::string timecode(milliseconds aTime, bool aMilliseconds = false, char aDecimal = '.');
	/// \brief Whether the bytes are well-formed UTF-8.
	bool valid_utf8(std::string_view aText);
	/// \brief Removes caption markup and collapses whitespace in cue text.
	std::string clean_caption(std::string_view aText);
	/// \brief Parses caption bytes into cues; throws fim::error on invalid UTF-8, exceeded bounds or no usable cue.
	track parse_captions(std::string_view aBytes, caption_format aFormat);
	/// \brief Groups cues into bounded passages for full-text indexing, with scrolling captions read once.
	std::vector<passage> build_passages(const std::vector<cue>& aCues);
	/// \brief Plans a search from user text; throws fim::error when the text is empty, too long or has no searchable word.
	query plan_query(std::string_view aText, search_mode aMode = search_mode::all_words,
					 media_id aMediaId = 0, std::size_t aLimit = 100, bool aCaptionVariants = false);
	/// \brief Renders a media transcript as txt, md, vtt or srt; throws fim::error for any other format.
	std::string export_transcript(const media& aMedia, const std::vector<cue>& aCues,
								  std::string_view aFormat);
} // namespace fim

#endif // FIM_SRC_CORE_INCLUDE_FIM_CORE_HPP
