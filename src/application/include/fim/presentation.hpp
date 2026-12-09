#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_PRESENTATION_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_PRESENTATION_HPP

#include "fim/core.hpp"
#include "fim/sources.hpp"
#include <string>
#include <vector>

namespace fim {
	/// \brief What the presentation shows for the current search.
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
	};
	/// \brief Progress of the current long-running operation.
	struct operation_projection
	{
		bool        Busy{ };
		bool        Error{ };
		std::string Message;
	};
	/// \brief A resolved page of a YouTube source.
	struct source_projection
	{
		source_page Page;
		bool        Busy{ };
		std::string Error;
	};
	/// \brief A page of imported collections.
	struct collections_projection
	{
		std::vector<collection> Collections;
		std::size_t             Offset{ };
		std::string             Error;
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
	};
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_PRESENTATION_HPP
