#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_PRESENTATION_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_PRESENTATION_HPP

#include "fim/agent.hpp"
#include "fim/core.hpp"
#include "fim/shelves.hpp"
#include "fim/sources.hpp"
#include "fim/topic_finder.hpp"
#include <optional>
#include <string>
#include <vector>

namespace fim {
	/// \brief What the presentation shows for the current search. Without a query, the topics of the recording it is limited to.
	struct search_projection
	{
		std::vector<hit> Hits;
		bool             HasMore{ };
		bool             Busy{ };
		std::string      Query;
		std::string      Error;
	};
	/// \brief A page of the media list.
	struct library_projection
	{
		std::vector<media> Media;
		std::int64_t       Total{ };
		std::size_t        Offset{ };
		std::string        Error;
	};
	/// \brief The transcript shown around a selected cue.
	struct context_projection
	{
		media            Media;
		std::vector<cue> Cues;
		int              SelectedOrdinal{ -1 };
		std::string      Error;
		bool             HasEarlier{ };
		bool             HasLater{ };
	};
	/// \brief Where the current search matches in one recording, beyond the results listed.
	struct moments_projection
	{
		struct mark
		{
			int          Ordinal{ };
			milliseconds Time{ };
			bool         Topic{ };
		};
		media_id          MediaId{ };
		std::vector<mark> Marks;
		bool              HasMore{ };
	};
	/// \brief Progress of the current long-running operation.
	struct operation_projection
	{
		bool        Busy{ };
		bool        Error{ };
		std::string Message;
		int         Permille{ -1 };
	};
	/// \brief A resolved page of a YouTube source.
	struct source_projection
	{
		source_page Page;
		bool        Busy{ };
		std::string Error;
		/// The shelf this channel or playlist was last imported or moved to.
		std::optional<shelf_id> Shelf;
	};
	/// \brief The shelves of the library and the one being shown.
	struct shelves_projection
	{
		std::vector<shelf> Shelves{ { library_shelf, "Library", "", false, 0 } };
		shelf_id           Current{ library_shelf };
		bool               Ready{ };
		/// Why shelves cannot be read. The app then shows every recording and changes nothing.
		std::string Error;

		/// \brief The shelf being shown, or null while every one is.
		const shelf* current() const { return find_shelf(Shelves, Current); }
		/// \brief Where an import goes unless told otherwise.
		shelf_id landing() const { return current() ? Current : library_shelf; }
	};
	/// \brief Whether there are topics to search and list.
	struct topics_projection
	{
		bool        Any{ };
		std::string Error; ///< Why they cannot be read. Everything else still works.
		bool        operator==(const topics_projection&) const = default;
	};
	/// \brief What finding topics would send, once it has been worked out.
	struct topic_plan_projection
	{
		topic_plan  Plan;
		bool        Busy{ };
		std::string Error;
	};
	/// \brief The agent last checked.
	struct agent_projection
	{
		std::string  Agent;
		bool         Busy{ };
		agent_status Status;
	};
	/// \brief A page of imported collections.
	struct collections_projection
	{
		std::vector<collection> Collections;
		std::size_t             Offset{ };
		std::string             Error;
	};
	/// \brief Asks for one still frame of a linked local media file.
	struct preview_request
	{
		std::string  Uri;
		milliseconds Time{ };
		bool         operator==(const preview_request&) const = default;
	};
	/// \brief A still frame of linked media; Image holds encoded JPEG bytes, or is empty when no picture exists.
	struct preview_projection
	{
		std::string  Uri;
		milliseconds Time{ };
		std::string  Image;
	};
	/// \brief Current settings and the state of the settings file and tools.
	struct settings_projection
	{
		settings    Values;
		bool        Ready{ };
		bool        Busy{ };
		bool        Writable{ true };
		std::string Error;
		std::string Filename;
		std::string Downloader;
		std::string Player;
		std::string Frames;
		std::string Fetcher;
	};
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_PRESENTATION_HPP
