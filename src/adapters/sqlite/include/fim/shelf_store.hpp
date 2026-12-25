#ifndef FIM_SRC_ADAPTERS_SQLITE_INCLUDE_FIM_SHELF_STORE_HPP
#define FIM_SRC_ADAPTERS_SQLITE_INCLUDE_FIM_SHELF_STORE_HPP

#include "fim/shelves.hpp"
#include <filesystem>
#include <memory>
#include <optional>
#include <unordered_map>

namespace fim {
	/// \brief The shelves of a library, which recordings are on them, and where the desktop last was.
	///
	/// One connection, owned and used by one calling thread. A recording without a row is on Library.
	class shelf_store
	{
	public:
		/// \brief Opens or creates a shelves file; refuses a foreign or newer one without modifying it.
		explicit shelf_store(const std::filesystem::path& aDatabase);
		~shelf_store();
		shelf_store(const shelf_store&)            = delete;
		shelf_store& operator=(const shelf_store&) = delete;
		/// \brief Every shelf: Library first, then by name.
		std::vector<shelf> shelves();
		/// \brief The shelf the desktop shows; all_shelves when it shows every one.
		shelf_id current();
		/// \brief Remembers the shelf the desktop shows.
		void choose(shelf_id aShelf);
		/// \brief Adds a shelf without an identifier or updates one that has it; returns it as saved.
		shelf save(const shelf& aShelf);
		/// \brief Deletes a shelf, which returns its recordings to Library.
		void remove(shelf_id aShelf);
		/// \brief Puts recordings on a shelf wherever they were.
		void move(const std::vector<std::string>& aRecordings, shelf_id aShelf);
		/// \brief Puts recordings that are on Library on a shelf; returns where each of the others stays.
		///
		/// A shelf that was deleted meanwhile leaves them on Library.
		std::vector<shelf_id> land(const std::vector<std::string>& aRecordings, shelf_id aShelf);
		/// \brief The shelf a recording is on.
		shelf_id shelf_of(std::string_view aRecording);
		/// \brief Every recording that has a place of its own.
		std::unordered_map<std::string, shelf_id> placements();
		/// \brief Records the shelf a channel or playlist was last imported or moved to.
		void remember(std::string_view aSource, shelf_id aShelf);
		/// \brief The shelf remembered for a channel or playlist.
		std::optional<shelf_id> remembered(std::string_view aSource);

	private:
		struct impl;
		std::unique_ptr<impl> Impl;
	};

	/// \brief Where a data directory keeps its shelves. The file exists only once a shelf has been made.
	std::filesystem::path shelves_path(const std::filesystem::path& aDirectory);
	/// \brief The shelves of a data directory without creating a file: just Library when none was made.
	std::vector<shelf> read_shelves(const std::filesystem::path& aDirectory);
} // namespace fim

#endif // FIM_SRC_ADAPTERS_SQLITE_INCLUDE_FIM_SHELF_STORE_HPP
