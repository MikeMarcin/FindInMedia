#include "fim/chess_service.hpp"
#include "fim/chess_study.hpp"
#include "fim/library.hpp"
#include "fim/window.hpp"
#include <QAccessible>
#include <QAction>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTextEdit>
#include <QTimer>
#include <QUuid>
#include <QtTest>

namespace {
const QString fen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
QJsonObject json(std::string value) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(value)).object();
}
QString id() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}
QJsonObject fixture() {
    QFile input(FIM_CHESS_FIXTURE);
    if (!input.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(input.readAll()).object();
}
} // namespace
class ChessQtTests final : public QObject {
    Q_OBJECT
    QUrl opened;
  public slots:
    void capture(const QUrl &url) {
        opened = url;
    }
  private slots:
    void caption_context_and_shutdown() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        auto retained = fixture();
        auto source = retained.value("source").toObject();
        const auto uri = source.value("playback_uri").toString().toStdString();
        fim::Media media;
        {
            fim::Library captions((directory.path() + "/library.sqlite3").toStdString());
            media = captions.import_track(
                {"original-study-captions", "Original context", uri},
                {{{0, 0, 30000, "Original caption aid; board truth is separate."}}, {}});
        }
        source.insert("caption_binding",
                      QJsonObject{{"library_path",
                                   QString::fromStdString(
                                       std::filesystem::weakly_canonical(
                                           (directory.path() + "/library.sqlite3").toStdString())
                                           .string())},
                                  {"media_id", media.id},
                                  {"source_key", "original-study-captions"},
                                  {"playback_uri", QString::fromStdString(uri)}});
        retained.insert("source", source);
        const auto path = directory.path() + "/original-context.json";
        QFile input(path);
        QVERIFY(input.open(QIODevice::WriteOnly));
        input.write(QJsonDocument(retained).toJson());
        input.close();
        fim::run_chess_cli(directory.path().toStdString(),
                           {"import-observations", path.toStdString()});
        fim::Host host(directory.path().toStdString());
        fim::qt::ChessStudy study(host);
        study.show();
        auto *query = study.findChild<QLineEdit *>("chessPosition");
        auto *find = study.findChild<QPushButton *>("chessFind");
        auto *details = study.findChild<QTextEdit *>("chessDetails");
        query->setText(fen);
        find->click();
        QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
        QVERIFY(details->toPlainText().contains("Context: available"));
        QVERIFY(details->toPlainText().contains("Original caption aid; board truth is separate."));
        QVERIFY(details->toPlainText().contains("Instruction: unreviewed"));
        study.findChild<QPushButton *>("chessReview")->click();
        QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
        QVERIFY(details->toPlainText().contains("Context: available"));
        {
            fim::Library captions((directory.path() + "/library.sqlite3").toStdString());
            captions.import_track({"original-study-captions", "Changed binding", ""},
                                  {{{0, 0, 30000, "Changed caption binding"}}, {}});
        }
        study.findChild<QPushButton *>("chessRefresh")->click();
        QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
        QVERIFY(details->toPlainText().contains("Context: caption_binding_stale"));
        QVERIFY(!details->toPlainText().contains("Changed caption binding"));
        // A presentation can retire while a request or reindex is pending.
        QElapsedTimer timer;
        timer.start();
        {
            auto retiring = std::make_unique<fim::qt::ChessStudy>(host);
            retiring->findChild<QLineEdit *>("chessRun")
                ->setText(retained.value("run").toObject().value("run_id").toString());
            retiring->findChild<QPushButton *>("chessResume")->click();
            retiring->findChild<QPushButton *>("chessCancel")->click();
        }
        QVERIFY(timer.elapsed() < 2000);
        QCoreApplication::processEvents();
        auto reopened = json(fim::run_chess_cli(directory.path().toStdString(),
                                                {"query", "--fen", fen.toStdString()}));
        QVERIFY(!reopened.value("hits").toArray().isEmpty());
    }
    void public_study() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        auto retained = fixture();
        const auto run_id = retained.value("run").toObject().value("run_id").toString();
        QVERIFY(!run_id.isEmpty());
        fim::run_chess_cli(directory.path().toStdString(),
                           {"import-observations", FIM_CHESS_FIXTURE});
        fim::Host host(directory.path().toStdString());
        fim::qt::Window main(host);
        main.show();
        auto *action = main.findChild<QAction *>("chessStudyAction");
        QVERIFY(action);
        action->trigger();
        auto *study = dynamic_cast<fim::qt::ChessStudy *>(main.findChild<QDialog *>("chessStudy"));
        QVERIFY(study);
        auto *query = study->findChild<QLineEdit *>("chessPosition");
        auto *mode = study->findChild<QComboBox *>("chessMode");
        auto *scope = study->findChild<QComboBox *>("chessScope");
        auto *scope_url = study->findChild<QLineEdit *>("chessScopeUrl");
        auto *results = study->findChild<QListView *>("chessResults");
        auto *details = study->findChild<QTextEdit *>("chessDetails");
        auto *status = study->findChild<QLabel *>("chessStatus");
        auto *find = study->findChild<QPushButton *>("chessFind");
        auto *refresh = study->findChild<QPushButton *>("chessRefresh");
        QVERIFY(query && mode && scope && scope_url && results && details && find && refresh);
        query->setText(fen);
        QTest::keyClick(query, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
        QVERIFY(results->model()->rowCount() > 1);
        QVERIFY(details->toPlainText().contains("exact_legal"));
        QVERIFY(details->toPlainText().contains("Context: missing"));
        const auto exact_count = results->model()->rowCount();
        QPersistentModelIndex persistent(results->currentIndex());
        const auto semantic_id = persistent.data(Qt::UserRole);
        refresh->click();
        QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), 5000);
        QVERIFY(persistent.isValid());
        QCOMPARE(persistent.data(Qt::UserRole), semantic_id);
        QCOMPARE(results->currentIndex().data(Qt::UserRole), semantic_id);
        mode->setCurrentIndex(2);
        query->setText(fen.section(' ', 0, 0));
        find->click();
        QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
        QVERIFY(results->model()->rowCount() > exact_count);
        bool unknown{};
        for (int i = 0; i < results->model()->rowCount(); ++i) {
            results->setCurrentIndex(results->model()->index(i, 0));
            if (details->toPlainText().contains("en_passant: unknown")) {
                unknown = true;
                break;
            }
        }
        QVERIFY(unknown);
        QVERIFY(details->toPlainText().contains("placement"));
        auto *accessible = QAccessible::queryAccessibleInterface(results);
        QVERIFY(accessible);
        QVERIFY(accessible->childCount() >= results->model()->rowCount());
        const auto unknown_id = results->currentIndex().data(Qt::UserRole);
        auto before_review =
            json(fim::run_chess_cli(directory.path().toStdString(),
                                    {"review", "--run", run_id.toStdString(), "--observation",
                                     unknown_id.toString().toStdString()}));
        const auto previous_clock = before_review.value("records")
                                        .toArray()
                                        .first()
                                        .toObject()
                                        .value("position")
                                        .toObject()
                                        .value("state")
                                        .toObject()
                                        .value("halfmove_clock");
        const auto anchor = before_review.value("records")
                                .toArray()
                                .first()
                                .toObject()
                                .value("anchor_ms")
                                .toInteger();
        study->findChild<QPushButton *>("chessReview")->click();
        QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), 5000);
        QCOMPARE(results->model()->rowCount(), 1);
        QCOMPARE(results->currentIndex().data(Qt::UserRole), unknown_id);
        auto *correct = study->findChild<QPushButton *>("chessCorrect");
        QVERIFY(correct->isEnabled());
        QTimer::singleShot(100, study, [&] {
            auto *editor = study->findChild<QDialog *>("chessCorrection");
            if (!editor)
                return;
            editor->findChild<QLineEdit *>("halfmove_clock")->setText("7");
            editor->findChild<QLineEdit *>("correctionReason")
                ->setText("Original explicit study correction");
            editor->findChild<QLineEdit *>("correctionReviewer")->setText("fixture reviewer");
            editor->findChild<QLineEdit *>("correctionEvidence")->setText("original-study-fixture");
            editor->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        });
        correct->click();
        QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), 5000);
        QVERIFY2(status->text().contains("Corrections: 1"), qPrintable(status->text()));
        QVERIFY(details->toPlainText().contains(
            "halfmove_clock: 7 [verified; manual; original-study-fixture]"));
        QVERIFY(details->toPlainText().contains("en_passant: unknown"));
        QCOMPARE(results->currentIndex().data(Qt::UserRole), unknown_id);
        auto reviewed = json(fim::run_chess_cli(directory.path().toStdString(),
                                                {"review", "--run", run_id.toStdString()}));
        QCOMPARE(reviewed.value("correction_count").toInteger(), 1);
        auto event = reviewed.value("corrections").toArray().first().toObject();
        QVERIFY(!event.value("correction_id").toString().isEmpty());
        QVERIFY(event.value("recorded_ms").toInteger() > 0);
        QCOMPARE(event.value("previous")
                     .toObject()
                     .value("position")
                     .toObject()
                     .value("state")
                     .toObject()
                     .value("halfmove_clock"),
                 previous_clock);
        auto *resume = study->findChild<QPushButton *>("chessResume");
        resume->click();
        QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), 5000);
        QVERIFY(details->toPlainText().contains("halfmove_clock: 7"));
        QDesktopServices::setUrlHandler("https", this, "capture");
        study->findChild<QPushButton *>("chessOpen")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!opened.isEmpty(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(host.settings().ready, 5000);
        const auto seek =
            fim::playback_start(anchor, host.settings().values.playback_lead_in_seconds) / 1000;
        QVERIFY(opened.query().contains("t=" + QString::number(seek) + "s"));
        QDesktopServices::unsetUrlHandler("https");
        // Retained source scopes query frozen membership without discovery or downloads.
        mode->setCurrentIndex(0);
        query->setText(fen);
        scope->setCurrentIndex(2);
        scope_url->setText("https://www.youtube.com/playlist?list=PLfixture");
        find->click();
        QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
        QCOMPARE(results->model()->rowCount(), exact_count);
        scope->setCurrentIndex(3);
        scope_url->setText("https://www.youtube.com/@OriginalFixture/videos");
        find->click();
        QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
        QCOMPARE(results->model()->rowCount(), exact_count);
        scope->setCurrentIndex(1);
        scope_url->setText("https://www.youtube.com/watch?v=zzzzzzzzzzz");
        find->click();
        QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
        QCOMPARE(results->model()->rowCount(), 0);
        QVERIFY(
            study->findChild<QLabel *>("chessCoverage")->text().contains("No indexed coverage"));
        scope->setCurrentIndex(0);
        mode->setCurrentIndex(3);
        query->setText("caro-kann");
        find->click();
        QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
        // The fixture tag name is read from original declarations, never inferred from a board.
        query->setText("pawn-structure-caro");
        auto tags = retained.value("observations").toArray();
        for (const auto &v : tags)
            if (!v.toObject().value("tags").toArray().isEmpty()) {
                query->setText(v.toObject().value("tags").toArray().first().toString());
                break;
            }
        find->click();
        QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
        QVERIFY(results->model()->rowCount() > 0);
        QVERIFY(details->toPlainText().contains("no board equality or instructional claim"));
        if (auto path = qgetenv("FIM_CHESS_SCREENSHOT"); !path.isEmpty())
            QVERIFY(study->grab().save(QString::fromUtf8(path)));
        auto *cancel = study->findChild<QPushButton *>("chessCancel");
        find->click();
        cancel->click();
        QVERIFY(status->text().contains("Cancelled"));
        QTest::qWait(100);
        QVERIFY(status->text().contains("Cancelled"));
        study->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        action->trigger();
        study = dynamic_cast<fim::qt::ChessStudy *>(main.findChild<QDialog *>("chessStudy"));
        QVERIFY(study);
        study->findChild<QLineEdit *>("chessRun")->setText(run_id);
        study->findChild<QPushButton *>("chessReviewRun")->click();
        QTRY_VERIFY_WITH_TIMEOUT(study->findChild<QPushButton *>("chessRefresh")->isEnabled(),
                                 5000);
        QVERIFY(study->findChild<QLabel *>("chessStatus")->text().contains("Corrections: 1"));
        action->trigger();
        QCOMPARE(main.findChildren<QDialog *>("chessStudy").size(), 1);
    }
    void bounded_pages() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        auto retained = fixture();
        auto first = retained.value("observations").toArray().first().toObject();
        auto segments = retained.value("segments").toArray();
        QJsonArray episodes, observations;
        for (int i = 0; i < 105; ++i) {
            const auto time = i * 500;
            const auto segment = segments[time < 30000 ? 0 : 1].toObject().value("segment_id");
            const auto episode = id();
            episodes.append(QJsonObject{{"episode_id", episode},
                                        {"segment_id", segment},
                                        {"track_id", "main"},
                                        {"start_ms", time},
                                        {"end_ms", time + 400},
                                        {"boundary_reason", "reset"},
                                        {"purpose", "unknown"},
                                        {"purpose_status", "unknown"}});
            auto row = first;
            row.insert("observation_id", id());
            row.insert("episode_id", episode);
            row.insert("segment_id", segment);
            row.insert("decoder_pts_ms", time);
            row.insert("source_pts_ms", time);
            observations.append(row);
        }
        retained.insert("episodes", episodes);
        retained.insert("observations", observations);
        const auto path = directory.path() + "/original-pages.json";
        QFile output(path);
        QVERIFY(output.open(QIODevice::WriteOnly));
        output.write(QJsonDocument(retained).toJson());
        output.close();
        auto import = json(fim::run_chess_cli(directory.path().toStdString(),
                                              {"import-observations", path.toStdString()}));
        QCOMPARE(import.value("occurrences").toInteger(), 105);
        fim::Host host(directory.path().toStdString());
        fim::qt::ChessStudy study(host);
        study.show();
        auto *query = study.findChild<QLineEdit *>("chessPosition");
        auto *find = study.findChild<QPushButton *>("chessFind");
        auto *results = study.findChild<QListView *>("chessResults");
        auto *next = study.findChild<QPushButton *>("chessNext");
        auto *previous = study.findChild<QPushButton *>("chessPrevious");
        auto *refresh = study.findChild<QPushButton *>("chessRefresh");
        QElapsedTimer timer;
        timer.start();
        query->setText(fen);
        find->click();
        QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
        QCOMPARE(results->model()->rowCount(), 50);
        QVERIFY(next->isEnabled());
        QSet<QString> seen;
        for (int page = 0; page < 3; ++page) {
            for (int i = 0; i < results->model()->rowCount(); ++i)
                seen.insert(results->model()->index(i, 0).data(Qt::UserRole).toString());
            if (page < 2) {
                next->click();
                QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), 5000);
            }
        }
        QCOMPARE(seen.size(), 105);
        QCOMPARE(results->model()->rowCount(), 5);
        QVERIFY(!next->isEnabled());
        QVERIFY(previous->isEnabled());
        previous->click();
        QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), 5000);
        QCOMPARE(results->model()->rowCount(), 50);
        results->setCurrentIndex(results->model()->index(20, 0));
        QPersistentModelIndex selected(results->currentIndex());
        auto semantic = selected.data(Qt::UserRole);
        refresh->click();
        QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), 5000);
        QVERIFY(selected.isValid());
        QCOMPARE(selected.data(Qt::UserRole), semantic);
        QCOMPARE(results->currentIndex().data(Qt::UserRole), semantic);
        // Republish from a separate worker; the old keyset cursor must visibly fail.
        fim::run_chess_cli(
            directory.path().toStdString(),
            {"resume", "--run",
             retained.value("run").toObject().value("run_id").toString().toStdString()});
        refresh->click();
        QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), 5000);
        QVERIFY(study.findChild<QLabel *>("chessStatus")->text().contains("stale_cursor"));
        refresh->click();
        QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), 5000);
        QCOMPARE(results->model()->rowCount(), 50);
        qInfo() << "105 original repeated-occurrence native page workflow ms:" << timer.elapsed();
    }
};
QTEST_MAIN(ChessQtTests)
#include "chess_qt_tests.moc"
