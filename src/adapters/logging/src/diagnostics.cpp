#include "fim/diagnostics.hpp"
#include <QLockFile>
#include <QString>
#include <array>
#include <fstream>
#include <quill/Backend.h>
#include <quill/Frontend.h>
#include <quill/LogMacros.h>
#include <quill/Logger.h>
#include <quill/sinks/Sink.h>
#include <string_view>

namespace fim::diagnostics {
	namespace {
		// Only the Quill backend writes or rotates the files. Keep at most one
		// previous MiB per entry point and never write through a linked file.
		class private_sink final : public quill::Sink
		{
		public:
			explicit private_sink(std::filesystem::path aPath)
				: Path(std::move(aPath))
			{ }

		private:
			std::filesystem::path Path;
			std::ofstream         Stream;
			bool                  Failed{ };
			void                  write_log(const quill::MacroMetadata*, std::uint64_t, std::string_view, std::string_view, const std::string&, std::string_view, quill::LogLevel, std::string_view, std::string_view, const std::vector<std::pair<std::string, std::string>>*, std::string_view, std::string_view aStatement) override
			{
				namespace fs = std::filesystem;
				if (Failed || aStatement.size() > 1024) {
					return;
				}
				try {
					if (!Stream.is_open()) {
						Stream.open(Path, std::ios::binary | std::ios::app | std::ios::ate);
					}
					if (!Stream) {
						Failed = true;
						return;
					}
					if (Stream.tellp() + static_cast<std::streamoff>(aStatement.size()) > 1024 * 1024) {
						Stream.close();
						auto previous = Path;
						previous.replace_extension(".previous.jsonl");
						if (fs::is_regular_file(fs::symlink_status(previous))) {
							fs::remove(previous);
						}
						fs::rename(Path, previous);
						Stream.open(Path, std::ios::binary | std::ios::app);
					}
					Stream.write(aStatement.data(), static_cast<std::streamsize>(aStatement.size()));
					Stream.flush();
					Failed = !Stream;
				} catch (...) {
					Failed = true;
				}
			}
			void flush_sink() override { }
			void run_periodic_tasks() override { }
		};
		struct options : quill::FrontendOptions
		{
			static constexpr auto        queue_type             = quill::QueueType::BoundedDropping;
			static constexpr std::size_t initial_queue_capacity = 64U * 1024U;
		};
		using frontend = quill::FrontendImpl<options>;
		// Main owns the session. No producers exist during startup or teardown.
		frontend::logger_t*  g_logger{ };
		constexpr std::array kNames{ "start", "stop", "discovery", "captions", "caption_http", "chess_index", "file_import", "media_process" };
	}
	struct session::impl
	{
		QLockFile Lock;
		bool      Started{ };
		explicit impl(const std::filesystem::path& aPath)
			: Lock(QString::fromStdString(aPath.string() + ".lock"))
		{ }
		~impl()
		{
			if (Started) {
				g_logger = nullptr;
				quill::Backend::stop();
			}
		}
	};
	session::session(const std::filesystem::path& aProfile, bool aCli) noexcept
	{
		try {
			namespace fs = std::filesystem;
			if (aProfile.empty() || g_logger) {
				return;
			}
			const auto folder  = aProfile / "logs";
			const bool created = fs::create_directories(folder);
			if (!fs::is_directory(fs::symlink_status(folder))) {
				return;
			}
			if (created) {
				fs::permissions(folder, fs::perms::owner_all, fs::perm_options::replace);
			}
			if ((fs::status(folder).permissions() & (fs::perms::group_all | fs::perms::others_all)) != fs::perms::none) {
				return;
			}
			const auto path = folder / (aCli ? "cli.jsonl" : "desktop.jsonl");
			Impl            = std::make_unique<impl>(path);
			if (!Impl->Lock.tryLock()) {
				return;
			}
			const auto status = fs::symlink_status(path);
			if (fs::exists(status) && (!fs::is_regular_file(status) || fs::hard_link_count(path) != 1)) {
				return;
			}
			quill::BackendOptions backend;
			backend.transit_event_buffer_initial_capacity = 32;
			backend.transit_events_soft_limit             = 128;
			backend.transit_events_hard_limit             = 128;
			backend.check_backend_singleton_instance      = false;
			backend.error_notifier                        = [](const std::string&) { };
			quill::Backend::start(backend);
			Impl->Started = true;
			auto sink     = std::make_shared<private_sink>(path);
			g_logger      = frontend::create_or_get_logger("fim", std::move(sink), quill::PatternFormatterOptions{ R"json({"time":"%(time)","version":")json" DIAGNOSTIC_VERSION R"json(","event":%(message)})json", "%Y-%m-%dT%H:%M:%S.%QmsZ", quill::Timezone::GmtTime });
			record(event::start);
		} catch (...) {
			// A read-only profile or missing diagnostic file cannot block the application.
			Impl.reset();
		}
	}
	session::~session()
	{
		if (Impl && Impl->Started) {
			record(event::stop);
		}
	}
	void record(event aEvent, int aResult) noexcept
	{
		if (!g_logger) {
			return;
		}
		try {
			LOG_INFO(g_logger, R"json("{}", "result":{})json", std::string_view{ kNames.at(static_cast<std::size_t>(aEvent)) }, aResult);
		} catch (...) {
			// Diagnostics remain best effort even under memory pressure.
		}
	}
}
