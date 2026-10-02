#include "fim/host.hpp"
#include "fim/library.hpp"
#include "fim/media_tools.hpp"
#include "fim/worker.hpp"

#include <QMetaObject>
#include <QPointer>
#include <QSaveFile>
#include <QThread>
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
    Worker reads;
    Worker writes;
    std::string last_query;
    SearchMode last_mode{SearchMode::all_words};
    MediaId last_scope{};

    Impl(Host *host, std::string data)
        : owner(host), directory(std::move(data)), database(path(directory) / "library.sqlite3"),
          reads([this] { read_connection.reset(); }), writes([this] { write_connection.reset(); }) {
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
    void refresh() {
        owner->load_library();
        if (!last_query.empty())
            owner->search(last_query, last_mode, last_scope);
    }
};
Host::Host(std::string data_directory, QObject *parent)
    : QObject(parent), impl_(std::make_unique<Impl>(this, std::move(data_directory))) {}
Host::~Host() {
    impl_->session.shutdown();
    impl_->reads.shutdown();
    impl_->writes.shutdown();
}
std::string Host::data_directory() const {
    return impl_->directory;
}
void Host::search(std::string text, SearchMode mode, MediaId scope) {
    impl_->last_query = text;
    impl_->last_mode = mode;
    impl_->last_scope = scope;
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
        query = plan_query(text, mode, scope);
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
        [state, query](std::stop_token stop) { return state->read().search(query, stop); },
        [text](Host &host, SearchPage page, std::string error) {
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
void Host::import_youtube(std::string url, std::string language) {
    emit operation_changed({true, false, "Downloading captions…"});
    auto *state = impl_.get();
    impl_->enqueue<Media>(
        impl_->writes, Channel::mutation,
        [state, url = std::move(url), language = std::move(language)](std::stop_token stop) {
            auto download = download_captions(url, language, stop);
            return state->write().import_track(
                {download.canonical_url, download.title, download.canonical_url}, download.track,
                stop);
        },
        [](Host &host, Media media, std::string error) {
            const bool failed = !error.empty();
            emit host.operation_changed(
                {false, failed, failed ? error : "Imported " + media.title});
            host.impl_->refresh();
        });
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
} // namespace fim
