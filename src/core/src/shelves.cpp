#include "fim/shelves.hpp"

#include <algorithm>

namespace fim {
	namespace {
		char lower(char aC)
		{
			return aC >= 'A' && aC <= 'Z' ? static_cast<char>(aC + 32) : aC;
		}
		bool same_name(std::string_view aA, std::string_view aB)
		{
			return std::ranges::equal(aA, aB, { }, lower, lower);
		}
		std::string_view trimmed(std::string_view aText)
		{
			const auto from = aText.find_first_not_of(" \t\r\n");
			return from == std::string_view::npos ? std::string_view{ } : aText.substr(from, aText.find_last_not_of(" \t\r\n") - from + 1);
		}
	} // namespace

	std::string recording_of(std::string_view aSource)
	{
		if (aSource.starts_with("https://")) {
			return std::string(aSource.substr(0, aSource.find('#')));
		}
		constexpr std::string_view transcribed = "#local-asr";
		if (aSource.ends_with(transcribed)) {
			aSource.remove_suffix(transcribed.size());
		}
		const auto slash = aSource.find_last_of("/\\");
		const auto name  = slash == std::string_view::npos ? 0 : slash + 1;
		const auto dot   = aSource.rfind('.');
		return std::string(dot == std::string_view::npos || dot <= name ? aSource : aSource.substr(0, dot));
	}
	shelf plan_shelf(shelf aDraft, const std::vector<shelf>& aExisting)
	{
		aDraft.Name            = trimmed(aDraft.Name);
		aDraft.CaptionLanguage = trimmed(aDraft.CaptionLanguage);
		if (aDraft.Name.empty()) {
			throw error("Give the shelf a name");
		}
		if (!valid_utf8(aDraft.Name) || std::ranges::any_of(aDraft.Name, [](char aC) { return (aC >= 0 && aC < 32) || aC == 127; })) {
			throw error("A shelf name must be plain text on one line");
		}
		const auto characters = std::ranges::count_if(aDraft.Name, [](char aC) { return (static_cast<unsigned char>(aC) >> 6U) != 2U; });
		if (static_cast<std::size_t>(characters) > max_shelf_name) {
			throw error("Use a shelf name of 40 characters or fewer");
		}
		if (same_name(aDraft.Name, "All shelves")) {
			throw error("“All shelves” already means every shelf. Choose another name");
		}
		if (std::ranges::any_of(aExisting, [&](const auto& aShelf) { return aShelf.Id != aDraft.Id && same_name(aShelf.Name, aDraft.Name); })) {
			throw error("There is already a shelf with this name");
		}
		if (!aDraft.CaptionLanguage.empty() && !valid_caption_language(aDraft.CaptionLanguage)) {
			throw error("Use a caption language code such as en, es or pt-BR");
		}
		aDraft.TopicNote = trimmed(aDraft.TopicNote);
		if (aDraft.TopicNote.size() > max_topic_note || !valid_utf8(aDraft.TopicNote)) {
			throw error("Say what to look for in 500 characters or fewer");
		}
		if (!aDraft.Id && aExisting.size() >= max_shelves) {
			throw error("A library can have 50 shelves");
		}
		if (aDraft.Id && !find_shelf(aExisting, aDraft.Id)) {
			throw error("This shelf no longer exists");
		}
		return aDraft;
	}
	const shelf* find_shelf(const std::vector<shelf>& aShelves, shelf_id aId)
	{
		const auto found = std::ranges::find(aShelves, aId, &shelf::Id);
		return found == aShelves.end() ? nullptr : &*found;
	}
	const shelf& shelf_named(const std::vector<shelf>& aShelves, std::string_view aName)
	{
		const auto found = std::ranges::find_if(aShelves, [name = trimmed(aName)](const auto& aShelf) { return same_name(aShelf.Name, name); });
		if (found == aShelves.end()) {
			throw error("There is no shelf named " + std::string(aName));
		}
		return *found;
	}
	std::vector<std::string> arrived_recordings(const caption_batch& aBatch)
	{
		std::vector<std::string> recordings;
		for (const auto& item : aBatch.Items) {
			// Chess positions are published interval by interval, so a video arrives as soon as its scan starts.
			if (item.State == "imported" || item.State == "skipped" || item.ChessState == "extracting" || item.ChessState == "done" || item.ChessState == "skipped") {
				recordings.push_back(recording_of(item.Entry.Source.Url));
			}
		}
		return recordings;
	}
} // namespace fim
