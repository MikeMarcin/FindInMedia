#include "fim/host.hpp"
#include "fim/media_tools.hpp"
#include "fim/models.hpp"
#include "fim/window.hpp"

#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QSignalSpy>
#include <QTableView>
#include <QTemporaryDir>
#include <QtTest>

class HostTests final : public QObject {
    Q_OBJECT
  private slots:
    void sidecar_import() {
        QTemporaryDir directory;
        QFile media(directory.path() + "/talk.mp4");
        QVERIFY(media.open(QIODevice::WriteOnly));
        media.write("disposable media fixture");
        media.close();
        QVERIFY(QFile::copy(QString::fromUtf8(FIM_FIXTURES) + "/simple.vtt",
                            directory.path() + "/talk.vtt"));
        fim::Host host((directory.path() + "/library").toStdString());
        int terminals{};
        bool failed{};
        QObject::connect(&host, &fim::Host::operation_changed, &host, [&](const auto &p) {
            if (!p.busy) {
                ++terminals;
                failed = p.error;
            }
        });
        host.import_files({(directory.path() + "/talk.mp4").toStdString()});
        QTRY_COMPARE_WITH_TIMEOUT(terminals, 1, 5000);
        QVERIFY(!failed);
        fim::LibraryProjection library;
        QObject::connect(&host, &fim::Host::library_changed, &host,
                         [&](const auto &p) { library = p; });
        host.load_library();
        QTRY_COMPARE_WITH_TIMEOUT(library.total, std::int64_t(1), 5000);
        QCOMPARE(library.media.front().title, std::string("talk"));
        QCOMPARE(library.media.front().cue_count, 4);
        QVERIFY(library.media.front().playback_uri.ends_with("/talk.mp4"));
        host.import_files({(directory.path() + "/missing.mp4").toStdString()});
        QTRY_COMPARE_WITH_TIMEOUT(terminals, 2, 5000);
        QVERIFY(failed);
    }
    void public_host() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        fim::Host host(directory.path().toStdString());
        std::vector<fim::OperationProjection> terminal;
        QObject::connect(&host, &fim::Host::operation_changed, &host, [&](const auto &p) {
            if (!p.busy)
                terminal.push_back(p);
        });
        host.import_files({std::string(FIM_FIXTURES) + "/simple.vtt"});
        QTRY_COMPARE_WITH_TIMEOUT(terminal.size(), std::size_t(1), 5000);
        QVERIFY(!terminal.back().error);
        fim::LibraryProjection library;
        QObject::connect(&host, &fim::Host::library_changed, &host,
                         [&](const auto &p) { library = p; });
        host.load_library();
        QTRY_COMPARE_WITH_TIMEOUT(library.total, std::int64_t(1), 5000);
        QVERIFY(library.error.empty());
        const auto id = library.media.front().id;
        std::vector<fim::SearchProjection> searches;
        QObject::connect(&host, &fim::Host::search_changed, &host, [&](const auto &p) {
            if (!p.busy)
                searches.push_back(p);
        });
        host.search("rollback");
        host.search("server");
        QTRY_COMPARE_WITH_TIMEOUT(searches.size(), std::size_t(1), 5000);
        QCOMPARE(searches.back().query, std::string("server"));
        QCOMPARE(searches.back().hits.size(), std::size_t(1));
        QCOMPARE(searches.back().hits.front().start_ms, fim::Milliseconds(8500));
        std::vector<fim::ContextProjection> contexts;
        QObject::connect(&host, &fim::Host::context_changed, &host, [&](const auto &p) {
            if (p.media.id)
                contexts.push_back(p);
        });
        host.show_context(id, 0);
        host.show_context(id, 2);
        QTRY_COMPARE_WITH_TIMEOUT(contexts.size(), std::size_t(1), 5000);
        QCOMPARE(contexts.back().selected_ordinal, 2);
        const auto output = directory.path() + "/transcript.vtt";
        host.export_media(id, output.toStdString(), "vtt");
        QTRY_COMPARE_WITH_TIMEOUT(terminal.size(), std::size_t(2), 5000);
        QVERIFY(!terminal.back().error);
        QFile export_file(output);
        QVERIFY(export_file.open(QIODevice::ReadOnly));
        const auto preserved = export_file.readAll();
        QVERIFY(preserved.startsWith("WEBVTT"));
        export_file.close();
        host.export_media(id, output.toStdString(), "html");
        QTRY_COMPARE_WITH_TIMEOUT(terminal.size(), std::size_t(3), 5000);
        QVERIFY(terminal.back().error);
        QVERIFY(export_file.open(QIODevice::ReadOnly));
        QCOMPARE(export_file.readAll(), preserved);
        host.open_media(id, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(terminal.size(), std::size_t(4), 5000);
        QVERIFY(terminal.back().error);
        QVERIFY(terminal.back().message.find("No playable media") != std::string::npos);
    }
    void presentation() {
        QTemporaryDir directory;
        fim::Host host(directory.path().toStdString());
        fim::qt::Window window(host);
        window.resize(1000, 650);
        window.show();
        auto *query = window.findChild<QLineEdit *>("search");
        auto *results = window.findChild<QListView *>("results");
        auto *library = window.findChild<QListView *>("library");
        auto *transcript = window.findChild<QTableView *>("transcript");
        QVERIFY(query && results && library && transcript);
        QCOMPARE(query->accessibleName(), QString("Search spoken words"));
        QSignalSpy resets(results->model(), &QAbstractItemModel::modelReset);
        host.import_files({std::string(FIM_FIXTURES) + "/simple.vtt"});
        QTRY_COMPARE_WITH_TIMEOUT(library->model()->rowCount(), 1, 5000);
        query->setFocus();
        QTest::keyClicks(query, "rollback networking");
        QTest::keyClick(query, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(results->model()->rowCount(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(transcript->model()->rowCount(), 4, 5000);
        QVERIFY(results->currentIndex().isValid());
        QCOMPARE(resets.count(), 0);
        QTest::keyClick(query, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClicks(query, "missing phrase");
        QTest::keyClick(query, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(results->model()->rowCount(), 0, 5000);
        QCOMPARE(resets.count(), 0);
        QVERIFY(window.findChild<QLabel *>("status") != nullptr);
    }
    void incremental_model() {
        fim::qt::MediaModel model;
        const fim::Media a{1, "A", "", "", 1, 1000}, b{2, "B", "", "", 1, 1000};
        model.apply({a, b});
        QPersistentModelIndex selected(model.index(1));
        QSignalSpy resets(&model, &QAbstractItemModel::modelReset);
        QSignalSpy moves(&model, &QAbstractItemModel::rowsMoved);
        model.apply({b, a});
        QVERIFY(selected.isValid());
        QCOMPARE(selected.row(), 0);
        QCOMPARE(model.data(selected, Qt::DisplayRole).toString(), QString("B"));
        QCOMPARE(resets.count(), 0);
        QCOMPARE(moves.count(), 1);
    }
    void shutdown_pending() {
        QTemporaryDir directory;
        auto host = std::make_unique<fim::Host>(directory.path().toStdString());
        host->import_files({std::string(FIM_FIXTURES) + "/simple.vtt"});
        for (int i = 0; i < 12; ++i)
            host->search("rollback");
        host.reset();
        QCoreApplication::processEvents();
        QVERIFY(true); // Under sanitizers this exercises queued callbacks after owning host
                       // destruction.
    }
    void youtube_port() {
        QCOMPARE(fim::canonical_youtube_url("https://youtu.be/abcdefghijk?t=10"),
                 std::string("https://www.youtube.com/watch?v=abcdefghijk"));
        QVERIFY_THROWS_EXCEPTION(
            fim::Error,
            fim::canonical_youtube_url("https://youtube.com.evil.test/watch?v=abcdefghijk"));
        QVERIFY_THROWS_EXCEPTION(
            fim::Error, fim::canonical_youtube_url("https://youtube.com/playlist?list=abc"));
        QVERIFY_THROWS_EXCEPTION(fim::Error, fim::canonical_youtube_url("file:///tmp/abcdefghijk"));
        QTemporaryDir directory;
        const auto script = directory.path() + "/fixture-downloader";
        QFile file(script);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("#!/usr/bin/env python3\nimport sys,json\nfrom pathlib import Path\n"
                   "assert '--ignore-config' in sys.argv and '--no-playlist' in sys.argv\n"
                   "base=sys.argv[sys.argv.index('-o')+1]\n"
                   "Path(base+'.en.vtt').write_text('WEBVTT\\n\\n00:00:01.000 --> "
                   "00:00:03.000\\nfixture words\\n')\n"
                   "Path(base+'.info.json').write_text(json.dumps({'title':'Caption fixture'}))\n");
        file.close();
        QVERIFY(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        const auto download =
            fim::download_captions("https://youtu.be/abcdefghijk", "en", {}, script.toStdString());
        QCOMPARE(download.title, std::string("Caption fixture"));
        QCOMPARE(download.track.cues.size(), std::size_t(1));
        QVERIFY_THROWS_EXCEPTION(fim::Error,
                                 fim::download_captions("https://youtu.be/abcdefghijk", "en;bad",
                                                        {}, script.toStdString()));
        std::stop_source stop;
        stop.request_stop();
        QVERIFY_THROWS_EXCEPTION(fim::Error,
                                 fim::download_captions("https://youtu.be/abcdefghijk", "en",
                                                        stop.get_token(), script.toStdString()));
    }
};
QTEST_MAIN(HostTests)
#include "host_tests.moc"
