#include "fim/shelf_landing.hpp"
#include "fim/shelf_store.hpp"
#include <fmt/format.h>
#include <numeric>

namespace fim {
	shelf_landing::shelf_landing(const std::filesystem::path& aDirectory, shelf_id aShelf)
		: Shelves(shelves_path(aDirectory))
		, Shelf(aShelf)
	{ }
	void shelf_landing::land(const std::vector<std::string>& aRecordings)
	{
		const std::lock_guard    guard(Mutex);
		std::vector<std::string> arriving;
		for (const auto& recording : aRecordings) {
			if (!Seen.contains(recording)) {
				arriving.push_back(recording);
			}
		}
		if (arriving.empty()) {
			return;
		}
		try {
			if (std::filesystem::exists(Shelves)) {
				for (const auto shelf : shelf_store(Shelves).land(arriving, Shelf)) {
					++Elsewhere[shelf];
				}
			}
			Seen.insert(arriving.begin(), arriving.end());
			Problem.clear();
		} catch (const std::exception& problem) {
			Problem = problem.what();
		}
	}
	std::string shelf_landing::summary() const
	{
		const std::lock_guard guard(Mutex);
		if (!Problem.empty()) {
			return " Imported, but not put on a shelf: " + Problem + ".";
		}
		if (Seen.empty() || !std::filesystem::exists(Shelves)) {
			return { };
		}
		const auto shelves = shelf_store(Shelves).shelves();
		if (shelves.size() < 2) {
			return { };
		}
		const auto name = [&](shelf_id aShelf) {
			const auto* shelf = find_shelf(shelves, aShelf);
			return shelf ? shelf->Name : shelves.front().Name;
		};
		const auto stayed  = std::accumulate(Elsewhere.begin(), Elsewhere.end(), std::size_t{ }, [](auto aSum, const auto& aPlace) { return aSum + aPlace.second; });
		auto       message = Seen.size() > stayed ? fmt::format(" {} on {}.", Seen.size() - stayed, name(Shelf)) : std::string{ };
		for (const auto& [shelf, count] : Elsewhere) {
			message += fmt::format(" {} already on {} stayed there.", count, name(shelf));
		}
		return message;
	}
} // namespace fim
