#include "fim/media_import.hpp"
#include "fim/youtube_sources.hpp"
#include <algorithm>
#include <fmt/format.h>
#include <set>

namespace fim {
	std::string media_report::summary() const
	{
		auto message = fmt::format("Captions · {} ready, {} unfinished", Completed, Failed);
		if (ChessDone || ChessFailed) {
			message += fmt::format("   Chess · {} ready, {} failed", ChessDone, ChessFailed);
		}
		if (ChessPending) {
			message += fmt::format(" · {} chess videos pending", ChessPending);
		}
		if (Cancelled) {
			message += ". Cancelled. Completed work is saved";
		}
		if (Limited) {
			message += ". YouTube rate limit (HTTP 429). Wait before resuming";
		}
		return message + ".";
	}
	namespace {
		void analyze_page(const std::filesystem::path& aDirectory, caption_batch& aBatch, media_report& aTotal, std::stop_token aStop, const media_progress& aProgress)
		{
			aBatch.CaptionsPaused = aTotal.Limited;
			auto selection        = aBatch.Page;
			selection.Entries.clear();
			for (auto& item : aBatch.Items) {
				selection.Entries.push_back(item.Entry);
				item.ChessState = "queued";
			}
			const auto initial = aTotal.ChessDone + aTotal.ChessFailed;
			auto       update  = [&](const chess_update& aUpdate) {
				auto it = std::find_if(aBatch.Items.begin(), aBatch.Items.end(), [&](const auto& aItem) { return aItem.Entry.Source.Url == aUpdate.Source; });
				if (it == aBatch.Items.end()) {
					return;
				}
				if (!aUpdate.BatchId.empty()) {
					aBatch.ChessBatch = aUpdate.BatchId;
				}
				it->ChessState    = aUpdate.State;
				it->ChessDetail   = aUpdate.Detail;
				it->ChessProgress = aUpdate.Permille;
				if (aUpdate.State == "pending") {
					++aTotal.ChessPending;
				}
				if (aUpdate.State == "failed") {
					it->ChessError = aUpdate.Detail;
					aTotal.StorageFull |= aUpdate.StorageFull;
					++aTotal.ChessFailed;
				}
				if (aUpdate.State == "done" || aUpdate.State == "skipped") {
					++aTotal.ChessDone;
				}
				auto message = fmt::format("Chess · {} of {} finished on this page", aTotal.ChessDone + aTotal.ChessFailed - initial, aBatch.Items.size());
				if (aUpdate.State == "extracting" || aUpdate.State == "acquiring") {
					message += " · " + aUpdate.Detail;
				}
				aProgress(aBatch, message);
			};
			try {
				index_imported_media(aDirectory, selection.Source.Url, &selection, aStop, update, aBatch.ChessBatch);
			} catch (const std::exception& failure) {
				if (aStop.stop_requested()) {
					return;
				}
				for (auto& item : aBatch.Items) {
					if (item.ChessState != "done" && item.ChessState != "failed" && item.ChessState != "skipped") {
						update({ item.Entry.Source.Url, "failed", failure.what() });
					}
				}
			}
		}
	}
	media_report import_media(const std::filesystem::path& aDirectory, source_catalog& aCatalog, library& aLibrary, media_request aRequest, std::stop_token aStop, const media_progress& aProgress)
	{
		media_report total;
		const auto&  source = aRequest.Page.Source;
		if (aRequest.All && (source.Kind == source_kind::channel_playlists || !aRequest.Selected.empty())) {
			throw error("Open a channel or one playlist before importing all videos.");
		}
		std::vector<std::string> listings{ source.Url };
		if (aRequest.All && aRequest.IncludeTabs && source.Kind == source_kind::channel && source.Url.ends_with("/videos")) {
			const auto root = source.Url.substr(0, source.Url.size() - 7);
			listings.push_back(root + "/shorts");
			listings.push_back(root + "/streams");
		}
		std::set<std::string> seen;
		for (const auto& listing : listings) {
			if (aStop.stop_requested()) {
				break;
			}
			std::vector<std::string> previous;
			for (std::size_t offset = 0; !aStop.stop_requested(); offset += 50) {
				source_page   page;
				const auto    start = aRequest.All ? offset : aRequest.Page.Offset;
				const auto    saved = std::ranges::find_if(aRequest.Checkpoints, [&](const auto& aPage) {
					return aPage.Url == listing && aPage.Offset == start;
				});
				caption_batch frozen;
				if (saved != aRequest.Checkpoints.end()) {
					frozen = aCatalog.batch(saved->Captions);
					if (frozen.Page.Source.Url != listing || frozen.Page.Offset != start || frozen.Language != aRequest.Language) {
						throw error("The saved page no longer matches this import. Discover the source again.");
					}
					frozen.ChessBatch = saved->Chess;
					page              = frozen.Page;
				} else if (!aRequest.All || (listing == source.Url && !offset && !aRequest.Page.Offset && !aRequest.Page.Snapshot.empty())) {
					page = aRequest.Page;
				} else {
					try {
						page = resolve_youtube_source(listing, offset, false, aStop, aRequest.Downloader);
					} catch (const error& failure) {
						if (aStop.stop_requested()) {
							break;
						}
						if (listing != source.Url && std::string_view(failure.what()).starts_with("Channel does not have a ")) {
							break;
						}
						throw;
					}
				}
				const bool more     = aRequest.All && page.HasMore;
				auto       selected = aRequest.Selected;
				if (aRequest.All) {
					std::vector<std::string> current;
					for (const auto& entry : page.Entries) {
						current.push_back(entry.Source.Id);
						if (entry.Source.Kind == source_kind::video && seen.insert(entry.Source.Id).second) {
							selected.push_back(entry.Source.Url);
						}
					}
					if (more && current == previous) {
						throw error("The source repeated a page. Completed imports are saved. Retry the source later.");
					}
					previous = std::move(current);
				}
				if (!selected.empty()) {
					auto batch      = !frozen.Id.empty() ? std::move(frozen) : create_caption_batch(aCatalog, std::move(page), selected, aRequest.Language, aRequest.Refresh);
					total.LastBatch = batch.Id;
					if (!total.Limited) {
						const auto onPage = [&](const caption_batch& aBatch) {
							const auto done   = std::count_if(aBatch.Items.begin(), aBatch.Items.end(), [](const auto& aItem) { return aItem.State != "pending"; });
							const auto queued = aBatch.Items.size() - static_cast<std::size_t>(done);
							aProgress(aBatch, fmt::format("Captions · {} processed, {} queued on this page", total.Completed + total.Failed + done, queued));
						};
						batch = run_caption_batch(aCatalog, aLibrary, std::move(batch), aStop, onPage, aRequest.Downloader);
					}
					for (const auto& item : batch.Items) {
						if (item.State == "imported" || item.State == "skipped") {
							++total.Completed;
						} else {
							++total.Failed;
						}
						total.Limited |= item.Error.starts_with("HTTP Error 429");
					}
					if (aRequest.Chess && aRequest.CaptionsOnly) {
						if (!batch.ChessBatch.empty()) {
							restore_chess_page(aDirectory, batch.ChessBatch, batch);
						}
						for (const auto& item : batch.Items) {
							if (item.ChessState == "done" || item.ChessState == "skipped") {
								++total.ChessDone;
							} else if (item.ChessState == "failed") {
								++total.ChessFailed;
							} else {
								++total.ChessPending;
							}
						}
					} else if (aRequest.Chess && !aStop.stop_requested()) {
						analyze_page(aDirectory, batch, total, aStop, aProgress);
					}
					batch.CaptionsPaused = total.Limited;
					if (aStop.stop_requested()) {
						for (auto& item : batch.Items) {
							if (!item.ChessState.empty() && item.ChessState != "done" && item.ChessState != "skipped" && item.ChessState != "failed") {
								item.ChessState  = "cancelled";
								item.ChessDetail = "Cancelled";
							}
						}
					}
					aProgress(batch, total.summary());
					if ((total.StorageFull || total.ChessPending) && !aRequest.CaptionsOnly) {
						return total;
					}
					if (total.Limited && (!aRequest.Chess || aRequest.CaptionsOnly)) {
						total.Cancelled = aStop.stop_requested();
						return total;
					}
				}
				if (!more) {
					break;
				}
			}
		}
		total.Cancelled = aStop.stop_requested();
		if (total.LastBatch.empty() && !total.Cancelled) {
			throw error("No videos found to import.");
		}
		return total;
	}
}
