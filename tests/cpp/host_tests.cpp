#include "fim/accessibility.hpp"
#include "fim/host.hpp"
#include "fim/media_tools.hpp"
#include "fim/models.hpp"
#include "fim/window.hpp"

#include <QAccessible>
#include <QComboBox>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QSignalSpy>
#include <QTableView>
#include <QTemporaryDir>
#include <QtTest>
#include <chrono>
#include <thread>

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
        auto *status = window.findChild<QLabel *>("status");
        QVERIFY(status);
        QSignalSpy searches(&host, &fim::Host::search_changed);
        host.import_files({(directory.path() + "/missing.mp4").toStdString()});
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains("File is missing"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(searches.count() >= 2, 5000);
        QVERIFY(status->text().contains("File is missing"));
        QTest::keyClick(query, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClicks(query, "missing phrase");
        QTest::keyClick(query, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(results->model()->rowCount(), 0, 5000);
        QCOMPARE(resets.count(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains("0 matches"), 5000);
    }
    void incremental_model() {
        fim::qt::MediaModel model;
        const fim::Media a{1, "A", "", "", 1, 1000}, b{2, "B", "", "", 1, 1000};
        model.apply({a, b});
        QPersistentModelIndex selected(model.index(1));
        QSignalSpy resets(&model, &QAbstractItemModel::modelReset);
        QSignalSpy moves(&model, &QAbstractItemModel::rowsMoved);
        QSignalSpy changes(&model, &QAbstractItemModel::dataChanged);
        model.apply({b, a});
        QVERIFY(selected.isValid());
        QCOMPARE(selected.row(), 0);
        QCOMPARE(model.data(selected, Qt::DisplayRole).toString(), QString("B"));
        QCOMPARE(resets.count(), 0);
        QCOMPARE(moves.count(), 1);
        QCOMPARE(changes.count(), 0);
        model.apply({b, a});
        QCOMPARE(changes.count(), 0);
        auto renamed = b;
        renamed.title = "Renamed";
        model.apply({renamed, a});
        QCOMPARE(changes.count(), 1);
        QCOMPARE(model.data(selected, Qt::DisplayRole).toString(), QString("Renamed"));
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
    void row_accessibility() {
        fim::qt::MediaModel model;
        const fim::Media a{1, "A", "", "", 1, 1000}, b{2, "B", "", "", 1, 1000};
        model.apply({a, b});
        auto view = std::make_unique<QListView>();
        view->setModel(&model);
        view->setAccessibleName("Fixture library");
        fim::qt::enable_row_accessibility(view.get());
        auto *rows = QAccessible::queryAccessibleInterface(view.get());
        QVERIFY(rows);
        QCOMPARE(rows->role(), QAccessible::List);
        QVERIFY(!rows->tableInterface());
        QCOMPARE(rows->childCount(), 2);
        auto *selected = rows->child(1);
        const auto selected_id = QAccessible::uniqueId(selected);
        selected->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
        QCOMPARE(rows->selectionInterface()->selectedItemCount(), 1);
        model.apply({b, a});
        QCOMPARE(QAccessible::uniqueId(rows->child(0)), selected_id);
        QCOMPARE(rows->selectionInterface()->selectedItems().front()->text(QAccessible::Name),
                 QString("B"));
        model.apply({a});
        QVERIFY(!QAccessible::accessibleInterface(selected_id));
        const auto remaining_id = QAccessible::uniqueId(rows->child(0));
        view.reset();
        QVERIFY(!QAccessible::accessibleInterface(remaining_id));

        QComboBox mode;
        mode.addItems({"All words", "Exact phrase", "Any word"});
        fim::qt::enable_row_accessibility(mode.view());
        auto *options = QAccessible::queryAccessibleInterface(mode.view());
        QCOMPARE(options->childCount(), 3);
        QVERIFY(!options->tableInterface());
        mode.show();
        mode.showPopup();
        options->child(1)->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
        QCOMPARE(mode.currentIndex(), 1);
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
    void downloader_failure_limits() {
        QTemporaryDir directory;
        const auto script = directory.path() + "/fixture-downloader";
        auto write_script = [&](const QByteArray &body) {
            QFile file(script);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
                return false;
            file.write("#!/usr/bin/env python3\n");
            file.write(body);
            file.close();
            return file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        };
        auto refusal = [&](std::stop_token stop = {}) {
            try {
                fim::download_captions("https://youtu.be/abcdefghijk", "en", stop,
                                       script.toStdString());
                return std::string{};
            } catch (const fim::Error &error) {
                return std::string(error.what());
            }
        };
        QVERIFY(write_script("import sys\nsys.stdout.write('x'*2097152)\nsys.stdout.flush()\n"));
        QVERIFY(refusal().find("output limit") != std::string::npos);
        QVERIFY(write_script("import sys\nfrom pathlib import Path\n"
                             "base=sys.argv[sys.argv.index('-o')+1]\n"
                             "with open(base+'.en.vtt','wb') as f: f.truncate(70*1024*1024)\n"));
        QVERIFY(refusal().find("size limit") != std::string::npos);
        QVERIFY(write_script("import sys\nfrom pathlib import Path\n"
                             "base=sys.argv[sys.argv.index('-o')+1]\n"
                             "for i in range(33): Path(base+str(i)).write_text('x')\n"));
        QVERIFY(refusal().find("file limit") != std::string::npos);
        QVERIFY(write_script("import sys\nprint('fixture failure');sys.exit(17)\n"));
        QVERIFY(refusal().find("fixture failure") != std::string::npos);
        QVERIFY(write_script("import time\nfrom pathlib import Path\n"
                             "Path(__file__+'.started').touch()\n"
                             "while True: time.sleep(0.05)\n"));
        std::stop_source stop;
        const auto marker = script + ".started";
        std::jthread canceller([&] {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
            while (!QFileInfo::exists(marker) && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            stop.request_stop();
        });
        QElapsedTimer elapsed;
        elapsed.start();
        QCOMPARE(refusal(stop.get_token()), std::string("Cancelled"));
        QVERIFY(QFileInfo::exists(marker));
        QVERIFY(elapsed.elapsed() < 5000);
    }
};
QTEST_MAIN(HostTests)
#include "host_tests.moc"
