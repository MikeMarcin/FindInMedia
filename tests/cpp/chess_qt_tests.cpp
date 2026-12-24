#include "fim/chess_service.hpp"
#include "fim/chess_study.hpp"
#include "fim/library.hpp"
#include "fim/shelf_store.hpp"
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
#include <QMenu>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTextEdit>
#include <QTimer>
#include <QUuid>
#include <QtTest>

namespace {
	QString start_fen()
	{
		return QStringLiteral("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
	}
	QJsonObject json(std::string aValue)
	{
		return QJsonDocument::fromJson(QByteArray::fromStdString(aValue)).object();
	}
	QString id()
	{
		return QUuid::createUuid().toString(QUuid::WithoutBraces);
	}
	QJsonObject fixture()
	{
		QFile input(FIM_CHESS_FIXTURE);
		if (!input.open(QIODevice::ReadOnly)) {
			return { };
		}
		return QJsonDocument::fromJson(input.readAll()).object();
	}
} // namespace
class chess_qt_tests final : public QObject
{
	Q_OBJECT
	QUrl Opened;
public slots:
	void capture(const QUrl& aUrl)
	{
		Opened = aUrl;
	}
private slots:
	void caption_context_and_shutdown()
	{
		QTemporaryDir directory;
		QVERIFY(directory.isValid());
		auto       retained = fixture();
		auto       source   = retained.value("source").toObject();
		const auto uri      = source.value("playback_uri").toString().toStdString();
		fim::media media;
		{
			fim::library captions((directory.path() + "/library.sqlite3").toStdString());
			media = captions.import_track(
				{ "original-study-captions", "Original context", uri },
				{ { { 0, 0, 30000, "Original caption aid; board truth is separate." } }, { } });
		}
		source.insert("caption_binding",
					  QJsonObject{ { "library_path",
									 QString::fromStdString(
										 std::filesystem::weakly_canonical(
											 (directory.path() + "/library.sqlite3").toStdString())
											 .string()) },
								   { "media_id", media.Id },
								   { "source_key", "original-study-captions" },
								   { "playback_uri", QString::fromStdString(uri) } });
		retained.insert("source", source);
		const auto path = directory.path() + "/original-context.json";
		QFile      input(path);
		QVERIFY(input.open(QIODevice::WriteOnly));
		input.write(QJsonDocument(retained).toJson());
		input.close();
		fim::run_chess_cli(directory.path().toStdString(),
						   { "import-observations", path.toStdString() });
		fim::host            host(directory.path().toStdString());
		fim::qt::chess_study study(host);
		study.show();
		auto* query   = study.findChild<QLineEdit*>("chessPosition");
		auto* find    = study.findChild<QPushButton*>("chessFind");
		auto* details = study.findChild<QTextEdit*>("chessDetails");
		query->setText(start_fen());
		find->click();
		QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
		QVERIFY(details->toPlainText().contains("Context: available"));
		QVERIFY(details->toPlainText().contains("Original caption aid; board truth is separate."));
		QVERIFY(details->toPlainText().contains("Instruction: unreviewed"));
		study.findChild<QPushButton*>("chessReview")->click();
		QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
		QVERIFY(details->toPlainText().contains("Context: available"));
		{
			fim::library captions((directory.path() + "/library.sqlite3").toStdString());
			captions.import_track({ "original-study-captions", "Changed binding", "" },
								  { { { 0, 0, 30000, "Changed caption binding" } }, { } });
		}
		study.findChild<QPushButton*>("chessRefresh")->click();
		QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
		QVERIFY(details->toPlainText().contains("Context: caption_binding_stale"));
		QVERIFY(!details->toPlainText().contains("Changed caption binding"));
		// A presentation can retire while a request or reindex is pending.
		QElapsedTimer timer;
		timer.start();
		{
			auto retiring = std::make_unique<fim::qt::chess_study>(host);
			retiring->findChild<QLineEdit*>("chessRun")
				->setText(retained.value("run").toObject().value("run_id").toString());
			retiring->findChild<QPushButton*>("chessResume")->click();
			retiring->findChild<QPushButton*>("chessCancel")->click();
		}
		QVERIFY(timer.elapsed() < 2000);
		QCoreApplication::processEvents();
		auto reopened = json(fim::run_chess_cli(directory.path().toStdString(),
												{ "query", "--fen", start_fen().toStdString() }));
		QVERIFY(!reopened.value("hits").toArray().isEmpty());
	}
	void public_study()
	{
		QTemporaryDir directory;
		QVERIFY(directory.isValid());
		auto       retained = fixture();
		const auto runId    = retained.value("run").toObject().value("run_id").toString();
		QVERIFY(!runId.isEmpty());
		fim::run_chess_cli(directory.path().toStdString(),
						   { "import-observations", FIM_CHESS_FIXTURE });
		fim::host       host(directory.path().toStdString());
		fim::qt::window main(host);
		main.show();
		// The window creates the caption library on first open; a study that reads it mid-creation is refused as foreign.
		QTRY_COMPARE_WITH_TIMEOUT(main.findChild<QLabel*>("status")->text(), QString("Library ready"), 5000);
		auto* action = main.findChild<QAction*>("chessStudyAction");
		QVERIFY(action);
		action->trigger();
		auto* study = dynamic_cast<fim::qt::chess_study*>(main.findChild<QDialog*>("chessStudy"));
		QVERIFY(study);
		auto* query    = study->findChild<QLineEdit*>("chessPosition");
		auto* mode     = study->findChild<QComboBox*>("chessMode");
		auto* scope    = study->findChild<QComboBox*>("chessScope");
		auto* scopeUrl = study->findChild<QLineEdit*>("chessScopeUrl");
		auto* results  = study->findChild<QListView*>("chessResults");
		auto* details  = study->findChild<QTextEdit*>("chessDetails");
		auto* status   = study->findChild<QLabel*>("chessStatus");
		auto* find     = study->findChild<QPushButton*>("chessFind");
		auto* refresh  = study->findChild<QPushButton*>("chessRefresh");
		QVERIFY(query && mode && scope && scopeUrl && results && details && find && refresh);
		query->setText(start_fen());
		QTest::keyClick(query, Qt::Key_Return);
		QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
		QVERIFY(results->model()->rowCount() > 1);
		QVERIFY(details->toPlainText().contains("exact_legal"));
		QVERIFY(details->toPlainText().contains("Context: missing"));
		const auto            exactCount = results->model()->rowCount();
		QPersistentModelIndex persistent(results->currentIndex());
		const auto            semanticId = persistent.data(Qt::UserRole);
		refresh->click();
		QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), 5000);
		QVERIFY(persistent.isValid());
		QCOMPARE(persistent.data(Qt::UserRole), semanticId);
		QCOMPARE(results->currentIndex().data(Qt::UserRole), semanticId);
		mode->setCurrentIndex(2);
		query->setText(start_fen().section(' ', 0, 0));
		find->click();
		QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
		QVERIFY(results->model()->rowCount() > exactCount);
		bool unknown{ };
		for (int i = 0; i < results->model()->rowCount(); ++i) {
			results->setCurrentIndex(results->model()->index(i, 0));
			if (details->toPlainText().contains("en_passant: unknown")) {
				unknown = true;
				break;
			}
		}
		QVERIFY(unknown);
		QVERIFY(details->toPlainText().contains("placement"));
		auto* accessible = QAccessible::queryAccessibleInterface(results);
		QVERIFY(accessible);
		QVERIFY(accessible->childCount() >= results->model()->rowCount());
		const auto unknownId     = results->currentIndex().data(Qt::UserRole);
		auto       beforeReview  = json(fim::run_chess_cli(directory.path().toStdString(),
														   { "review", "--run", runId.toStdString(), "--observation",
															 unknownId.toString().toStdString() }));
		const auto previousClock = beforeReview.value("records")
									   .toArray()
									   .first()
									   .toObject()
									   .value("position")
									   .toObject()
									   .value("state")
									   .toObject()
									   .value("halfmove_clock");
		const auto anchor        = beforeReview.value("records")
									   .toArray()
									   .first()
									   .toObject()
									   .value("anchor_ms")
									   .toInteger();
		study->findChild<QPushButton*>("chessReview")->click();
		QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), 5000);
		QCOMPARE(results->model()->rowCount(), 1);
		QCOMPARE(results->currentIndex().data(Qt::UserRole), unknownId);
		auto* correct = study->findChild<QPushButton*>("chessCorrect");
		QVERIFY(correct->isEnabled());
		QTimer::singleShot(100, study, [&] {
			auto* editor = study->findChild<QDialog*>("chessCorrection");
			if (!editor) {
				return;
			}
			editor->findChild<QLineEdit*>("halfmove_clock")->setText("7");
			editor->findChild<QLineEdit*>("correctionReason")
				->setText("Original explicit study correction");
			editor->findChild<QLineEdit*>("correctionReviewer")->setText("fixture reviewer");
			editor->findChild<QLineEdit*>("correctionEvidence")->setText("original-study-fixture");
			editor->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
		});
		correct->click();
		QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), 5000);
		QVERIFY2(status->text().contains("Corrections: 1"), qPrintable(status->text()));
		QVERIFY(details->toPlainText().contains(
			"halfmove_clock: 7 [verified; manual; original-study-fixture]"));
		QVERIFY(details->toPlainText().contains("en_passant: unknown"));
		QCOMPARE(results->currentIndex().data(Qt::UserRole), unknownId);
		auto reviewed = json(fim::run_chess_cli(directory.path().toStdString(),
												{ "review", "--run", runId.toStdString() }));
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
				 previousClock);
		auto* resume = study->findChild<QPushButton*>("chessResume");
		resume->click();
		QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), 5000);
		QVERIFY(details->toPlainText().contains("halfmove_clock: 7"));
		QDesktopServices::setUrlHandler("https", this, "capture");
		study->findChild<QPushButton*>("chessOpen")->click();
		QTRY_VERIFY_WITH_TIMEOUT(!Opened.isEmpty(), 5000);
		QTRY_VERIFY_WITH_TIMEOUT(host.settings().Ready, 5000);
		const auto seek = fim::playback_start(anchor, host.settings().Values.PlaybackLeadInSeconds) / 1000;
		QVERIFY(Opened.query().contains("t=" + QString::number(seek) + "s"));
		QDesktopServices::unsetUrlHandler("https");
		// Retained source scopes query frozen membership without discovery or downloads.
		mode->setCurrentIndex(0);
		query->setText(start_fen());
		scope->setCurrentIndex(2);
		scopeUrl->setText("https://www.youtube.com/playlist?list=PLfixture");
		find->click();
		QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
		QCOMPARE(results->model()->rowCount(), exactCount);
		scope->setCurrentIndex(3);
		scopeUrl->setText("https://www.youtube.com/@OriginalFixture/videos");
		find->click();
		QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
		QCOMPARE(results->model()->rowCount(), exactCount);
		scope->setCurrentIndex(1);
		scopeUrl->setText("https://www.youtube.com/watch?v=zzzzzzzzzzz");
		find->click();
		QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
		QCOMPARE(results->model()->rowCount(), 0);
		QVERIFY(
			study->findChild<QLabel*>("chessCoverage")->text().contains("No indexed coverage"));
		scope->setCurrentIndex(0);
		mode->setCurrentIndex(3);
		query->setText("caro-kann");
		find->click();
		QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
		// The fixture tag name is read from original declarations, never inferred from a board.
		query->setText("pawn-structure-caro");
		auto tags = retained.value("observations").toArray();
		for (const auto& v : tags) {
			if (!v.toObject().value("tags").toArray().isEmpty()) {
				query->setText(v.toObject().value("tags").toArray().first().toString());
				break;
			}
		}
		find->click();
		QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
		QVERIFY(results->model()->rowCount() > 0);
		QVERIFY(details->toPlainText().contains("no board equality or instructional claim"));
		if (auto path = qgetenv("FIM_CHESS_SCREENSHOT"); !path.isEmpty()) {
			QVERIFY(study->grab().save(QString::fromUtf8(path)));
		}
		auto* cancel = study->findChild<QPushButton*>("chessCancel");
		find->click();
		cancel->click();
		QVERIFY(status->text().contains("Cancelled"));
		QTest::qWait(100);
		QVERIFY(status->text().contains("Cancelled"));
		study->close();
		QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
		action->trigger();
		study = dynamic_cast<fim::qt::chess_study*>(main.findChild<QDialog*>("chessStudy"));
		QVERIFY(study);
		study->findChild<QLineEdit*>("chessRun")->setText(runId);
		study->findChild<QPushButton*>("chessReviewRun")->click();
		QTRY_VERIFY_WITH_TIMEOUT(study->findChild<QPushButton*>("chessRefresh")->isEnabled(),
								 5000);
		QVERIFY(study->findChild<QLabel*>("chessStatus")->text().contains("Corrections: 1"));
		action->trigger();
		QCOMPARE(main.findChildren<QDialog*>("chessStudy").size(), 1);
	}
	void study_presentation()
	{
		QTemporaryDir directory;
		fim::run_chess_cli(directory.path().toStdString(), { "import-observations", FIM_CHESS_FIXTURE });
		fim::host            host(directory.path().toStdString());
		fim::qt::chess_study study(host);
		study.show();
		auto*      query    = study.findChild<QLineEdit*>("chessPosition");
		auto*      mode     = study.findChild<QComboBox*>("chessMode");
		auto*      scope    = study.findChild<QComboBox*>("chessScope");
		auto*      scopeUrl = study.findChild<QLineEdit*>("chessScopeUrl");
		auto*      results  = study.findChild<QListView*>("chessResults");
		auto*      status   = study.findChild<QLabel*>("chessStatus");
		auto*      coverage = study.findChild<QLabel*>("chessCoverage");
		auto*      hint     = results->viewport()->findChild<QLabel*>();
		const auto button   = [&](const char* aName) { return study.findChild<QPushButton*>(aName); };
		QVERIFY(query && mode && scope && scopeUrl && results && status && coverage && hint);

		// Finding a position leads. Upkeep, an unused address, paging and Cancel stay out of the way until they apply.
		for (const auto* name : { "chessRun", "chessScopeUrl" }) {
			QVERIFY(!study.findChild<QLineEdit*>(name)->isVisible());
		}
		for (const auto* name : { "chessImport", "chessCorrect", "chessResume", "chessIntake", "chessPrevious", "chessNext", "chessCancel" }) {
			QVERIFY2(!button(name)->isVisible(), name);
		}
		button("chessTools")->click();
		QVERIFY(button("chessImport")->isVisible() && button("chessCorrect")->isVisible());
		QVERIFY(!button("chessCorrect")->isEnabled() && button("chessCorrect")->toolTip().contains("Review selected"));
		scope->setCurrentIndex(1);
		QVERIFY(scopeUrl->isVisible());
		scope->setCurrentIndex(0);
		QVERIFY(!scopeUrl->isVisible());

		// Nothing to search for asks for it, without running anything.
		QVERIFY(hint->isVisible());
		button("chessFind")->click();
		QVERIFY(button("chessFind")->isEnabled());
		QCOMPARE(status->text(), QString("Paste a position first."));

		// Half a FEN says what is missing and keeps its code.
		query->setText(start_fen().section(' ', 0, 0));
		button("chessFind")->click();
		QVERIFY(button("chessCancel")->isVisible());
		QTRY_VERIFY_WITH_TIMEOUT(button("chessFind")->isEnabled(), 5000);
		QVERIFY(!button("chessCancel")->isVisible());
		QVERIFY(status->text().contains("not a complete FEN") && status->text().contains("invalid_position"));

		// Results say what the match means, when it happens and that the video should be checked.
		query->setText(start_fen());
		QTest::keyClick(query, Qt::Key_Return);
		QTRY_VERIFY_WITH_TIMEOUT(results->model()->rowCount() > 1, 5000);
		QVERIFY(!hint->isVisible());
		QVERIFY(results->currentIndex().data(Qt::AccessibleTextRole).toString().contains("Same position"));
		QVERIFY(button("chessOpen")->text().startsWith("Play from 00:"));
		QVERIFY(coverage->text().contains("check the video"));

		// Nothing found suggests a looser match only where there is one.
		query->setText("8/8/8/8/8/k7/8/K7 w - - 0 1");
		button("chessFind")->click();
		QTRY_COMPARE_WITH_TIMEOUT(results->model()->rowCount(), 0, 5000);
		QVERIFY(hint->isVisible() && hint->text().contains("Same pieces only"));
		QCOMPARE(button("chessOpen")->text(), QString("Play"));
		mode->setCurrentIndex(2);
		button("chessFind")->click();
		QTRY_VERIFY_WITH_TIMEOUT(button("chessFind")->isEnabled(), 5000);
		QVERIFY(hint->isVisible() && !hint->text().contains("Same pieces only"));
	}
	void positions_keep_to_a_shelf()
	{
		QTemporaryDir directory;
		const auto    data = directory.path().toStdString();
		fim::run_chess_cli(data, { "import-observations", FIM_CHESS_FIXTURE });
		fim::shelf_id chess{ };
		{
			fim::shelf_store store(fim::shelves_path(data));
			chess = store.save({ 0, "Chess", "", false, 0 }).Id;
		}
		fim::host            host(data);
		fim::qt::chess_study study(host);
		study.show();
		auto* query   = study.findChild<QLineEdit*>("chessPosition");
		auto* scope   = study.findChild<QComboBox*>("chessScope");
		auto* url     = study.findChild<QLineEdit*>("chessScopeUrl");
		auto* results = study.findChild<QListView*>("chessResults");
		auto* find    = study.findChild<QPushButton*>("chessFind");
		auto* move    = study.findChild<QPushButton*>("chessMove");
		QVERIFY(query && scope && url && results && find && move && move->menu());
		QTRY_VERIFY(host.shelves().Ready);
		QCOMPARE(scope->currentText(), QString("Shelf: Library"));
		QVERIFY(!url->isVisible() && move->isVisible());
		query->setText(start_fen());
		find->click();
		QTRY_VERIFY(find->isEnabled());
		const auto everything = results->model()->rowCount();
		QVERIFY(everything > 1);

		// The study follows the app to another shelf, keeping the position but not half-typed changes to it.
		query->setText("unfinished");
		host.choose_shelf(chess);
		QCOMPARE(scope->currentText(), QString("Shelf: Chess"));
		QTRY_COMPARE(results->model()->rowCount(), 0);
		QCOMPARE(query->text(), QString("unfinished"));
		QTRY_VERIFY(find->isEnabled());
		QVERIFY(results->viewport()->findChild<QLabel*>()->text().contains("All shelves"));
		QVERIFY(!move->isEnabled());

		// All shelves still finds it, and from there the video can move here although it has no captions.
		query->setText(start_fen());
		scope->setCurrentText("All shelves");
		QVERIFY(!url->isVisible());
		find->click();
		QTRY_VERIFY(find->isEnabled());
		QCOMPARE(results->model()->rowCount(), everything);
		QVERIFY(move->isEnabled());
		move->setFocus();
		QTest::keyClick(move, Qt::Key_Space);
		QCOMPARE(QApplication::activePopupWidget(), move->menu());
		QCOMPARE(move->menu()->actions().at(1)->text(), QString("Chess"));
		QTest::keyClick(move->menu(), Qt::Key_Down);
		QTest::keyClick(move->menu(), Qt::Key_Down);
		QTest::keyClick(move->menu(), Qt::Key_Return);
		QTRY_COMPARE(fim::shelf_store(fim::shelves_path(data)).placements().size(), 1U);
		QTRY_VERIFY(find->isEnabled());
		scope->setCurrentText("Shelf: Chess");
		find->click();
		QTRY_VERIFY(find->isEnabled());
		QCOMPARE(results->model()->rowCount(), everything);
		host.choose_shelf(fim::library_shelf);
		QTRY_COMPARE(results->model()->rowCount(), 0);
	}
	void bounded_pages()
	{
		QTemporaryDir directory;
		QVERIFY(directory.isValid());
		auto       retained = fixture();
		auto       first    = retained.value("observations").toArray().first().toObject();
		auto       segments = retained.value("segments").toArray();
		QJsonArray episodes, observations;
		for (int i = 0; i < 105; ++i) {
			const auto time    = i * 500;
			const auto segment = segments[time < 30000 ? 0 : 1].toObject().value("segment_id");
			const auto episode = id();
			episodes.append(QJsonObject{ { "episode_id", episode },
										 { "segment_id", segment },
										 { "track_id", "main" },
										 { "start_ms", time },
										 { "end_ms", time + 400 },
										 { "boundary_reason", "reset" },
										 { "purpose", "unknown" },
										 { "purpose_status", "unknown" } });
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
		QFile      output(path);
		QVERIFY(output.open(QIODevice::WriteOnly));
		output.write(QJsonDocument(retained).toJson());
		output.close();
		auto import = json(fim::run_chess_cli(directory.path().toStdString(),
											  { "import-observations", path.toStdString() }));
		QCOMPARE(import.value("occurrences").toInteger(), 105);
		fim::host            host(directory.path().toStdString());
		fim::qt::chess_study study(host);
		study.show();
		auto*         query    = study.findChild<QLineEdit*>("chessPosition");
		auto*         find     = study.findChild<QPushButton*>("chessFind");
		auto*         results  = study.findChild<QListView*>("chessResults");
		auto*         next     = study.findChild<QPushButton*>("chessNext");
		auto*         previous = study.findChild<QPushButton*>("chessPrevious");
		auto*         refresh  = study.findChild<QPushButton*>("chessRefresh");
		QElapsedTimer timer;
		timer.start();
		query->setText(start_fen());
		find->click();
		QTRY_VERIFY_WITH_TIMEOUT(find->isEnabled(), 5000);
		QCOMPARE(results->model()->rowCount(), 50);
		QVERIFY(next->isEnabled());
		QSet<QString> seen;
		for (int page = 0; page < 3; ++page) {
			for (int i = 0; i < results->model()->rowCount(); ++i) {
				seen.insert(results->model()->index(i, 0).data(Qt::UserRole).toString());
			}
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
		auto                  semantic = selected.data(Qt::UserRole);
		refresh->click();
		QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), 5000);
		QVERIFY(selected.isValid());
		QCOMPARE(selected.data(Qt::UserRole), semantic);
		QCOMPARE(results->currentIndex().data(Qt::UserRole), semantic);
		// Republish from a separate worker; the old keyset cursor must visibly fail.
		fim::run_chess_cli(
			directory.path().toStdString(),
			{ "resume", "--run",
			  retained.value("run").toObject().value("run_id").toString().toStdString() });
		refresh->click();
		QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), 5000);
		QVERIFY(study.findChild<QLabel*>("chessStatus")->text().contains("stale_cursor"));
		refresh->click();
		QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), 5000);
		QCOMPARE(results->model()->rowCount(), 50);
		qInfo() << "105 original repeated-occurrence native page workflow ms:" << timer.elapsed();
	}
};
QTEST_MAIN(chess_qt_tests)
#include "chess_qt_tests.moc"
