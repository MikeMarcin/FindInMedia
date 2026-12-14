#ifndef FIM_SRC_CORE_INCLUDE_FIM_SOURCES_HPP
#define FIM_SRC_CORE_INCLUDE_FIM_SOURCES_HPP
#include "fim/core.hpp"
#include <optional>

namespace fim {
	/// \brief Kind of YouTube source a URL names.
	enum class source_kind { video,
							 playlist,
							 channel,
							 channel_playlists };
	/// \brief A recognised YouTube source with its canonical identifier and URL.
	struct you_tube_source
	{
		source_kind Kind{ source_kind::video };
		std::string Id;
		std::string Url;
		bool        operator==(const you_tube_source&) const = default;
	};
	/// \brief One video listed by a source page.
	struct source_entry
	{
		you_tube_source             Source;
		std::string                 Title;
		std::string                 Creator;
		std::string                 ChannelId;
		std::optional<milliseconds> Duration;
		std::string                 Availability;
	};
	/// \brief A bounded page of a source's videos.
	struct source_page
	{
		you_tube_source           Source;
		std::string               Title;
		std::string               Creator;
		std::vector<source_entry> Entries;
		std::size_t               Offset{ };
		bool                      HasMore{ };
		std::string               Snapshot;
	};
	/// \brief A selected time range of one video for the chess pilot.
	struct video_segment
	{
		// A canonical video URL or a verified local content identity, supplied by the host.
		std::string  SourceIdentity;
		milliseconds StartMs{ };
		milliseconds EndMs{ };
	};
	/// \brief Checks pilot segments and returns their total duration; throws fim::error when invalid.
	milliseconds validate_pilot_selection(const std::vector<video_segment>& aSegments);
	/// \brief A playlist or channel the user has imported captions from.
	struct collection
	{
		std::string Id;
		std::string Kind;
		std::string Url;
		std::string Title;
		std::string Creator;
		std::size_t Imported{ };
	};
	/// \brief Links an imported media item to its source key.
	struct media_binding
	{
		media_id    Id{ };
		std::string SourceKey;
	};
	/// \brief Import state of one video in a caption batch.
	struct batch_item
	{
		source_entry Entry;
		std::string  State{ "pending" };
		media_id     Media{ };
		std::string  Error;
		// Transient desktop progress. Durable chess checkpoints belong to the native indexer.
		std::string ChessState{ }, ChessError{ }, ChessDetail{ };
		int         ChessProgress{ -1 };
	};
	/// \brief Delays for consecutive caption rate limits, using a supplied time in milliseconds.
	struct caption_retry
	{
		static constexpr int Maximum = 8;
		int                  Attempts{ };
		std::int64_t         At{ };

		/// \brief After eight retries leave the page for review.
		bool exhausted() const { return Attempts > Maximum; }
		/// \brief Space attempts 15 minutes to 8 hours apart.
		void throttle(std::int64_t aNow);
	};
	/// \brief A resumable caption import over selected videos of a source page.
	struct caption_batch
	{
		std::string             Id;
		source_page             Page;
		std::string             Language;
		bool                    Refresh{ };
		std::vector<batch_item> Items;
		std::int64_t            ElapsedMs{ };
		bool                    CaptionsPaused{ };
		std::string             ActiveCaption{ };
		std::string             ChessBatch{ };
		caption_retry           Retry{ };
	};
	/// \brief Recognises a YouTube URL or identifier; throws fim::error when it names no source.
	you_tube_source plan_youtube_source(std::string_view aInput, bool aPlaylistScope = false);
	/// \brief Stable lowercase name of a source kind.
	std::string source_kind_name(source_kind aKind);
} // namespace fim

#endif // FIM_SRC_CORE_INCLUDE_FIM_SOURCES_HPP
