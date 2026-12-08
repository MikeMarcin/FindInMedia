#include "fim/host.hpp"
#include "fim/library.hpp"
#include "fim/media_tools.hpp"
#include "fim/settings_store.hpp"
#include "fim/worker.hpp"
#include "fim/youtube_sources.hpp"

#include <QDesktopServices>
#include <QMetaObject>
#include <QPointer>
#include <QSaveFile>
#include <QThread>
#include <QUrl>
#include <algorithm>
#include <filesystem>

namespace fim {
namespace {
std::filesystem::path path(std::string_view value) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t *>(value.data()), value.size()));
}
std::string utf8(const std::filesystem::path &value) {
    const auto bytes = value.u8string();
    return {reinterpret_cast<const char *>(bytes.data()), bytes.size()};
}
template <class F> void post(QPointer<Host> owner, F fn) {
    if (!owner)
        return;
    QMetaObject::invokeMethod(
        owner.data(),
        [owner, fn = std::move(fn)]() mutable {
            if (owner)
                fn(*owner);
        },
        Qt::QueuedConnection);
}
struct ImportSummary {
    int imported{};
    int warnings{};
    std::vector<std::string> errors;
};
} // namespace
struct Host::Impl {
    Host *owner;
    const std::string directory;
    const std::filesystem::path database;
    Session session;
    std::unique_ptr<Library> read_connection;
    std::unique_ptr<Library> write_connection;
    std::unique_ptr<SourceCatalog> read_catalog;
    std::unique_ptr<SourceCatalog> write_catalog;
    Worker reads;
    Worker writes;
    Worker preferences;
    SettingsProjection settings;
    std::string last_query;
    SearchMode last_mode{SearchMode::all_words};
    MediaId last_scope{};
    std::string last_source_scope;
    bool last_caption_variants{};

    Impl(Host *host, std::string data)
        : owner(host), directory(std::move(data)), database(path(directory) / "library.sqlite3"),
          reads([this] {
              read_connection.reset();
              read_catalog.reset();
          }),
          writes([this] {
              write_connection.reset();
              write_catalog.reset();
          }) {
        settings.filename = utf8(path(directory) / "settings.json");
    }
    Library &read() {
        if (!read_connection)
            read_connection = std::make_unique<Library>(database);
        return *read_connection;
    }
    Library &write() {
        if (!write_connection)
            write_connection = std::make_unique<Library>(database);
        return *write_connection;
    }
    SourceCatalog &sources(bool writing) {
        auto &connection = writing ? write_catalog : read_catalog;
        if (!connection)
            connection =
                std::make_unique<SourceCatalog>(path(directory) / "youtube-sources.sqlite");
        return *connection;
    }
    template <class T, class Effect, class Receiver>
    void enqueue(Worker &lane, Channel channel, Effect effect, Receiver receive) {
        Q_ASSERT(QThread::currentThread() == owner->thread());
        const auto ticket = session.begin(channel);
        if (!ticket.generation) {
            if (session.alive())
                emit owner->operation_changed(
                    {true, true, "An import or export is already running"});
            return;
        }
        const QPointer<Host> guard(owner);
        const bool accepted = lane.submit(channel, [guard, ticket, effect = std::move(effect),
                                                    receive](std::stop_token stop) mutable {
            T value{};
            std::string error;
            try {
                if (stop.stop_requested())
                    throw Error("Cancelled");
                if constexpr (std::is_invocable_v<Effect, std::stop_token, Ticket>)
                    value = effect(stop, ticket);
                else
                    value = effect(stop);
            } catch (const std::exception &e) {
                error = e.what();
            } catch (...) {
                error = "Unexpected failure";
            }
            post(guard, [ticket, value = std::move(value), error = std::move(error),
                         receive](Host &host) mutable {
                if (host.impl_->session.complete(ticket))
                    receive(host, std::move(value), std::move(error));
            });
        });
        if (!accepted && session.complete(ticket))
            receive(*owner, T{}, "Too many queued tasks; try again");
    }
    void complete_batch(CaptionBatch batch, std::string error) {
        emit owner->caption_batch_changed(batch);
        std::size_t done{}, unfinished{};
        for (const auto &item : batch.items) {
            done += item.state == "imported" || item.state == "skipped";
            unfinished += item.state != "imported" && item.state != "skipped";
        }
        const auto message = error.empty()
                                 ? "YouTube import: " + std::to_string(done) + " completed, " +
                                       std::to_string(unfinished) + " unfinished; batch " + batch.id
                                 : error;
        emit owner->operation_changed({false, !error.empty() || unfinished > 0, message});
        refresh();
    }
    void refresh() {
        owner->load_library();
        owner->load_collections();
        if (!last_query.empty())
            owner->search(last_query, last_mode, last_scope, last_source_scope,
                          last_caption_variants);
    }
};
Host::Host(std::string data_directory, QObject *parent)
    : QObject(parent), impl_(std::make_unique<Impl>(this, std::move(data_directory))) {
    load_settings();
}
Host::~Host() {
    impl_->session.shutdown();
    impl_->reads.shutdown();
    impl_->writes.shutdown();
    impl_->preferences.shutdown();
}
std::string Host::data_directory() const {
    return impl_->directory;
}
const SettingsProjection &Host::settings() const {
    return impl_->settings;
}
void Host::load_settings() {
    if (impl_->session.pending(Channel::settings))
        return;
    impl_->settings.busy = true;
    emit settings_changed(impl_->settings);
    const auto filename = impl_->settings.filename;
    impl_->enqueue<SettingsProjection>(
        impl_->preferences, Channel::settings,
        [filename](std::stop_token) {
            const auto stored = read_settings(filename);
            const auto tools = discover_media_tools();
            return SettingsProjection{stored.values,    true,         false,
                                      stored.writable,  stored.error, filename,
                                      tools.downloader, tools.player};
        },
        [](Host &host, SettingsProjection result, std::string error) {
            if (!error.empty()) {
                result = host.impl_->settings;
                result.ready = true;
                result.busy = false;
                result.error = std::move(error);
            }
            host.impl_->settings = std::move(result);
            emit host.settings_changed(host.impl_->settings);
        });
}
void Host::save_settings(Settings values) {
    auto &projection = impl_->settings;
    if (!projection.ready || projection.busy)
        return;
    try {
        if (!projection.writable)
            throw Error("This settings file uses an unsupported version and cannot be overwritten");
        validate_settings(values);
    } catch (const Error &error) {
        projection.error = error.what();
        emit settings_changed(projection);
        return;
    }
    projection.busy = true;
    projection.error.clear();
    emit settings_changed(projection);
    const auto filename = projection.filename;
    impl_->enqueue<Settings>(
        impl_->preferences, Channel::settings,
        [filename, values = std::move(values)](std::stop_token stop) {
            write_settings(filename, values, stop);
            return values;
        },
        [](Host &host, Settings values, std::string error) {
            auto &current = host.impl_->settings;
            current.busy = false;
            current.error = std::move(error);
            if (current.error.empty())
                current.values = std::move(values);
            emit host.settings_changed(current);
        });
}
void Host::reveal_data_directory() {
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(impl_->directory))))
        emit operation_changed(
            {impl_->session.pending(Channel::mutation), true, "Could not open the library folder"});
}
void Host::refresh_media_tools() {
    auto &projection = impl_->settings;
    if (!projection.ready || projection.busy)
        return;
    projection.busy = true;
    emit settings_changed(projection);
    impl_->enqueue<MediaTools>(
        impl_->preferences, Channel::settings,
        [](std::stop_token) { return discover_media_tools(); },
        [](Host &host, MediaTools tools, std::string error) {
            auto &current = host.impl_->settings;
            current.busy = false;
            if (error.empty()) {
                current.downloader = std::move(tools.downloader);
                current.player = std::move(tools.player);
            } else {
                current.error = std::move(error);
            }
            emit host.settings_changed(current);
        });
}
void Host::search(std::string text, SearchMode mode, MediaId scope, std::string source_scope,
                  bool caption_variants) {
    impl_->last_query = text;
    impl_->last_mode = mode;
    impl_->last_scope = scope;
    impl_->last_source_scope = source_scope;
    impl_->last_caption_variants = caption_variants;
    impl_->session.cancel(Channel::context);
    impl_->reads.cancel(Channel::context);
    emit context_changed({});
    if (text.empty()) {
        impl_->session.cancel(Channel::search);
        impl_->reads.cancel(Channel::search);
        emit search_changed({{}, false, false, "", ""});
        return;
    }
    Query query;
    try {
        query =
            plan_query(text, mode, scope, impl_->settings.values.result_limit, caption_variants);
    } catch (const Error &e) {
        impl_->session.cancel(Channel::search);
        impl_->reads.cancel(Channel::search);
        emit search_changed({{}, false, false, text, e.what()});
        return;
    }
    emit search_changed({{}, false, true, text, ""});
    auto *state = impl_.get();
    impl_->enqueue<SearchPage>(
        impl_->reads, Channel::search,
        [state, query, source_scope](std::stop_token stop) {
            if (source_scope.empty())
                return state->read().search(query, stop);
            auto bindings = state->sources(false).bindings(source_scope);
            return state->read().search(query, stop, &bindings);
        },
        [text](Host &host, SearchPage page, std::string error) {
            if (error.empty())
                error = page.warning;
            emit host.search_changed(
                {std::move(page.hits), page.has_more, false, text, std::move(error)});
        });
}
void Host::load_library(std::size_t offset) {
    auto *state = impl_.get();
    impl_->enqueue<MediaPage>(
        impl_->reads, Channel::library,
        [state, offset](std::stop_token) { return state->read().list_media(offset); },
        [offset](Host &host, MediaPage page, std::string error) {
            emit host.library_changed(
                {std::move(page.media), page.total, offset, std::move(error)});
        });
}
void Host::show_context(MediaId media_id, int ordinal) {
    emit context_changed({});
    auto *state = impl_.get();
    impl_->enqueue<ContextProjection>(
        impl_->reads, Channel::context,
        [state, media_id, ordinal](std::stop_token stop) {
            if (stop.stop_requested())
                throw Error("Cancelled");
            return ContextProjection{state->read().media(media_id),
                                     state->read().cues(media_id, std::max(0, ordinal - 5), 100),
                                     ordinal, ""};
        },
        [](Host &host, ContextProjection context, std::string error) {
            context.error = std::move(error);
            emit host.context_changed(context);
        });
}
void Host::import_files(std::vector<std::string> paths) {
    if (paths.empty())
        return;
    if (paths.size() > 32) {
        emit operation_changed({false, true, "Import at most 32 files at a time"});
        return;
    }
    emit operation_changed({true, false, "Importing captions…"});
    auto *state = impl_.get();
    impl_->enqueue<ImportSummary>(
        impl_->writes, Channel::mutation,
        [state, paths = std::move(paths)](std::stop_token stop) {
            ImportSummary summary;
            for (const auto &name : paths) {
                if (stop.stop_requested())
                    throw Error("Cancelled; any completed imports remain in the library");
                try {
                    const auto input = path(name);
                    if (!std::filesystem::is_regular_file(input))
                        throw Error("File is missing");
                    auto captions = input;
                    std::string playback;
                    const auto extension =
                        QString::fromStdString(input.extension().string()).toLower();
                    if (extension != ".vtt" && extension != ".srt") {
                        playback = utf8(std::filesystem::weakly_canonical(input));
                        captions.replace_extension(".vtt");
                        if (!std::filesystem::is_regular_file(captions))
                            captions.replace_extension(".srt");
                        if (!std::filesystem::is_regular_file(captions))
                            throw Error(
                                "No matching .vtt or .srt sidecar; add one beside this media file");
                    } else {
                        for (const auto *ext :
                             {".mp4", ".mkv", ".webm", ".mp3", ".wav", ".m4a", ".mov"}) {
                            auto media_path = input;
                            media_path.replace_extension(ext);
                            if (std::filesystem::is_regular_file(media_path)) {
                                playback = utf8(std::filesystem::weakly_canonical(media_path));
                                break;
                            }
                        }
                    }
                    const auto track =
                        parse_captions(read_caption_file(captions), caption_format(captions));
                    state->write().import_track({utf8(std::filesystem::weakly_canonical(captions)),
                                                 utf8(input.stem()), playback},
                                                track, stop);
                    ++summary.imported;
                    summary.warnings += static_cast<int>(track.warnings.size());
                } catch (const std::exception &e) {
                    if (stop.stop_requested())
                        throw Error("Cancelled; any completed imports remain in the library");
                    if (summary.errors.size() < 5)
                        summary.errors.push_back(utf8(path(name).filename()) + ": " + e.what());
                }
            }
            return summary;
        },
        [](Host &host, ImportSummary summary, std::string error) {
            const bool failed = !error.empty() || !summary.errors.empty();
            std::string message = std::move(error);
            if (message.empty()) {
                message = "Imported " + std::to_string(summary.imported) +
                          (summary.imported == 1 ? " item" : " items");
                if (summary.warnings)
                    message += "; skipped caption blocks: " + std::to_string(summary.warnings);
                for (const auto &failure : summary.errors)
                    message += "\n" + failure;
            }
            emit host.operation_changed({false, failed, message});
            host.impl_->refresh();
        });
}
void Host::cancel_source_discovery() {
    impl_->session.cancel(Channel::discovery);
    impl_->reads.cancel(Channel::discovery);
    emit source_changed({});
}
void Host::resolve_youtube(std::string url, std::size_t offset, bool playlist_scope) {
    emit source_changed({{}, true, ""});
    auto *state = impl_.get();
    impl_->enqueue<SourcePage>(
        impl_->reads, Channel::discovery,
        [state, url = std::move(url), offset, playlist_scope](std::stop_token stop) {
            auto page = resolve_youtube_source(url, offset, playlist_scope, stop);
            state->sources(false).save_page(page);
            return page;
        },
        [](Host &host, SourcePage page, std::string error) {
            emit host.source_changed({std::move(page), false, std::move(error)});
        });
}
void Host::load_collections(std::size_t offset) {
    auto *state = impl_.get();
    impl_->enqueue<std::vector<Collection>>(
        impl_->reads, Channel::collections,
        [state, offset](std::stop_token) { return state->sources(false).collections(offset); },
        [offset](Host &host, std::vector<Collection> values, std::string error) {
            emit host.collections_changed({std::move(values), offset, std::move(error)});
        });
}
void Host::import_collection(SourcePage page, std::vector<std::string> urls, std::string language,
                             bool refresh) {
    emit operation_changed({true, false, "Importing YouTube captions…"});
    auto *state = impl_.get();
    const QPointer<Host> guard(this);
    impl_->enqueue<CaptionBatch>(
        impl_->writes, Channel::mutation,
        [state, guard, page = std::move(page), urls = std::move(urls),
         language = std::move(language), refresh](std::stop_token stop, Ticket ticket) mutable {
            auto batch = create_caption_batch(state->sources(true), std::move(page), urls,
                                              std::move(language), refresh);
            return run_caption_batch(state->sources(true), state->write(), std::move(batch), stop,
                                     [guard, ticket](const CaptionBatch &b) {
                                         post(guard, [ticket, b](Host &host) {
                                             if (host.impl_->session.current(ticket)) {
                                                 emit host.caption_batch_changed(b);
                                                 std::size_t done{};
                                                 for (const auto &i : b.items)
                                                     done += i.state != "pending";
                                                 emit host.operation_changed(
                                                     {true, false,
                                                      "Importing captions " + std::to_string(done) +
                                                          "/" + std::to_string(b.items.size()) +
                                                          "; batch " + b.id});
                                             }
                                         });
                                     });
        },
        [](Host &host, CaptionBatch batch, std::string error) {
            host.impl_->complete_batch(std::move(batch), std::move(error));
        });
}
void Host::resume_youtube(std::string batch_id) {
    emit operation_changed({true, false, "Resuming YouTube captions…"});
    auto *state = impl_.get();
    const QPointer<Host> guard(this);
    impl_->enqueue<CaptionBatch>(
        impl_->writes, Channel::mutation,
        [state, guard, batch_id = std::move(batch_id)](std::stop_token stop, Ticket ticket) {
            return run_caption_batch(state->sources(true), state->write(),
                                     state->sources(true).batch(batch_id), stop,
                                     [guard, ticket](const CaptionBatch &b) {
                                         post(guard, [ticket, b](Host &host) {
                                             if (host.impl_->session.current(ticket))
                                                 emit host.caption_batch_changed(b);
                                         });
                                     });
        },
        [](Host &host, CaptionBatch batch, std::string error) {
            host.impl_->complete_batch(std::move(batch), std::move(error));
        });
}
void Host::import_youtube(std::string url, std::string language) {
    // Compatibility entrypoint retains the old single-video behavior without discovery dependency.
    SourcePage page;
    page.source = plan_youtube_source(url);
    if (page.source.kind != SourceKind::video) {
        emit operation_changed({false, true, "Discover the collection and select videos first"});
        return;
    }
    page.title = "YouTube video";
    SourceEntry e;
    e.source = page.source;
    e.title = page.title;
    page.entries.push_back(e);
    import_collection(std::move(page), {e.source.url}, std::move(language));
}

void Host::export_media(MediaId id, std::string output, std::string format) {
    emit operation_changed({true, false, "Exporting transcript…"});
    auto *state = impl_.get();
    impl_->enqueue<std::string>(
        impl_->writes, Channel::mutation,
        [state, id, output = std::move(output), format = std::move(format)](std::stop_token stop) {
            const auto text =
                export_transcript(state->write().media(id), state->write().all_cues(id), format);
            if (stop.stop_requested())
                throw Error("Cancelled");
            QSaveFile file(QString::fromUtf8(output.data(), static_cast<qsizetype>(output.size())));
            if (!file.open(QIODevice::WriteOnly))
                throw Error(file.errorString().toStdString());
            if (file.write(text.data(), static_cast<qint64>(text.size())) !=
                static_cast<qint64>(text.size()))
                throw Error(file.errorString().toStdString());
            if (stop.stop_requested()) {
                file.cancelWriting();
                throw Error("Cancelled");
            }
            if (!file.commit())
                throw Error(file.errorString().toStdString());
            return output;
        },
        [](Host &host, std::string output, std::string error) {
            const bool failed = !error.empty();
            emit host.operation_changed(
                {false, failed, failed ? error : "Exported transcript to " + output});
        });
}
void Host::open_media(MediaId id, Milliseconds time) {
    time = playback_start(time, impl_->settings.values.playback_lead_in_seconds);
    auto *state = impl_.get();
    impl_->enqueue<Media>(
        impl_->reads, Channel::opening,
        [state, id](std::stop_token) { return state->read().media(id); },
        [time](Host &host, Media media, std::string error) {
            try {
                if (!error.empty())
                    throw Error(error);
                emit host.operation_changed({host.impl_->session.pending(Channel::mutation), false,
                                             open_playback(media.playback_uri, time)});
            } catch (const std::exception &e) {
                emit host.operation_changed(
                    {host.impl_->session.pending(Channel::mutation), true, e.what()});
            }
        });
}
void Host::cancel_operation() {
    impl_->writes.cancel(Channel::mutation);
}
void Host::open_source(std::string uri, Milliseconds time) {
    Q_ASSERT(QThread::currentThread() == thread());
    try {
        if (uri.size() > 4096 || time < 0 || time > 604'800'000)
            throw Error("Invalid source playback request");
        time = playback_start(time, impl_->settings.values.playback_lead_in_seconds);
        emit operation_changed(
            {impl_->session.pending(Channel::mutation), false, open_playback(uri, time)});
    } catch (const std::exception &e) {
        emit operation_changed({impl_->session.pending(Channel::mutation), true, e.what()});
    }
}
} // namespace fim
