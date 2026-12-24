#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_SHELF_LANDING_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_SHELF_LANDING_HPP

#include "fim/shelves.hpp"
#include <filesystem>
#include <map>
#include <mutex>
#include <set>

namespace fim {
	/// \brief Puts what one import brings in on its shelf, as it arrives.
	///
	/// Caption and chess progress can arrive on different threads, so each landing uses its own short-lived connection.
	/// Landing again is harmless, which is how a resumed import repairs one that was cut off.
	class shelf_landing
	{
	public:
		shelf_landing(const std::filesystem::path& aDirectory, shelf_id aShelf);
		/// \brief Lands recordings not landed before; those on another named shelf stay there.
		///
		/// A shelves file that cannot be used never stops the import: the next landing tries again and summary() says so.
		void land(const std::vector<std::string>& aRecordings);
		/// \brief How many are on the shelf and how many stayed elsewhere; empty when there is one shelf.
		std::string summary() const;

	private:
		std::filesystem::path           Shelves;
		shelf_id                        Shelf;
		mutable std::mutex              Mutex;
		std::set<std::string>           Seen;
		std::map<shelf_id, std::size_t> Elsewhere;
		std::string                     Problem;
	};
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_SHELF_LANDING_HPP
