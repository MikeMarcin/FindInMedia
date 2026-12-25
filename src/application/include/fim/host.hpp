#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_HOST_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_HOST_HPP

#include "fim/import_queue.hpp"
#include "fim/presentation.hpp"
#include <QObject>
#include <memory>
#include <optional>

namespace fim {
	/// \brief Owns jobs, effects and cancellation for the desktop presentation.
	class host final : public QObject
	{
		Q_OBJECT
	public:
		explicit host(std::string aDataDirectory, QObject* aParent = nullptr);
		~host() override;
		/// \brief The shelves and the one being shown. Observe shelves_changed for updates.
		const shelves_projection& shelves() const;
		/// \brief Reads the shelves and how much is on each.
		void load_shelves();
		/// \brief Shows one shelf, or all_shelves; the list, sources and last search follow, without a narrower scope.
		void choose_shelf(shelf_id aShelf);
		/// \brief Adds a shelf without an identifier, with some recordings on it, and shows it; or updates one.
		/// Returns why it cannot, or nothing.
		std::string save_shelf(shelf aShelf, const std::vector<std::string>& aRecordings = { });
		/// \brief Deletes a shelf; its recordings return to Library.
		void delete_shelf(shelf_id aShelf);
		/// \brief Moves the recordings that source keys, media paths or video addresses belong to.
		void move_recordings(std::vector<std::string> aSources, shelf_id aShelf);
		/// \brief Moves everything imported from a channel, playlist or video, and proposes the shelf for later imports.
		void move_source(std::string aUrl, shelf_id aShelf);
		/// \brief Searches the shelf being shown; results arrive through search_changed.
		///
		/// Without a query but with a media item, its topics arrive instead, if it has any.
		void search(std::string aQuery, search_mode aMode = search_mode::all_words, media_id aScope = 0,
					std::string aSourceScope = { }, bool aCaptionVariants = false, result_kinds aKinds = result_kinds::everything);
		/// \brief Loads a page of the media list of the shelf being shown.
		void load_library(std::size_t aOffset = 0);
		/// \brief Loads the transcript around a cue of a media item.
		///
		/// When the current search found more than it listed, moments_changed follows with every match in this item.
		void show_context(media_id aMedia, int aOrdinal = 0);
		/// \brief Imports caption files from local paths onto the shelf being shown.
		void import_files(std::vector<std::string> aPaths, bool aChess = false);
		/// \brief Downloads and imports the captions of one YouTube video.
		void import_youtube(std::string aUrl, std::string aLanguage = "en");
		/// \brief Cancels a pending YouTube source resolution.
		void cancel_source_discovery();
		/// \brief Lists a page of the videos a YouTube source names.
		void resolve_youtube(std::string aUrl, std::size_t aOffset = 0, bool aPlaylistScope = false);
		/// \brief Starts a caption batch for selected videos of a source page, onto the shelf being shown unless another is given.
		bool import_collection(source_page aPage, std::vector<std::string> aUrls, std::string aLanguage,
							   bool aRefresh = false, bool aAll = false, bool aChess = false, bool aIncludeTabs = false,
							   std::optional<shelf_id> aShelf = { });
		/// \brief Queue a validated set of complete channels as one admission, preserving input order.
		bool import_channels(const std::vector<you_tube_source>& aChannels, const std::string& aLanguage, bool aRefresh, bool aChess, bool aIncludeTabs,
							 std::optional<shelf_id> aShelf = { });
		/// \brief Resumes an interrupted caption batch.
		void resume_youtube(std::string aBatchId);
		/// \brief Current and previous desktop imports. Observe imports_changed for updates.
		const import_queue& imports() const;
		/// \brief Pause one queued or running request without affecting its neighbours.
		void pause_import(const std::string& aId);
		/// \brief Requeue unfinished work, optionally retrying only the caption pass.
		void resume_import(const std::string& aId, bool aCaptionsOnly = false);
		/// \brief Release the hold on queued YouTube work after waiting out a rate limit.
		void continue_youtube_queue();
		/// \brief Remove a finished or paused entry without deleting any library data.
		void dismiss_import(const std::string& aId);
		/// \brief Whether there are topics. Observe topics_changed for updates.
		const topics_projection& topics() const;
		/// \brief Works out what finding topics would send, without sending it; the answer arrives through topics_planned.
		void plan_topics(topic_request aRequest);
		/// \brief Queues finding topics with the agent chosen in settings, beside any imports.
		bool find_topics(topic_request aRequest, std::string aTitle);
		/// \brief Forgets the topics of some transcripts, by source key.
		void remove_topics(std::vector<std::string> aSources);
		/// \brief Looks for an agent and whether it is signed in; the answer arrives through agent_checked.
		void check_agent(std::string aAgent);
		/// \brief Schedule chess maintenance through the same serial writer.
		bool compact_chess(bool aDiscardEvidence = false);
		/// \brief Loads a page of imported collections with recordings on the shelf being shown.
		void load_collections(std::size_t aOffset = 0);
		/// \brief Exports a media transcript to a file.
		void export_media(media_id aMedia, std::string aOutput, std::string aFormat);
		/// \brief Opens a media item in the player at a time.
		void open_media(media_id aMedia, milliseconds aTime);
		/// \brief Opens a source URI in the player at a time.
		void open_source(std::string aUri, milliseconds aTime);
		/// \brief Reads still frames of linked local media, at most 48 per call; each arrives through preview_changed.
		///
		/// A newer call supersedes the frames an older call has not read yet.
		void load_previews(std::vector<preview_request> aRequests);
		/// \brief Cancels the pending import, export or batch.
		void cancel_operation();
		/// \brief Brings imports and topic runs to rest at their next saved point and starts nothing new, or lets everything go on.
		///
		/// An export finishes first. Work stopped this way is queued again, so quitting saves it like any other quit.
		void hold_work(bool aHold);
		/// \brief Whether nothing is running that quitting would interrupt.
		bool at_rest() const;
		/// \brief The directory that holds the library.
		std::string data_directory() const;
		/// \brief The latest settings projection.
		const settings_projection& settings() const;
		/// \brief Reads the settings file.
		void load_settings();
		/// \brief Validates and writes the settings file.
		void save_settings(fim::settings aValues);
		/// \brief Rediscovers the downloader and player.
		void refresh_media_tools();
		/// \brief Shows the data directory in the system file manager.
		void reveal_data_directory();
	signals:
		void shelves_changed(const fim::shelves_projection& aProjection);
		void search_changed(const fim::search_projection& aProjection);
		void library_changed(const fim::library_projection& aProjection);
		void context_changed(const fim::context_projection& aProjection);
		void moments_changed(const fim::moments_projection& aProjection);
		void operation_changed(const fim::operation_projection& aProjection);
		void source_changed(const fim::source_projection& aProjection);
		void collections_changed(const fim::collections_projection& aProjection);
		void imports_changed();
		void topics_changed(const fim::topics_projection& aProjection);
		void topics_planned(const fim::topic_plan_projection& aProjection);
		void agent_checked(const fim::agent_projection& aProjection);
		void caption_batch_changed(const fim::caption_batch& aBatch);
		void settings_changed(const fim::settings_projection& aProjection);
		void preview_changed(const fim::preview_projection& aPreview);

	private:
		struct impl;
		std::unique_ptr<impl> Impl;
	};
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_HOST_HPP
