#include "fim/topic_finder.hpp"
#include "fim/agent.hpp"
#include "fim/library.hpp"
#include "fim/shelf_store.hpp"
#include "fim/topic_store.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <fmt/format.h>
#include <set>

namespace fim {
	namespace {
		using read_sections = std::map<std::int64_t, std::string>;

		/// The shelf a transcript is on right now. Not knowing is an error, never permission.
		shelf shelf_of(const std::filesystem::path& aDirectory, std::string_view aSourceKey)
		{
			const auto file = shelves_path(aDirectory);
			if (!std::filesystem::exists(file)) {
				return { library_shelf, "Library", "", false, 0 };
			}
			shelf_store store(file);
			const auto  shelves = store.shelves();
			const auto* found   = find_shelf(shelves, store.shelf_of(recording_of(aSourceKey)));
			if (!found) {
				throw error("Could not tell which shelf a transcript is on");
			}
			return *found;
		}
		bool allows(const shelf& aShelf, const topic_request& aRequest)
		{
			return aRequest.Standing ? aShelf.Topics == topic_policy::always : aShelf.Topics != topic_policy::never;
		}
		bool done(const read_sections& aRead, const transcript_section& aSection, const topic_request& aRequest)
		{
			const auto found = aRead.find(aSection.Fingerprint);
			return found != aRead.end() && (aRequest.Again.empty() || found->second == aRequest.Again);
		}
		std::unique_ptr<topic_store> open_topics(const std::filesystem::path& aDirectory)
		{
			const auto file = topics_path(aDirectory);
			return std::filesystem::exists(file) ? std::make_unique<topic_store>(file) : nullptr;
		}
		/// Captions in two languages, or from two tools, would give one recording two sets of topics.
		std::vector<media> one_of_each(library& aLibrary, shelf_id aShelf, topic_store* aTopics, std::stop_token aStop)
		{
			std::set<std::string> read;
			if (aTopics) {
				for (auto& source : aTopics->sources()) {
					read.insert(std::move(source));
				}
			}
			std::vector<media>                 chosen;
			std::map<std::string, std::size_t> places;
			for (std::size_t offset = 0;;) {
				if (aStop.stop_requested()) {
					throw error("Cancelled");
				}
				auto page = aLibrary.list_media(offset, 200, aShelf);
				for (auto& item : page.Media) {
					const auto [place, fresh] = places.emplace(recording_of(item.SourceKey), chosen.size());
					if (fresh) {
						chosen.push_back(std::move(item));
						continue;
					}
					auto&      other = chosen[place->second];
					const bool known = read.contains(item.SourceKey);
					if (known != read.contains(other.SourceKey) ? known : item.CueCount > other.CueCount) {
						other = std::move(item);
					}
				}
				offset += page.Media.size();
				if (page.Media.empty() || static_cast<std::int64_t>(offset) >= page.Total) {
					return chosen;
				}
			}
		}
	} // namespace

	topic_plan plan_topics(const std::filesystem::path& aDirectory, library& aLibrary, const topic_request& aRequest, std::stop_token aStop)
	{
		const auto         topics = open_topics(aDirectory);
		std::vector<media> wanted;
		if (aRequest.Sources.empty()) {
			if (aRequest.Shelf != all_shelves && std::filesystem::exists(shelves_path(aDirectory))) {
				shelf_store(shelves_path(aDirectory)).shelves(); // Brings a file from an earlier version up to date.
				aLibrary.use_shelves(shelves_path(aDirectory));
				wanted = one_of_each(aLibrary, aRequest.Shelf, topics.get(), aStop);
			} else if (aRequest.Shelf == all_shelves || aRequest.Shelf == library_shelf) {
				wanted = one_of_each(aLibrary, all_shelves, topics.get(), aStop);
			}
		} else {
			for (const auto& source : aRequest.Sources) {
				// One removed since it was chosen has nothing left to read.
				if (auto found = aLibrary.find_source(source); found && std::ranges::find(wanted, found->Id, &media::Id) == wanted.end()) {
					wanted.push_back(std::move(*found));
				}
			}
		}
		topic_plan plan;
		for (auto& item : wanted) {
			if (!item.CueCount) {
				continue;
			}
			if (aStop.stop_requested()) {
				throw error("Cancelled");
			}
			if (!allows(shelf_of(aDirectory, item.SourceKey), aRequest)) {
				++plan.Refused;
				continue;
			}
			const auto read     = topics ? topics->sections(item.SourceKey) : read_sections{ };
			const auto sections = read.empty() ? std::vector<transcript_section>{ } : plan_sections(aLibrary.read_all(item.Id));
			if (!read.empty() && std::ranges::all_of(sections, [&](const auto& aSection) { return done(read, aSection, aRequest); })) {
				++plan.AlreadyRead;
				continue;
			}
			plan.DurationMs += item.DurationMs;
			plan.Transcripts.push_back(std::move(item));
		}
		return plan;
	}

	std::vector<proposed_topic> read_agent_reply(std::string_view aReply)
	{
		std::vector<proposed_topic> proposed;
		bool                        nothing{ };
		const auto                  add = [&](const QJsonValue& aValue) {
			const auto object = aValue.toObject();
			if (object.value("none").toBool()) {
				nothing = true;
				return;
			}
			const auto text = [&](const char* aKey) { return object.value(aKey).toString().toStdString(); };
			proposed.push_back({ text("start"), text("end"), text("topic"), text("quote"),
								 object.value("start").isString() && object.value("end").isString() && object.value("topic").isString() && object.value("quote").isString() });
		};
		const auto reply = QByteArray(aReply.data(), static_cast<qsizetype>(aReply.size()));
		for (const auto& raw : reply.split('\n')) {
			auto line = raw.trimmed();
			// Some models wrap the lines in a code block or an array.
			while (line.endsWith(',')) {
				line.chop(1);
			}
			if (line.isEmpty() || line.startsWith("```") || line == "[" || line == "]") {
				continue;
			}
			const auto document = QJsonDocument::fromJson(line);
			if (document.isArray()) {
				for (const auto& value : document.array()) {
					add(value);
				}
			} else {
				add(document.object());
			}
		}
		if (proposed.empty() && !nothing) {
			throw error("The agent's reply was empty.");
		}
		return proposed;
	}

	topic_report find_topics(const std::filesystem::path& aDirectory, library& aLibrary, const topic_request& aRequest, std::stop_token aStop,
							 const std::function<void(const std::string&, int)>& aProgress, const agent_call& aAsk)
	{
		topic_report report;
		topic_plan   plan;
		try {
			plan = plan_topics(aDirectory, aLibrary, aRequest, aStop);
		} catch (const error&) {
			if (!aStop.stop_requested()) {
				throw;
			}
			report.Cancelled = true;
			return report;
		}
		report.Transcripts = plan.Transcripts.size();
		report.AlreadyRead = plan.AlreadyRead;
		report.Refused     = plan.Refused;
		if (plan.Transcripts.empty()) {
			return report;
		}
		topic_store        store(topics_path(aDirectory));
		const topic_origin origin{ aRequest.Again, aRequest.Agent, aRequest.Model };
		int                failures{ };
		std::size_t        number{ };
		for (const auto& item : plan.Transcripts) {
			++number;
			const auto  sections = plan_sections(aLibrary.read_all(item.Id));
			const auto  read     = store.sections(item.SourceKey);
			std::size_t left{ }, part{ };
			bool        refused{ };
			for (const auto& section : sections) {
				++part;
				if (done(read, section, aRequest)) {
					continue;
				}
				if (aStop.stop_requested()) {
					report.Cancelled = true;
					return report;
				}
				const auto shelf = shelf_of(aDirectory, item.SourceKey);
				if (!allows(shelf, aRequest)) {
					refused = true;
					break;
				}
				aProgress(fmt::format("Reading {} of {}{}: {}", number, plan.Transcripts.size(), sections.size() > 1 ? fmt::format(", part {} of {}", part, sections.size()) : "", item.Title),
						  static_cast<int>((1000 * ((number - 1) * sections.size() + part - 1)) / (plan.Transcripts.size() * sections.size())));
				try {
					const auto prompt  = topic_prompt(section, item.Title, aRequest.Instructions, shelf.TopicNote);
					const auto checked = check_topics(section, read_agent_reply((aAsk ? aAsk : agent_call(ask_agent))(aRequest.Agent, aRequest.Model, prompt, aStop)));
					report.Dropped += static_cast<std::size_t>(checked.dropped());
					if (checked.Topics.empty() && checked.dropped()) {
						throw error("Nothing the agent replied could be matched to the transcript.");
					}
					store.save(item.SourceKey, section, checked.Topics, origin);
					report.Topics += checked.Topics.size();
					failures = 0;
				} catch (const agent_unavailable& problem) {
					report.Problem = problem.what();
					return report;
				} catch (const error& problem) {
					if (aStop.stop_requested()) {
						report.Cancelled = true;
						return report;
					}
					++left;
					report.Problem = problem.what();
					if (++failures == 3) {
						return report;
					}
				}
			}
			if (refused) {
				++report.Refused;
				--report.Transcripts;
			} else if (!left) {
				store.keep_only(item.SourceKey, sections);
				++report.Finished;
			}
		}
		return report;
	}
	std::string topic_summary(const topic_report& aReport)
	{
		const auto  count = [](std::size_t aCount, std::string_view aOne) { return fmt::format("{} {}{}", aCount, aOne, aCount == 1 ? "" : "s"); };
		std::string summary;
		if (aReport.Transcripts || aReport.Topics) {
			summary = aReport.Finished == aReport.Transcripts ? fmt::format("Found {} in {}.", count(aReport.Topics, "topic"), count(aReport.Transcripts, "transcript"))
															  : fmt::format("Found {}. Read {} of {} to the end.", count(aReport.Topics, "topic"), aReport.Finished, count(aReport.Transcripts, "transcript"));
		} else if (aReport.AlreadyRead) {
			summary = "Nothing new to read.";
		} else if (!aReport.Refused) {
			summary = "There is no transcript to read.";
		}
		const auto add = [&summary](const std::string& aSentence) { summary += (summary.empty() ? "" : " ") + aSentence; };
		if (aReport.Dropped) {
			add(fmt::format("Dropped {} that did not match the transcript.", aReport.Dropped));
		}
		if (aReport.Refused) {
			add(fmt::format("Left out {} because of a shelf's setting.", aReport.Refused));
		}
		if (!aReport.Problem.empty()) {
			add(aReport.Problem);
		}
		return summary;
	}
	std::int64_t remove_topics(const std::filesystem::path& aDirectory, const std::vector<std::string>& aSources)
	{
		const auto store = open_topics(aDirectory);
		return store ? store->remove(aSources) : 0;
	}
} // namespace fim
