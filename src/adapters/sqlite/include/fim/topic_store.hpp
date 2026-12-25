#ifndef FIM_SRC_ADAPTERS_SQLITE_INCLUDE_FIM_TOPIC_STORE_HPP
#define FIM_SRC_ADAPTERS_SQLITE_INCLUDE_FIM_TOPIC_STORE_HPP

#include "fim/topics.hpp"
#include <filesystem>
#include <map>
#include <memory>

namespace fim {
	/// \brief Which run read a section, and what read it.
	struct topic_origin
	{
		std::string Run;
		std::string Agent;
		std::string Model;
	};
	/// \brief The topics found in a library's transcripts, by section.
	///
	/// One connection, owned and used by one calling thread. A transcript is named by its source key.
	class topic_store
	{
	public:
		/// \brief Opens or creates a topics file; refuses a foreign or newer one without modifying it.
		explicit topic_store(const std::filesystem::path& aDatabase);
		~topic_store();
		topic_store(const topic_store&)            = delete;
		topic_store& operator=(const topic_store&) = delete;
		/// \brief The sections of a transcript read so far, by fingerprint, with the run that read each.
		std::map<std::int64_t, std::string> sections(std::string_view aSourceKey);
		/// \brief Keeps a section and its topics, replacing whatever covered the same time.
		void save(std::string_view aSourceKey, const transcript_section& aSection, const std::vector<topic>& aTopics, const topic_origin& aOrigin);
		/// \brief Forgets sections a transcript no longer has, after its captions were refreshed.
		void keep_only(std::string_view aSourceKey, const std::vector<transcript_section>& aSections);
		/// \brief The topics of a transcript in time order.
		std::vector<topic> topics(std::string_view aSourceKey);
		/// \brief Every transcript that has been read, even if only in part or without finding a topic.
		std::vector<std::string> sources();
		/// \brief Forgets what was found in some transcripts; returns how many topics that was.
		std::int64_t remove(const std::vector<std::string>& aSourceKeys);

	private:
		struct impl;
		std::unique_ptr<impl> Impl;
	};

	/// \brief Where a data directory keeps its topics. The file exists only once topics have been looked for.
	std::filesystem::path topics_path(const std::filesystem::path& aDirectory);
} // namespace fim

#endif // FIM_SRC_ADAPTERS_SQLITE_INCLUDE_FIM_TOPIC_STORE_HPP
