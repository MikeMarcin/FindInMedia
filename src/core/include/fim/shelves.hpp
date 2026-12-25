#ifndef FIM_SRC_CORE_INCLUDE_FIM_SHELVES_HPP
#define FIM_SRC_CORE_INCLUDE_FIM_SHELVES_HPP

#include "fim/sources.hpp"
#include "fim/topics.hpp"
#include <string>
#include <string_view>
#include <vector>

namespace fim {
	/// \brief Stable identifier of a shelf; never reused after the shelf is deleted.
	using shelf_id = std::int64_t;
	/// \brief Stands for every shelf at once where a read takes a shelf.
	inline constexpr shelf_id all_shelves = 0;
	/// \brief The shelf every recording is on until it is placed on another. It cannot be deleted.
	inline constexpr shelf_id library_shelf = 1;
	/// \brief Most shelves one library may have.
	inline constexpr std::size_t max_shelves = 50;
	/// \brief Longest shelf name, in characters.
	inline constexpr std::size_t max_shelf_name = 40;

	/// \brief A named place for the recordings of one subject, and what importing there starts from.
	struct shelf
	{
		shelf_id     Id{ };
		std::string  Name;
		std::string  CaptionLanguage; ///< Empty follows the language in Settings.
		bool         Chess{ }; ///< Whether chess analysis starts ticked.
		std::int64_t Items{ }; ///< Transcripts on the shelf, where the reader counted them.
		topic_policy Topics{ topic_policy::ask };
		std::string  TopicNote{ }; ///< What finding topics should also look for here.
		bool         operator==(const shelf&) const = default;
	};

	/// \brief The recording a source key, media path or video address belongs to.
	///
	/// Captions in every language, files of the same name side by side, and chess positions of one video share it.
	std::string recording_of(std::string_view aSource);
	/// \brief Trims and checks a new or edited shelf against the others; throws fim::error when it cannot be saved.
	shelf plan_shelf(shelf aDraft, const std::vector<shelf>& aExisting);
	/// \brief The shelf with an identifier, or null.
	const shelf* find_shelf(const std::vector<shelf>& aShelves, shelf_id aId);
	/// \brief The shelf a name stands for, regardless of ASCII case; throws fim::error when there is none.
	const shelf& shelf_named(const std::vector<shelf>& aShelves, std::string_view aName);
	/// \brief The recordings of a batch that have captions or chess positions by now.
	std::vector<std::string> arrived_recordings(const caption_batch& aBatch);
} // namespace fim

#endif // FIM_SRC_CORE_INCLUDE_FIM_SHELVES_HPP
