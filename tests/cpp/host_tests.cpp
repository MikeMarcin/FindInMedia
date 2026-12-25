#include "fim/accessibility.hpp"
#include "fim/appearance.hpp"
#include "fim/host.hpp"
#include "fim/imports_window.hpp"
#include "fim/media_tools.hpp"
#include "fim/models.hpp"
#include "fim/settings_store.hpp"
#include "fim/shelf_store.hpp"
#include "fim/window.hpp"
#include "fim/youtube_dialog.hpp"
#include "fim/youtube_sources.hpp"

#include <QAccessible>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSignalSpy>
#include <QSpinBox>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTextEdit>
#include <QTimer>
#include <QTreeWidget>
#include <QUuid>
#include <QtTest>
#include <chrono>
#include <future>
#include <thread>

class host_tests final : public QObject
{
	Q_OBJECT
	QUrl Opened;
public slots:
	void capture(const QUrl& aUrl)
	{
		Opened = aUrl;
	}

private:
	/// Writes an executable that prints one small solid JPEG, standing in for ffmpeg or curl.
	static bool write_picture_tool(const QString& aDirectory, const QString& aName, QColor aColour)
	{
		const auto picture = aDirectory + "/" + aName + ".jpg";
		QImage     image(32, 18, QImage::Format_RGB32);
		image.fill(aColour);
		QFile tool(aDirectory + "/" + aName);
		return image.save(picture, "JPG", 95) && tool.open(QIODevice::WriteOnly) && tool.write("#!/bin/sh\ncat \"" + picture.toUtf8() + "\"\n") > 0 && tool.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
	}
private slots:
	void caption_variants()
	{
		QTemporaryDir directory;
		QVERIFY(directory.isValid());
		const auto settingsFile = directory.path() + "/settings.json";
		fim::write_settings(settingsFile.toStdString(), fim::settings{ });
		QFile settings(settingsFile);
		QVERIFY(settings.open(QIODevice::ReadOnly));
		const auto savedSettings = settings.readAll();
		settings.close();
		{
			fim::library library((directory.path() + "/library.sqlite3").toStdString());
			library.import_track({ "exact", "Exact caption", "" }, { { { 0, 1000, 2000, "networ" } }, { } });
			library.import_track({ "prefix", "Prefix caption", "" },
								 { { { 0, 3000, 4000, "networking explained" } }, { } });
			library.import_track({ "spelling", "Spelling caption", "" },
								 { { { 0, 5000, 6000, "meeps architecture" } }, { } });
		}
		fim::host       host(directory.path().toStdString());
		fim::qt::window window(host);
		window.resize(1100, 720);
		window.show();
		QTRY_VERIFY_WITH_TIMEOUT(host.settings().Ready, 5000);
		auto* query    = window.findChild<QLineEdit*>("search");
		auto* mode     = window.findChild<QComboBox*>("searchMode");
		auto* variants = window.findChild<QCheckBox*>("captionVariants");
		auto* results  = window.findChild<QListView*>("results");
		QVERIFY(query && mode && variants && results);
		QVERIFY(!variants->isEnabled());
		QVERIFY(!variants->isChecked());
		QCOMPARE(variants->accessibleName(), QString("Include caption variants"));
		auto* accessible = QAccessible::queryAccessibleInterface(variants);
		QVERIFY(accessible);
		QCOMPARE(accessible->role(), QAccessible::CheckBox);
		query->setText("networ");
		QTest::keyClick(query, Qt::Key_Return);
		QTRY_COMPARE_WITH_TIMEOUT(results->model()->rowCount(), 1, 5000);
		QVERIFY(variants->isEnabled());
		QPersistentModelIndex selected(results->currentIndex());
		QVERIFY(selected.isValid());
		variants->setFocus();
		window.activateWindow();
		QTRY_VERIFY_WITH_TIMEOUT(variants->hasFocus(), 3000);
		QTest::keyClick(variants, Qt::Key_Space);
		QVERIFY(variants->isChecked());
		QTRY_COMPARE_WITH_TIMEOUT(results->model()->rowCount(), 2, 5000);
		QCOMPARE(results->currentIndex(), QModelIndex(selected));
		QVERIFY(results->model()
					->data(results->model()->index(1, 0), Qt::AccessibleTextRole)
					.toString()
					.contains("[prefix: networking]"));
		query->setText("mips");
		QTest::keyClick(query, Qt::Key_Return);
		QTRY_COMPARE_WITH_TIMEOUT(results->model()->rowCount(), 1, 5000);
		QVERIFY(results->model()
					->data(results->model()->index(0, 0), Qt::AccessibleTextRole)
					.toString()
					.contains("[spelling: meeps]"));
		if (const auto screenshot = qgetenv("FIM_VARIANTS_SCREENSHOT"); !screenshot.isEmpty()) {
			QVERIFY(window.grab().save(QString::fromUtf8(screenshot)));
		}
		mode->setCurrentIndex(1);
		QVERIFY(!variants->isChecked());
		QVERIFY(!variants->isEnabled());
		QVERIFY(variants->toolTip().contains("not with Exact phrase"));
		mode->setCurrentIndex(0);
		query->setText("mips architecture");
		QVERIFY(!variants->isEnabled());
		query->setText("日本語");
		QVERIFY(!variants->isEnabled());
		std::vector<fim::search_projection> terminal;
		QObject::connect(&host, &fim::host::search_changed, &host, [&](const auto& aP) {
			if (!aP.Busy) {
				terminal.push_back(aP);
			}
		});
		host.search("mips", fim::search_mode::all_words, 0, { }, true);
		host.search("networking");
		QTRY_COMPARE_WITH_TIMEOUT(terminal.size(), std::size_t(1), 5000);
		QCOMPARE(terminal.back().Query, std::string("networking"));
		QCOMPARE(terminal.back().Hits.front().MatchedTerm, std::string("networking"));
		terminal.clear();
		host.search("mips", fim::search_mode::all_words, 0, { }, true);
		host.search(""); // Cancels the actual expansion worker and invalidates its ticket.
		QCOMPARE(terminal.size(), std::size_t(1));
		QTest::qWait(100);
		QCOMPARE(terminal.size(), std::size_t(1));
		QVERIFY(terminal.front().Hits.empty());
		QVERIFY(settings.open(QIODevice::ReadOnly));
		QCOMPARE(settings.readAll(), savedSettings);
	}
	void settings_storage()
	{
		QTemporaryDir directory;
		const auto    filename = directory.path() + "/new-library/settings.json";
		const auto    name     = filename.toStdString();
		const auto    absent   = fim::read_settings(name);
		QVERIFY(absent.Error.empty());
		QCOMPARE(absent.Values, fim::settings{ });
		QVERIFY(!QFileInfo::exists(filename));
		fim::settings values{ fim::search_mode::phrase, false, 25, 3, "pt-BR", "srt" };
		values.Agent             = "codex";
		values.AgentModel        = "some-model";
		values.TopicInstructions = "Only list jokes.\nIn any language.";
		fim::write_settings(name, values);
		QCOMPARE(fim::read_settings(name).Values, values);
		// Thumbnails are on unless the file says otherwise; the choice survives a round trip.
		QVERIFY(fim::read_settings(name).Values.YoutubeThumbnails);
		auto offline              = values;
		offline.YoutubeThumbnails = false;
		offline.ChessIndexGiB     = 8;
		offline.KeepChessEvidence = true;
		fim::write_settings(name, offline);
		QVERIFY(!fim::read_settings(name).Values.YoutubeThumbnails);
		QCOMPARE(fim::read_settings(name).Values.ChessIndexGiB, 8);
		QVERIFY(fim::read_settings(name).Values.KeepChessEvidence);
		fim::write_settings(name, values);
		auto bytes = [&] {
			QFile file(filename);
			if (!file.open(QIODevice::ReadOnly)) {
				return QByteArray{ };
			}
			return file.readAll();
		};
		const auto saved = bytes();
		QVERIFY(!saved.isEmpty());
		std::stop_source stopped;
		stopped.request_stop();
		QVERIFY_THROWS_EXCEPTION(fim::error, fim::write_settings(name, { }, stopped.get_token()));
		QCOMPARE(bytes(), saved);
		auto invalid        = values;
		invalid.ResultLimit = 201;
		QVERIFY_THROWS_EXCEPTION(fim::error, fim::write_settings(name, invalid));
		QCOMPARE(bytes(), saved);
		auto writeBytes = [&](const QByteArray& aContent) {
			QFile file(filename);
			return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(aContent) == aContent.size();
		};
		QVERIFY(writeBytes("{\"version\":2,\"future_preference\":true}"));
		const auto future      = bytes();
		const auto unsupported = fim::read_settings(name);
		QVERIFY(!unsupported.Writable);
		QVERIFY(unsupported.Error.find("Unsupported") != std::string::npos);
		QVERIFY_THROWS_EXCEPTION(fim::error, fim::write_settings(name, values));
		QCOMPARE(bytes(), future);
		auto object = QJsonDocument::fromJson(saved).object();
		object.remove("chess_index_gib");
		object.remove("keep_chess_evidence");
		QVERIFY(writeBytes(QJsonDocument(object).toJson()));
		QCOMPARE(fim::read_settings(name).Values.ChessIndexGiB, 4);
		QVERIFY(!fim::read_settings(name).Values.KeepChessEvidence);
		QVERIFY(fim::read_settings(name).Error.empty());
		object["result_limit"] = 0;
		QVERIFY(writeBytes(QJsonDocument(object).toJson()));
		const auto broken = fim::read_settings(name);
		QCOMPARE(broken.Values, fim::settings{ });
		QVERIFY(!broken.Error.empty());
		QVERIFY(broken.Writable);
		// An explicit save repairs malformed preferences; loading alone preserves them.
		const auto brokenBytes = bytes();
		fim::read_settings(name);
		QCOMPARE(bytes(), brokenBytes);
		fim::write_settings(name, values);
		QCOMPARE(fim::read_settings(name).Values, values);
		object                       = QJsonDocument::fromJson(saved).object();
		object["search_as_you_type"] = "false";
		QVERIFY(writeBytes(QJsonDocument(object).toJson()));
		QVERIFY(!fim::read_settings(name).Error.empty());
		QVERIFY(writeBytes(QByteArray(64 * 1024 + 1, ' ')));
		QVERIFY(fim::read_settings(name).Error.find("64 KiB") != std::string::npos);
	}
	void settings_host()
	{
		QTemporaryDir directory;
		const auto    data = directory.path() + "/library";
		fim::settings values{ fim::search_mode::any_word, false, 1, 3, "es", "vtt" };
		{
			fim::host host(data.toStdString());
			bool      wrongThread{ };
			QObject::connect(&host, &fim::host::settings_changed, &host, [&](const auto&) {
				wrongThread |= QThread::currentThread() != host.thread();
			});
			QTRY_VERIFY_WITH_TIMEOUT(host.settings().Ready, 5000);
			QVERIFY(host.settings().Error.empty());
			host.save_settings(values);
			QVERIFY(host.settings().Busy);
			host.save_settings({ }); // A second intent cannot supersede an in-flight atomic save.
			QTRY_VERIFY_WITH_TIMEOUT(!host.settings().Busy, 5000);
			QCOMPARE(host.settings().Values, values);
			QVERIFY(!wrongThread);
		}
		fim::host reopened(data.toStdString());
		QTRY_VERIFY_WITH_TIMEOUT(reopened.settings().Ready, 5000);
		QCOMPARE(reopened.settings().Values, values);
		const auto first  = directory.path() + "/first.vtt";
		const auto second = directory.path() + "/second.vtt";
		QVERIFY(QFile::copy(QString::fromUtf8(FIM_FIXTURES) + "/simple.vtt", first));
		QVERIFY(QFile::copy(QString::fromUtf8(FIM_FIXTURES) + "/simple.vtt", second));
		QSignalSpy imports(&reopened, &fim::host::operation_changed);
		reopened.import_files({ first.toStdString(), second.toStdString() });
		QTRY_COMPARE_WITH_TIMEOUT(imports.count(), 2, 5000);
		fim::search_projection results;
		bool                   completed{ };
		QObject::connect(&reopened, &fim::host::search_changed, &reopened, [&](const auto& aP) {
			if (!aP.Busy) {
				results   = aP;
				completed = true;
			}
		});
		reopened.search("rollback");
		QTRY_VERIFY_WITH_TIMEOUT(completed, 5000);
		QCOMPARE(results.Hits.size(), std::size_t(1));
		QVERIFY(results.HasMore);
		const auto file = QString::fromStdString(reopened.settings().Filename);
		QVERIFY(QFile::remove(file));
		QVERIFY(
			QDir().mkdir(file)); // Deterministic write failure, independent of account permissions.
		reopened.save_settings({ });
		QTRY_VERIFY_WITH_TIMEOUT(!reopened.settings().Busy, 5000);
		QVERIFY(!reopened.settings().Error.empty());
		QCOMPARE(reopened.settings().Values, values);
	}
	void settings_future_version()
	{
		QTemporaryDir    directory;
		const auto       filename = directory.path() + "/settings.json";
		const QByteArray future("{\"version\":2,\"future_preference\":true}");
		QFile            file(filename);
		QVERIFY(file.open(QIODevice::WriteOnly));
		QCOMPARE(file.write(future), future.size());
		file.close();
		fim::host       host(directory.path().toStdString());
		fim::qt::window window(host);
		window.show();
		QTRY_VERIFY_WITH_TIMEOUT(host.settings().Ready, 5000);
		QVERIFY(!host.settings().Writable);
		window.findChild<QAction*>("settingsAction")->trigger();
		auto* dialog = window.findChild<QDialog*>("settingsWindow");
		QVERIFY(dialog);
		QVERIFY(!dialog->findChild<QComboBox*>("defaultSearchMode")->isEnabled());
		auto* buttons = dialog->findChild<QDialogButtonBox*>("settingsButtons");
		QVERIFY(!buttons->button(QDialogButtonBox::Save)->isEnabled());
		QVERIFY(!buttons->button(QDialogButtonBox::Apply)->isEnabled());
		QVERIFY(dialog->findChild<QLabel*>("settingsStatus")->text().contains("Unsupported"));
		host.save_settings({ });
		QVERIFY(!host.settings().Busy);
		QVERIFY(file.open(QIODevice::ReadOnly));
		QCOMPARE(file.readAll(), future);
		dialog->reject();
	}
	void chess_cleanup()
	{
		QTemporaryDir directory;
		const auto    fixture = qEnvironmentVariable("FIM_TEST_CHESS_DATABASE");
		const auto    path    = directory.filePath("chess-pilot.sqlite");
		if (!fixture.isEmpty()) {
			QVERIFY(QFile::copy(fixture, path));
		}
		fim::host       host(directory.path().toStdString());
		fim::qt::window window(host);
		window.show();
		QTRY_VERIFY(host.settings().Ready && host.imports().Ready);
		window.findChild<QAction*>("settingsAction")->trigger();
		auto* dialog = window.findChild<QDialog*>("settingsWindow");
		QVERIFY(dialog);
		auto* pages = dialog->findChild<QListWidget*>("settingsPages");
		QVERIFY(pages);
		const auto storage = pages->findItems("Library & tools", Qt::MatchExactly);
		QCOMPARE(storage.size(), 1);
		pages->setCurrentItem(storage.front());
		auto* cleanup  = dialog->findChild<QPushButton*>("freeChessSpace");
		auto* evidence = dialog->findChild<QCheckBox*>("keepChessEvidence");
		QVERIFY(cleanup && cleanup->isVisible() && evidence && evidence->isVisible() && !evidence->isChecked());
		const auto capture = qEnvironmentVariable("FIM_CAPTURE_STORAGE");
		if (!capture.isEmpty()) {
			fim::qt::apply_theme(fim::qt::theme_mode::dark);
			QTest::qWait(100);
			QVERIFY(dialog->grab().save(capture + "-dark.png"));
			fim::qt::apply_theme(fim::qt::theme_mode::light);
			dialog->resize(700, 440);
			QTest::qWait(100);
			QVERIFY(dialog->grab().save(capture + "-light.png"));
		}
		// Drive the standard QMessageBox controls deterministically, including on Cocoa.
		const bool nativeDisabled = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
		const auto restore        = qScopeGuard([nativeDisabled] { QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, nativeDisabled); });
		QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
		for (bool confirmed : { false, true }) {
			bool inspected{ };
			QTimer::singleShot(10, dialog, [&] {
				auto* prompt = dialog->findChild<QMessageBox*>("chessCleanupPrompt");
				QVERIFY(prompt);
				const auto dismiss = qScopeGuard([prompt] { prompt->reject(); });
				QCOMPARE(prompt->defaultButton(), prompt->button(QMessageBox::Cancel));
				QVERIFY(prompt->informativeText().contains("unfinished"));
				auto* remove = prompt->findChild<QPushButton*>("removeFrameData");
				QVERIFY(remove && prompt->buttonRole(remove) == QMessageBox::DestructiveRole);
				if (!capture.isEmpty() && !confirmed) {
					QVERIFY(prompt->grab().save(capture + "-prompt.png"));
				}
				inspected = true;
				if (confirmed) {
					remove->click();
				} else {
					QTest::keyClick(prompt, Qt::Key_Return);
				}
			});
			cleanup->click();
			QVERIFY(inspected);
			QCOMPARE(host.imports().Jobs.size(), confirmed ? 1U : 0U);
		}
		const auto& cleanupJob = host.imports().Jobs.front();
		QTRY_VERIFY(cleanupJob.State == fim::import_state::complete || cleanupJob.State == fim::import_state::attention);
		QVERIFY2(cleanupJob.State == fim::import_state::complete, cleanupJob.Message.c_str());
		QVERIFY(cleanupJob.DiscardEvidence);
		dialog->reject();
		if (fixture.isEmpty()) {
			QVERIFY(!QFileInfo::exists(path));
			return;
		}
		const auto& result = host.imports().Jobs.front().Message;
		QVERIFY2(result.starts_with("Reduced ") && !result.starts_with("Reduced 0 ") && result.find("Freed ") != std::string::npos, result.c_str());
		window.findChild<QAction*>("chessStudyAction")->trigger();
		window.findChild<QComboBox*>("chessMode")->setCurrentIndex(2);
		window.findChild<QLineEdit*>("chessPosition")->setText("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
		window.findChild<QPushButton*>("chessFind")->click();
		QTRY_VERIFY(window.findChild<QTextEdit*>("chessDetails")->toPlainText().contains("Positions only"));
		QVERIFY(!window.findChild<QPushButton*>("chessReview")->isEnabled());
		QVERIFY(window.findChild<QPushButton*>("chessOpen")->isEnabled());
	}
	void settings_presentation()
	{
		QTemporaryDir   directory;
		fim::host       host(directory.path().toStdString());
		fim::qt::window window(host);
		window.show();
		QTRY_VERIFY_WITH_TIMEOUT(host.settings().Ready, 5000);
		auto* action = window.findChild<QAction*>("settingsAction");
		QVERIFY(action);
		QCOMPARE(action->menuRole(), QAction::PreferencesRole);
		action->trigger();
		QPointer<QDialog> dialog = window.findChild<QDialog*>("settingsWindow");
		QVERIFY(dialog);
		action->trigger();
		QCOMPARE(window.findChildren<QDialog*>("settingsWindow").size(), 1);
		auto* buttons  = dialog->findChild<QDialogButtonBox*>("settingsButtons");
		auto* mode     = dialog->findChild<QComboBox*>("defaultSearchMode");
		auto* live     = dialog->findChild<QCheckBox*>("searchAsYouType");
		auto* limit    = dialog->findChild<QSpinBox*>("resultLimit");
		auto* lead     = dialog->findChild<QSpinBox*>("playbackLeadIn");
		auto* language = dialog->findChild<QLineEdit*>("defaultCaptionLanguage");
		auto* format   = dialog->findChild<QComboBox*>("defaultExportFormat");
		QVERIFY(buttons && mode && live && limit && lead && language && format);
		mode->setCurrentIndex(1);
		live->setChecked(false);
		limit->setValue(25);
		auto* storage = dialog->findChild<QSpinBox*>("chessIndexLimit");
		QVERIFY(storage);
		QCOMPARE(storage->value(), 4);
		storage->setValue(8);
		auto* keep = dialog->findChild<QCheckBox*>("keepChessEvidence");
		QVERIFY(keep && !keep->isChecked());
		keep->setChecked(true);
		lead->setValue(3);
		language->setText("en;bad");
		buttons->button(QDialogButtonBox::Save)->click();
		QVERIFY(dialog->isVisible());
		QCOMPARE(host.settings().Values, fim::settings{ });
		QVERIFY(dialog->findChild<QLabel*>("settingsStatus")->text().contains("language code"));
		language->setText("pt-BR");
		format->setCurrentIndex(3);
		const fim::settings values{ fim::search_mode::phrase, false, 25, 3, "pt-BR", "srt", "system", true, 8, true };
		buttons->button(QDialogButtonBox::Apply)->click();
		QTRY_VERIFY_WITH_TIMEOUT(!host.settings().Busy, 5000);
		QCOMPARE(host.settings().Values, values);
		QVERIFY(dialog->isVisible());
		QCOMPARE(window.findChild<QComboBox*>("searchMode")->currentIndex(), 1);
		bool inspectedLanguage{ };
		QTimer::singleShot(0, &window, [&] {
			auto* import = qobject_cast<QDialog*>(QApplication::activeModalWidget());
			QVERIFY(import);
			auto* captionLanguage = import->findChild<QLineEdit*>("captionLanguage");
			QVERIFY(captionLanguage);
			QCOMPARE(captionLanguage->text(), QString("pt-BR"));
			inspectedLanguage = true;
			import->reject();
		});
		window.findChild<QAction*>("youtubeImportAction")->trigger();
		QVERIFY(inspectedLanguage);
		host.import_files({ std::string(FIM_FIXTURES) + "/simple.vtt" });
		QTRY_COMPARE_WITH_TIMEOUT(window.findChild<QListView*>("library")->model()->rowCount(), 1,
								  5000);
		QSignalSpy searches(&host, &fim::host::search_changed);
		auto*      query = window.findChild<QLineEdit*>("search");
		query->setText("rollback");
		QTest::qWait(300);
		QCOMPARE(searches.count(), 0);
		QTest::keyClick(query, Qt::Key_Return);
		QTRY_COMPARE_WITH_TIMEOUT(searches.count(), 2, 5000);
		auto* exportAction = window.findChild<QAction*>("exportAction");
		QTRY_VERIFY_WITH_TIMEOUT(exportAction->isEnabled(), 5000);
		// The native macOS save sheet does not expose its filename through
		// selectedFiles() before acceptance. Inspect the Qt dialog deterministically.
		const bool original       = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
		const auto restoreDialogs = qScopeGuard([original] { QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, original); });
		QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
		bool inspectedExport{ };
		QTimer::singleShot(0, &window, [&] {
			auto* exportDialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
			QVERIFY(exportDialog);
			const auto dismiss = qScopeGuard([exportDialog] { exportDialog->reject(); });
			QCOMPARE(exportDialog->selectedNameFilter(), QString("SubRip (*.srt)"));
			QVERIFY(exportDialog->selectedFiles().front().endsWith("transcript.srt"));
			inspectedExport = true;
		});
		exportAction->trigger();
		QVERIFY(inspectedExport);
		buttons->button(QDialogButtonBox::RestoreDefaults)->click();
		QCOMPARE(mode->currentIndex(), 0);
		QCOMPARE(host.settings().Values, values); // Defaults are only a draft until applied.
		buttons->button(QDialogButtonBox::Cancel)->click();
		action->trigger(); // Reopen before the old dialog's deferred destruction.
		QTRY_VERIFY(dialog.isNull());
		QCOMPARE(host.settings().Values, values);
		dialog = window.findChild<QDialog*>("settingsWindow");
		QVERIFY(dialog);
		QVERIFY(dialog->isVisible());
		QCOMPARE(dialog->findChild<QLineEdit*>("defaultCaptionLanguage")->text(),
				 QString("pt-BR"));
		buttons = dialog->findChild<QDialogButtonBox*>("settingsButtons");
		buttons->button(QDialogButtonBox::RestoreDefaults)->click();
		buttons->button(QDialogButtonBox::Save)->click();
		QTRY_VERIFY_WITH_TIMEOUT(dialog.isNull(), 5000);
		QCOMPARE(host.settings().Values, fim::settings{ });
		QCOMPARE(fim::read_settings(host.settings().Filename).Values, fim::settings{ });
		action->trigger();
		dialog  = window.findChild<QDialog*>("settingsWindow");
		buttons = dialog->findChild<QDialogButtonBox*>("settingsButtons");
		dialog->findChild<QSpinBox*>("resultLimit")->setValue(10);
		QVERIFY(QFile::remove(QString::fromStdString(host.settings().Filename)));
		QVERIFY(QDir().mkdir(QString::fromStdString(host.settings().Filename)));
		buttons->button(QDialogButtonBox::Save)->click();
		QTRY_VERIFY_WITH_TIMEOUT(!host.settings().Busy, 5000);
		QVERIFY(dialog->isVisible());
		QCOMPARE(host.settings().Values, fim::settings{ });
		QVERIFY(!dialog->findChild<QLabel*>("settingsStatus")->text().isEmpty());
		window.close();
	}
	void theme_presentation()
	{
		using fim::qt::theme_mode;
		using fim::qt::theme_variant;
		QTemporaryDir directory;
		// A settings file written before themes existed keeps the System theme.
		const QByteArray legacy("{\"version\":1,\"search_mode\":\"all_words\",\"search_as_you_type\":true,"
								"\"result_limit\":100,\"playback_lead_in_seconds\":0,"
								"\"caption_language\":\"en\",\"export_format\":\"md\"}");
		QFile            legacyFile(directory.path() + "/settings.json");
		QVERIFY(legacyFile.open(QIODevice::WriteOnly));
		QCOMPARE(legacyFile.write(legacy), legacy.size());
		legacyFile.close();
		fim::host       host(directory.path().toStdString());
		fim::qt::window window(host);
		window.show();
		QTRY_VERIFY_WITH_TIMEOUT(host.settings().Ready, 5000);
		QVERIFY(host.settings().Error.empty());
		QCOMPARE(host.settings().Values, fim::settings{ });
		QCOMPARE(fim::qt::current_theme_mode(), theme_mode::system);

		// Words stay readable on the masthead, on its button and under the highlighter in every theme.
		for (const auto variant : { theme_variant::light, theme_variant::dark, theme_variant::high_contrast_light, theme_variant::high_contrast_dark }) {
			const auto&  colors = fim::qt::builtin_theme_colors(variant);
			const bool   high   = variant == theme_variant::high_contrast_light || variant == theme_variant::high_contrast_dark;
			const double floor  = high ? 7.0 : 4.5;
			QVERIFY(fim::qt::contrast_ratio(colors.MastheadText, colors.Masthead) >= floor);
			QVERIFY(fim::qt::contrast_ratio(colors.Trim, colors.Masthead) >= 3.0);
			QVERIFY(fim::qt::contrast_ratio(colors.BaseText, colors.Marker) >= 4.5);
			const auto selected = fim::qt::derive_palette(colors).color(QPalette::HighlightedText);
			QVERIFY(fim::qt::contrast_ratio(selected, colors.Selection) >= 4.5);
			QVERIFY(fim::qt::contrast_ratio(selected, colors.Marker) >= 4.5);
		}

		// View > Theme applies to the whole application and saves at once.
		auto* darkAction = window.findChild<QAction*>("themeAction_dark");
		QVERIFY(darkAction);
		darkAction->trigger();
		QTRY_COMPARE_WITH_TIMEOUT(host.settings().Values.Theme, std::string("dark"), 5000);
		QTRY_VERIFY_WITH_TIMEOUT(!host.settings().Busy, 5000);
		const auto dark = fim::qt::builtin_theme_colors(theme_variant::dark);
		QCOMPARE(fim::qt::current_theme_mode(), theme_mode::dark);
		QCOMPARE(QApplication::palette().color(QPalette::Window), dark.Surface);
		QCOMPARE(QApplication::palette().color(QPalette::WindowText), dark.Text);
		QVERIFY(darkAction->isChecked());
		QCOMPARE(fim::read_settings(host.settings().Filename).Values.Theme, std::string("dark"));

		// A tile in Settings previews at once; Cancel restores the saved theme and writes nothing.
		auto* action = window.findChild<QAction*>("settingsAction");
		action->trigger();
		QPointer<QDialog> dialog = window.findChild<QDialog*>("settingsWindow");
		QVERIFY(dialog);
		auto* strip   = dialog->findChild<QWidget*>("themeStrip");
		auto* buttons = dialog->findChild<QDialogButtonBox*>("settingsButtons");
		QVERIFY(strip && buttons);
		QVERIFY(!buttons->button(QDialogButtonBox::Apply)->isEnabled());
		QTest::keyClick(strip, Qt::Key_Left);
		QCOMPARE(fim::qt::current_theme_mode(), theme_mode::dark); // Moving focus alone chooses nothing.
		QTest::keyClick(strip, Qt::Key_Return);
		const auto light = fim::qt::builtin_theme_colors(theme_variant::light);
		QCOMPARE(fim::qt::current_theme_mode(), theme_mode::light);
		QCOMPARE(QApplication::palette().color(QPalette::Window), light.Surface);
		QCOMPARE(host.settings().Values.Theme, std::string("dark"));
		QVERIFY(buttons->button(QDialogButtonBox::Apply)->isEnabled());
		buttons->button(QDialogButtonBox::Cancel)->click();
		QCOMPARE(fim::qt::current_theme_mode(), theme_mode::dark);
		QCOMPARE(QApplication::palette().color(QPalette::Window), dark.Surface);
		QCOMPARE(fim::read_settings(host.settings().Filename).Values.Theme, std::string("dark"));

		// Save keeps the chosen theme and the View menu follows it.
		action->trigger();
		QTRY_VERIFY(dialog.isNull());
		dialog = window.findChild<QDialog*>("settingsWindow");
		QVERIFY(dialog);
		strip   = dialog->findChild<QWidget*>("themeStrip");
		buttons = dialog->findChild<QDialogButtonBox*>("settingsButtons");
		QTest::keyClick(strip, Qt::Key_Right, Qt::NoModifier);
		QTest::keyClick(strip, Qt::Key_Right, Qt::NoModifier);
		QTest::keyClick(strip, Qt::Key_Right, Qt::NoModifier);
		QTest::keyClick(strip, Qt::Key_Space);
		QCOMPARE(fim::qt::current_theme_mode(), theme_mode::high_contrast_dark);
		buttons->button(QDialogButtonBox::Save)->click();
		QTRY_VERIFY_WITH_TIMEOUT(dialog.isNull(), 5000);
		QCOMPARE(host.settings().Values.Theme, std::string("high_contrast_dark"));
		QCOMPARE(fim::qt::current_theme_mode(), theme_mode::high_contrast_dark);
		QCOMPARE(QApplication::palette().color(QPalette::Window),
				 fim::qt::builtin_theme_colors(theme_variant::high_contrast_dark).Surface);
		QVERIFY(window.findChild<QAction*>("themeAction_high_contrast_dark")->isChecked());
		QVERIFY(!darkAction->isChecked());

		// Restore Defaults drafts the System theme like every other default.
		action->trigger();
		dialog = window.findChild<QDialog*>("settingsWindow");
		QVERIFY(dialog);
		buttons = dialog->findChild<QDialogButtonBox*>("settingsButtons");
		buttons->button(QDialogButtonBox::RestoreDefaults)->click();
		QCOMPARE(fim::qt::current_theme_mode(), theme_mode::system);
		QCOMPARE(host.settings().Values.Theme, std::string("high_contrast_dark"));
		buttons->button(QDialogButtonBox::Save)->click();
		QTRY_VERIFY_WITH_TIMEOUT(dialog.isNull(), 5000);
		QCOMPARE(host.settings().Values, fim::settings{ });
		QCOMPARE(fim::qt::current_theme_mode(), theme_mode::system);
		QVERIFY(window.findChild<QAction*>("themeAction_system")->isChecked());
		window.close();
	}
	void local_chess_import()
	{
		QTemporaryDir directory;
		const auto    source   = qEnvironmentVariable("FIM_TEST_LOCAL_VIDEO");
		const bool    supplied = !source.isEmpty();
		const auto    movie    = directory.filePath("example.mkv");
		if (supplied) {
			QVERIFY(QFile::copy(source, movie));
		} else {
			QFile bad(movie);
			QVERIFY(bad.open(QIODevice::WriteOnly));
			bad.write("invalid synthetic video");
			bad.close();
			QVERIFY(QFile::copy(QString::fromUtf8(FIM_FIXTURES) + "/simple.vtt", directory.filePath("example.vtt")));
		}
		fim::host                              host(directory.path().toStdString());
		std::vector<fim::operation_projection> results;
		bool                                   sawProgress{ };
		QObject::connect(&host, &fim::host::operation_changed, &host, [&](const auto& aP) {
			sawProgress |= aP.Busy && aP.Permille > 0 && aP.Permille < 1000;
			if (!aP.Busy) {
				results.push_back(aP);
			}
		});
		host.import_files({ movie.toStdString() }, true);
		QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, supplied ? 100000 : 6000);
		const auto& result = results.front();
		if (supplied) {
			QVERIFY2(!result.Error, result.Message.c_str());
			QVERIFY(sawProgress);
			QVERIFY(result.Message.find("1 chess video indexed") != std::string::npos);
		} else {
			QVERIFY(result.Error);
			QVERIFY(result.Message.find("Chess") != std::string::npos);
			QVERIFY(result.Message.find("Imported 1 item") != std::string::npos);
		}
	}
	void sidecar_import()
	{
		QTemporaryDir directory;
		QFile         media(directory.path() + "/talk.mp4");
		QVERIFY(media.open(QIODevice::WriteOnly));
		media.write("disposable media fixture");
		media.close();
		QVERIFY(QFile::copy(QString::fromUtf8(FIM_FIXTURES) + "/simple.vtt",
							directory.path() + "/talk.vtt"));
		fim::host host((directory.path() + "/library").toStdString());
		int       terminals{ };
		bool      failed{ };
		QObject::connect(&host, &fim::host::operation_changed, &host, [&](const auto& aP) {
			if (!aP.Busy) {
				++terminals;
				failed = aP.Error;
			}
		});
		host.import_files({ (directory.path() + "/talk.mp4").toStdString() });
		QTRY_COMPARE_WITH_TIMEOUT(terminals, 1, 5000);
		QVERIFY(!failed);
		fim::library_projection library;
		QObject::connect(&host, &fim::host::library_changed, &host,
						 [&](const auto& aP) { library = aP; });
		host.load_library();
		QTRY_COMPARE_WITH_TIMEOUT(library.Total, std::int64_t(1), 5000);
		QCOMPARE(library.Media.front().Title, std::string("talk"));
		QCOMPARE(library.Media.front().CueCount, 4);
		QVERIFY(library.Media.front().PlaybackUri.ends_with("/talk.mp4"));
		host.import_files({ (directory.path() + "/missing.mp4").toStdString() });
		QTRY_COMPARE_WITH_TIMEOUT(terminals, 2, 5000);
		QVERIFY(failed);
	}
	void public_host()
	{
		QTemporaryDir directory;
		QVERIFY(directory.isValid());
		fim::host                              host(directory.path().toStdString());
		std::vector<fim::operation_projection> terminal;
		QObject::connect(&host, &fim::host::operation_changed, &host, [&](const auto& aP) {
			if (!aP.Busy) {
				terminal.push_back(aP);
			}
		});
		host.import_files({ std::string(FIM_FIXTURES) + "/simple.vtt" });
		QTRY_COMPARE_WITH_TIMEOUT(terminal.size(), std::size_t(1), 5000);
		QVERIFY(!terminal.back().Error);
		fim::library_projection library;
		QObject::connect(&host, &fim::host::library_changed, &host,
						 [&](const auto& aP) { library = aP; });
		host.load_library();
		QTRY_COMPARE_WITH_TIMEOUT(library.Total, std::int64_t(1), 5000);
		QVERIFY(library.Error.empty());
		const auto                          id = library.Media.front().Id;
		std::vector<fim::search_projection> searches;
		QObject::connect(&host, &fim::host::search_changed, &host, [&](const auto& aP) {
			if (!aP.Busy) {
				searches.push_back(aP);
			}
		});
		host.search("rollback");
		host.search("server");
		QTRY_COMPARE_WITH_TIMEOUT(searches.size(), std::size_t(1), 5000);
		QCOMPARE(searches.back().Query, std::string("server"));
		QCOMPARE(searches.back().Hits.size(), std::size_t(1));
		QCOMPARE(searches.back().Hits.front().StartMs, fim::milliseconds(8500));
		std::vector<fim::context_projection> contexts;
		QObject::connect(&host, &fim::host::context_changed, &host, [&](const auto& aP) {
			if (aP.Media.Id) {
				contexts.push_back(aP);
			}
		});
		host.show_context(id, 0);
		host.show_context(id, 2);
		QTRY_COMPARE_WITH_TIMEOUT(contexts.size(), std::size_t(1), 5000);
		QCOMPARE(contexts.back().SelectedOrdinal, 2);
		const auto output = directory.path() + "/transcript.vtt";
		host.export_media(id, output.toStdString(), "vtt");
		QTRY_COMPARE_WITH_TIMEOUT(terminal.size(), std::size_t(2), 5000);
		QVERIFY(!terminal.back().Error);
		QFile exportFile(output);
		QVERIFY(exportFile.open(QIODevice::ReadOnly));
		const auto preserved = exportFile.readAll();
		QVERIFY(preserved.startsWith("WEBVTT"));
		exportFile.close();
		host.export_media(id, output.toStdString(), "html");
		QTRY_COMPARE_WITH_TIMEOUT(terminal.size(), std::size_t(3), 5000);
		QVERIFY(terminal.back().Error);
		QVERIFY(exportFile.open(QIODevice::ReadOnly));
		QCOMPARE(exportFile.readAll(), preserved);
		host.open_media(id, 3000);
		QTRY_COMPARE_WITH_TIMEOUT(terminal.size(), std::size_t(4), 5000);
		QVERIFY(terminal.back().Error);
		QVERIFY(terminal.back().Message.find("No playable media") != std::string::npos);
	}
	void presentation()
	{
		QTemporaryDir   directory;
		fim::host       host(directory.path().toStdString());
		fim::qt::window window(host);
		window.resize(1000, 650);
		window.show();
		auto* query      = window.findChild<QLineEdit*>("search");
		auto* results    = window.findChild<QListView*>("results");
		auto* library    = window.findChild<QListView*>("library");
		auto* transcript = window.findChild<QTableView*>("transcript");
		QVERIFY(query && results && library && transcript);
		QCOMPARE(query->accessibleName(), QString("Search spoken words"));
		QSignalSpy resets(results->model(), &QAbstractItemModel::modelReset);
		host.import_files({ std::string(FIM_FIXTURES) + "/simple.vtt" });
		QTRY_COMPARE_WITH_TIMEOUT(library->model()->rowCount(), 1, 5000);
		query->setFocus();
		QTest::keyClicks(query, "rollback networking");
		QTest::keyClick(query, Qt::Key_Return);
		QTRY_COMPARE_WITH_TIMEOUT(results->model()->rowCount(), 1, 5000);
		QTRY_COMPARE_WITH_TIMEOUT(transcript->model()->rowCount(), 4, 5000);
		QVERIFY(results->currentIndex().isValid());
		QCOMPARE(resets.count(), 0);
		auto* status = window.findChild<QLabel*>("status");
		QVERIFY(status);
		QSignalSpy searches(&host, &fim::host::search_changed);
		host.import_files({ (directory.path() + "/missing.mp4").toStdString() });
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
	void incremental_model()
	{
		fim::qt::media_model model;
		const fim::media     a{ 1, "A", "", "", 1, 1000 }, b{ 2, "B", "", "", 1, 1000 };
		model.apply({ a, b });
		QPersistentModelIndex selected(model.index(1));
		QSignalSpy            resets(&model, &QAbstractItemModel::modelReset);
		QSignalSpy            moves(&model, &QAbstractItemModel::rowsMoved);
		QSignalSpy            changes(&model, &QAbstractItemModel::dataChanged);
		model.apply({ b, a });
		QVERIFY(selected.isValid());
		QCOMPARE(selected.row(), 0);
		QCOMPARE(model.data(selected, Qt::DisplayRole).toString(), QString("B"));
		QCOMPARE(resets.count(), 0);
		QCOMPARE(moves.count(), 1);
		QCOMPARE(changes.count(), 0);
		model.apply({ b, a });
		QCOMPARE(changes.count(), 0);
		auto renamed  = b;
		renamed.Title = "Renamed";
		model.apply({ renamed, a });
		QCOMPARE(changes.count(), 1);
		QCOMPARE(model.data(selected, Qt::DisplayRole).toString(), QString("Renamed"));
	}
	void shutdown_pending()
	{
		QTemporaryDir directory;
		auto          host = std::make_unique<fim::host>(directory.path().toStdString());
		host->import_files({ std::string(FIM_FIXTURES) + "/simple.vtt" });
		for (int i = 0; i < 12; ++i) {
			host->search("rollback");
		}
		host.reset();
		QCoreApplication::processEvents();
		QVERIFY(true); // Under sanitizers this exercises queued callbacks after owning host
					   // destruction.
	}
	void row_accessibility()
	{
		fim::qt::media_model model;
		const fim::media     a{ 1, "A", "", "", 1, 1000 }, b{ 2, "B", "", "", 1, 1000 };
		model.apply({ a, b });
		auto view = std::make_unique<QListView>();
		view->setModel(&model);
		view->setAccessibleName("Fixture library");
		fim::qt::enable_row_accessibility(view.get());
		auto* rows = QAccessible::queryAccessibleInterface(view.get());
		QVERIFY(rows);
		QCOMPARE(rows->role(), QAccessible::List);
		QVERIFY(!rows->tableInterface());
		QCOMPARE(rows->childCount(), 2);
		auto*      selected   = rows->child(1);
		const auto selectedId = QAccessible::uniqueId(selected);
		selected->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
		QCOMPARE(rows->selectionInterface()->selectedItemCount(), 1);
		model.apply({ b, a });
		QCOMPARE(QAccessible::uniqueId(rows->child(0)), selectedId);
		QCOMPARE(rows->selectionInterface()->selectedItems().front()->text(QAccessible::Name),
				 QString("B"));
		model.apply({ a });
		QVERIFY(!QAccessible::accessibleInterface(selectedId));
		const auto remainingId = QAccessible::uniqueId(rows->child(0));
		view.reset();
		QVERIFY(!QAccessible::accessibleInterface(remainingId));

		QComboBox mode;
		mode.addItems({ "All words", "Exact phrase", "Any word" });
		fim::qt::enable_row_accessibility(mode.view());
		auto* options = QAccessible::queryAccessibleInterface(mode.view());
		QCOMPARE(options->childCount(), 3);
		QVERIFY(!options->tableInterface());
		mode.show();
		mode.showPopup();
		options->child(1)->actionInterface()->doAction(QAccessibleActionInterface::pressAction());
		QCOMPARE(mode.currentIndex(), 1);
	}
	void source_catalog_and_cancellation()
	{
		QTemporaryDir       directory;
		const auto          catalogPath = (directory.path() + "/youtube-sources.sqlite").toStdString();
		fim::source_catalog catalog(catalogPath);
		const auto          fixture = std::string(FIM_FIXTURES) + "/../cpp/youtube_fixture.py";
		auto                page    = fim::resolve_youtube_source("https://www.youtube.com/playlist?list=PLfixture",
																  0, false, { }, fixture);
		auto                batch   = fim::create_caption_batch(catalog, page, { page.Entries.front().Source.Url },
																"en", false);
		auto                changed = batch;
		changed.Language            = "es";
		QVERIFY_THROWS_EXCEPTION(fim::error, catalog.save_batch(changed));
		changed = batch;
		changed.Items.clear();
		QVERIFY_THROWS_EXCEPTION(fim::error, catalog.save_batch(changed));
		fim::library     library((directory.path() + "/library.sqlite3").toStdString());
		std::stop_source stopped;
		stopped.request_stop();
		auto cancelled = fim::run_caption_batch(catalog, library, batch, stopped.get_token(), { }, fixture);
		QCOMPARE(cancelled.Items.front().State, std::string("cancelled"));
		auto resumed = fim::run_caption_batch(catalog, library, catalog.batch(batch.Id), { }, { }, fixture);
		QCOMPARE(resumed.Items.front().State, std::string("imported"));
		QCOMPARE(library.list_media().Total, std::int64_t(1));
		// Checkpoint admission budget survives a crash and cannot reset on resume.
		auto budget      = fim::create_caption_batch(catalog, page, { page.Entries[1].Source.Url }, "en", false);
		budget.ElapsedMs = 120 * 60 * 1000;
		catalog.save_batch(budget);
		auto exhausted = fim::run_caption_batch(catalog, library, catalog.batch(budget.Id), { }, { }, fixture);
		QVERIFY(exhausted.Items.front().Error.find("budget") != std::string::npos);
		QCOMPARE(library.list_media().Total, std::int64_t(1));
		std::stop_source stop;
		auto             future = std::async(std::launch::async, [&] {
			try {
				fim::resolve_youtube_source("https://www.youtube.com/playlist?list=PLhang", 0,
											false, stop.get_token(), fixture);
			} catch (const fim::error& e) {
				return std::string(e.what());
			}
			return std::string{ };
		});
		QTest::qWait(150);
		const auto began = std::chrono::steady_clock::now();
		stop.request_stop();
		QCOMPARE(future.get(), std::string("Cancelled"));
		QVERIFY(std::chrono::steady_clock::now() - began < std::chrono::seconds(3));
	}
	void youtube_page_selection()
	{
		QTemporaryDir directory;
		QVERIFY(directory.isValid());
		const auto oldPath = qgetenv("PATH");
		const auto restore = qScopeGuard([&] { qputenv("PATH", oldPath); });
		const auto tool    = directory.path() + "/yt-dlp";
		QVERIFY(QFile::copy(QString::fromUtf8(FIM_FIXTURES) + "/../cpp/youtube_fixture.py", tool));
		QVERIFY(QFile::setPermissions(tool, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
		qputenv("PATH", directory.path().toUtf8() + ":" + oldPath);
		fim::host host((directory.path() + "/data").toStdString());
		QTRY_VERIFY_WITH_TIMEOUT(host.settings().Ready, 5000);
		fim::qt::you_tube_dialog dialog(host, "en");
		dialog.show();
		auto* url          = dialog.findChild<QLineEdit*>("youtubeUrl");
		auto* discover     = dialog.findChild<QPushButton*>("youtubeDiscover");
		auto* entries      = dialog.findChild<QTreeWidget*>("youtubeEntries");
		auto* page         = dialog.findChild<QCheckBox*>("youtubeSelectPage");
		auto* whole        = dialog.findChild<QCheckBox*>("youtubeAll");
		auto* importButton = dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
		QVERIFY(url && discover && entries && page && whole && importButton);
		QVERIFY(entries->header()->isAncestorOf(page));
		QVERIFY(!page->isEnabled() && !importButton->isEnabled());
		url->setText("https://www.youtube.com/playlist?list=PLpages");
		discover->click();
		QVERIFY(!page->isEnabled());
		QTRY_COMPARE_WITH_TIMEOUT(entries->topLevelItemCount(), 50, 5000);
		QVERIFY(page->isVisible() && page->isEnabled());
		QCOMPARE(page->checkState(), Qt::PartiallyChecked);
		QVERIFY(QAccessible::queryAccessibleInterface(page)->state().checkStateMixed);
		if (qEnvironmentVariableIsSet("FIM_CAPTURE_HEADER")) {
			QTest::qWait(100);
			QVERIFY(dialog.grab().save(qEnvironmentVariable("FIM_CAPTURE_HEADER")));
		}
		const auto selected = [&] {
			int count{ };
			for (int i = 0; i < entries->topLevelItemCount(); ++i) {
				if (entries->topLevelItem(i)->checkState(0) == Qt::Checked) {
					++count;
				}
			}
			return count;
		};
		QCOMPARE(selected(), 5);
		QTest::mouseClick(page, Qt::LeftButton);
		QCOMPARE(selected(), 50);
		QCOMPARE(page->checkState(), Qt::Checked);
		QVERIFY(!whole->isChecked());
		QTest::mouseClick(page, Qt::LeftButton);
		QCOMPARE(selected(), 0);
		QCOMPARE(page->checkState(), Qt::Unchecked);
		QVERIFY(!importButton->isEnabled());
		page->setFocus();
		QTest::keyClick(page, Qt::Key_Space);
		QCOMPARE(selected(), 50);
		QVERIFY(importButton->isEnabled());
		entries->topLevelItem(8)->setCheckState(0, Qt::Unchecked);
		QCOMPARE(page->checkState(), Qt::PartiallyChecked);
		whole->click();
		QCOMPARE(selected(), 50);
		QVERIFY(!page->isEnabled());
		whole->click();
		QVERIFY(page->isEnabled());
		QCOMPARE(selected(), 49);
		QCOMPARE(page->checkState(), Qt::PartiallyChecked);
		url->setText("https://www.youtube.com/@fixture/playlists");
		discover->click();
		QTRY_COMPARE_WITH_TIMEOUT(entries->topLevelItemCount(), 2, 5000);
		QVERIFY(!page->isEnabled() && !importButton->isEnabled());
		QVERIFY(!entries->topLevelItem(0)->flags().testFlag(Qt::ItemIsUserCheckable));
	}
	void bulk_channels()
	{
		QTemporaryDir directory;
		const auto    data     = directory.filePath("data").toStdString();
		const auto    previous = qgetenv("PATH");
		const auto    restore  = qScopeGuard([&] {
			qputenv("PATH", previous);
			qunsetenv("FIM_FIXTURE_HOLD");
		});
		const auto    tool     = directory.filePath("yt-dlp");
		QVERIFY(QFile::copy(QString::fromUtf8(FIM_FIXTURES) + "/../cpp/youtube_fixture.py", tool));
		QVERIFY(QFile::setPermissions(tool, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
		qputenv("PATH", directory.path().toUtf8() + ":" + previous);
		qputenv("FIM_FIXTURE_HOLD", "yes");
		{
			fim::host host(data);
			QTRY_VERIFY(host.imports().Ready);
			fim::qt::you_tube_dialog dialog(host, "en");
			fim::qt::apply_theme(fim::qt::theme_mode::dark);
			dialog.setAttribute(Qt::WA_DontShowOnScreen);
			dialog.show();
			auto* tabs   = dialog.findChild<QTabBar*>("youtubeScope");
			auto* urls   = dialog.findChild<QPlainTextEdit*>("youtubeChannels");
			auto* submit = dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
			tabs->setCurrentIndex(1);
			QVERIFY(urls->isVisible() && !submit->isEnabled());
			urls->setPlainText("@endgameworkshop\nhttps://youtu.be/abcdefghijk");
			QVERIFY(dialog.findChild<QLabel*>("youtubeStatus")->text().contains("Line 2"));
			QVERIFY(!submit->isEnabled() && host.imports().Jobs.empty());
			urls->setPlainText("@endgameworkshop\nhttps://www.youtube.com/@endgameworkshop/videos\n@quietpositions\n@rooklessons");
			QVERIFY(submit->isEnabled());
			QVERIFY(submit->text().contains("3 channels"));
			tabs->setCurrentIndex(0);
			QVERIFY(!submit->isEnabled());
			tabs->setCurrentIndex(1);
			dialog.findChild<QCheckBox*>("youtubeChess")->setChecked(true);
			if (qEnvironmentVariableIsSet("FIM_CAPTURE_BULK")) {
				dialog.resize(800, 460);
				QTest::qWait(100);
				QVERIFY(dialog.grab().save(qEnvironmentVariable("FIM_CAPTURE_BULK")));
			}
			submit->click();
			QVERIFY(!dialog.isVisible());
			const auto& jobs = host.imports().Jobs;
			QCOMPARE(jobs.size(), 3U);
			QCOMPARE(jobs[0].Request.Page.Source, fim::plan_youtube_source("https://www.youtube.com/@endgameworkshop"));
			QCOMPARE(jobs[1].Request.Page.Source, fim::plan_youtube_source("https://www.youtube.com/@quietpositions"));
			QCOMPARE(jobs[2].Request.Page.Source, fim::plan_youtube_source("https://www.youtube.com/@rooklessons"));
			QVERIFY(jobs[2].Request.All && jobs[2].Request.IncludeTabs && jobs[2].Request.Chess);
			QTRY_VERIFY(!jobs[0].Current.ActiveCaption.empty());
			QCOMPARE(jobs[0].State, fim::import_state::running);
			QCOMPARE(jobs[1].State, fim::import_state::queued);
			QCOMPARE(jobs[2].State, fim::import_state::queued);
		}
		fim::host host(data);
		QTRY_VERIFY(host.imports().Ready);
		QCOMPARE(host.imports().Jobs.size(), 3U);
		QTRY_VERIFY(!host.imports().Jobs.front().Current.ActiveCaption.empty());
		for (const auto& job : host.imports().Jobs) {
			QCOMPARE(job.State, &job == &host.imports().Jobs.front() ? fim::import_state::running : fim::import_state::queued);
			QVERIFY(job.Request.All && job.Request.Chess && job.Request.IncludeTabs);
		}
		QVERIFY(host.imports().Warning.empty());
	}
	void protected_import_history()
	{
		QTemporaryDir    directory;
		QFile            file(directory.filePath("imports.json"));
		const QByteArray future = R"({"schema":"future","jobs":[]})";
		QVERIFY(file.open(QIODevice::WriteOnly));
		QCOMPARE(file.write(future), future.size());
		file.close();
		{
			fim::host host(directory.path().toStdString());
			QTRY_VERIFY(host.imports().Ready);
			QVERIFY(!host.imports().Warning.empty());
			host.import_files({ std::string(FIM_FIXTURES) + "/simple.vtt" });
			QTRY_COMPARE(host.imports().Jobs.front().State, fim::import_state::complete);
		}
		QVERIFY(file.open(QIODevice::ReadOnly));
		QCOMPARE(file.readAll(), future);
	}
	void background_queue()
	{
		QTemporaryDir directory;
		const auto    data    = directory.filePath("data").toStdString();
		const auto    oldPath = qgetenv("PATH");
		const auto    restore = qScopeGuard([&] {qputenv("PATH",oldPath);qunsetenv("FIM_FIXTURE_HOLD");qunsetenv("FIM_FIXTURE_429"); });
		const auto    tool    = directory.filePath("yt-dlp");
		QVERIFY(QFile::copy(QString::fromUtf8(FIM_FIXTURES) + "/../cpp/youtube_fixture.py", tool));
		QVERIFY(QFile::setPermissions(tool, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
		QVERIFY(write_picture_tool(directory.path(), "curl", Qt::darkCyan));
		qputenv("PATH", directory.path().toUtf8() + ":" + oldPath);
		auto one = fim::resolve_youtube_source("https://www.youtube.com/@first");
		auto two = fim::resolve_youtube_source("https://www.youtube.com/@second");
		one.Entries.resize(2);
		two.Entries.resize(2);
		std::string firstId, secondId;
		{
			fim::host       host(data);
			fim::qt::window window(host);
			window.show();
			QTRY_VERIFY(host.imports().Ready);
			qputenv("FIM_FIXTURE_HOLD", "yes");
			QVERIFY(host.import_collection(one, { }, "en", false, true));
			QVERIFY(host.import_collection(two, { }, "en", false, true));
			host.import_files({ std::string(FIM_FIXTURES) + "/simple.vtt" });
			const auto& jobs = host.imports().Jobs;
			QCOMPARE(jobs.size(), 3U);
			firstId  = jobs.front().Id;
			secondId = jobs[1].Id;
			QTRY_VERIFY(!jobs[0].Current.ActiveCaption.empty());
			QCOMPARE(jobs[1].State, fim::import_state::queued);
			QVERIFY(window.findChild<QAction*>("youtubeImportAction")->isEnabled());
			auto* show = window.findChild<QPushButton*>("showImports");
			QVERIFY(show->text().contains("2 queued"));
			show->click();
			QPointer<QDialog> dialog = window.findChild<QDialog*>("importsWindow");
			QVERIFY(dialog && !dialog->isModal());
			auto* list = dialog->findChild<QListView*>("importQueue");
			QCOMPARE(list->model()->rowCount(), 3);
			list->setFocus();
			QTest::keyClick(list, Qt::Key_Down);
			dialog->findChild<QPushButton*>("pauseImport")->click();
			QCOMPARE(jobs[1].State, fim::import_state::paused);
			QCOMPARE(jobs[0].State, fim::import_state::running);
			dialog->close();
			QTRY_VERIFY(dialog.isNull());
			QVERIFY(!jobs[0].Current.ActiveCaption.empty());
			QSignalSpy sources(&host, &fim::host::source_changed);
			host.resolve_youtube("https://www.youtube.com/@another");
			QTRY_COMPARE(sources.count(), 2);
			QCOMPARE(jobs[0].Current.Page.Source, one.Source);
			qunsetenv("FIM_FIXTURE_HOLD");
			host.pause_import(firstId);
			QTRY_COMPARE(jobs.front().State, fim::import_state::paused);
			QTRY_COMPARE(jobs.back().State, fim::import_state::complete);
		}
		{
			fim::host host(data);
			QTRY_VERIFY(host.imports().Ready);
			const auto& jobs = host.imports().Jobs;
			QCOMPARE(jobs.size(), 3U);
			QCOMPARE(jobs[0].State, fim::import_state::paused);
			QCOMPARE(jobs[1].State, fim::import_state::paused);
			const auto oldBatch = jobs.front().Current.Id;
			QVERIFY(!oldBatch.empty());
			qputenv("FIM_FIXTURE_429", "yes");
			host.resume_import(firstId);
			host.resume_import(secondId);
			host.resume_import(secondId);
			QTRY_VERIFY(host.imports().CaptionRetryAt);
			QCOMPARE(jobs.size(), 3U);
			QTRY_COMPARE(jobs[1].State, fim::import_state::queued);
			QCOMPARE(jobs[1].Request.Retry.Attempts, 1);
			QVERIFY(jobs[1].Request.CaptionsOnly);
			QCOMPARE(jobs[1].Current.Id, oldBatch);
			QCOMPARE(jobs[1].issues().size(), 1U);
			QCOMPARE(jobs[2].State, fim::import_state::queued);
			host.import_files({ std::string(FIM_FIXTURES) + "/simple.vtt" });
			QTRY_COMPARE(jobs.back().State, fim::import_state::complete);
			QCOMPARE(jobs[2].State, fim::import_state::queued);
			qunsetenv("FIM_FIXTURE_429");
			host.continue_youtube_queue();
			QTRY_COMPARE(jobs[2].State, fim::import_state::complete);
			QCOMPARE(jobs[1].State, fim::import_state::complete);
			QCOMPARE(jobs[1].Id, firstId);
			QCOMPARE(jobs[1].Current.Id, oldBatch);
			QVERIFY(jobs[1].issues().empty());
			QCOMPARE(jobs[1].Current.Items.front().State, std::string("imported"));
			QCOMPARE(jobs[2].Current.Items.front().State, std::string("skipped"));
			host.dismiss_import(firstId);
			QCOMPARE(jobs.size(), 3U);
		}
		fim::host host(data);
		QTRY_VERIFY(host.imports().Ready);
		QCOMPARE(host.imports().Jobs.size(), 3U);
		QVERIFY(host.imports().Warning.empty());
	}
	void shelves_keep_subjects_apart()
	{
		QTemporaryDir directory;
		const auto    data    = directory.filePath("data").toStdString();
		const auto    oldPath = qgetenv("PATH");
		const auto    restore = qScopeGuard([&] {qputenv("PATH",oldPath);qunsetenv("FIM_FIXTURE_HOLD"); });
		const auto    tool    = directory.filePath("yt-dlp");
		QVERIFY(QFile::copy(QString::fromUtf8(FIM_FIXTURES) + "/../cpp/youtube_fixture.py", tool));
		QVERIFY(QFile::setPermissions(tool, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
		qputenv("PATH", directory.path().toUtf8() + ":" + oldPath);
		const auto  file     = fim::shelves_path(data);
		const auto  simple   = std::string(FIM_FIXTURES) + "/simple.vtt";
		const auto  other    = std::string(FIM_FIXTURES) + "/scrolling.vtt";
		auto        playlist = fim::resolve_youtube_source("https://www.youtube.com/playlist?list=PLfixture");
		const auto  first    = playlist.Entries[0].Source.Url;
		const auto  second   = playlist.Entries[1].Source.Url;
		const auto  id       = [](const fim::host& aHost, const char* aName) { return fim::shelf_named(aHost.shelves().Shelves, aName).Id; };
		std::string queued;
		{
			fim::host host(data);
			QTRY_VERIFY(host.shelves().Ready && host.imports().Ready);
			QCOMPARE(host.shelves().Shelves.size(), 1U);
			QCOMPARE(host.shelves().Current, fim::library_shelf);
			host.import_files({ simple });
			QTRY_COMPARE(host.imports().Jobs.front().State, fim::import_state::complete);
			// With one shelf an import neither mentions shelves nor makes a file.
			QVERIFY(!QString::fromStdString(host.imports().Jobs.front().Message).contains("Library"));
			QVERIFY(!std::filesystem::exists(file));
			QVERIFY(!host.save_shelf({ 0, "  ", "", false, 0 }).empty());
			QVERIFY(host.save_shelf({ 0, "Golf", "", false, 0 }).empty());
			QTRY_COMPARE(host.shelves().Shelves.size(), 2U);
			QVERIFY(host.save_shelf({ 0, "Chess", "de", true, 0 }).empty());
			QTRY_COMPARE(host.shelves().Shelves.size(), 3U);
			const auto golf  = id(host, "golf");
			const auto chess = id(host, "chess");
			QCOMPARE(host.shelves().Current, chess);
			QTRY_COMPARE(fim::find_shelf(host.shelves().Shelves, fim::library_shelf)->Items, 1);

			// A recording on Golf before the playlist is imported for Chess.
			host.choose_shelf(golf);
			host.move_recordings({ first + "#captions=en" }, golf);
			QTRY_COMPARE(fim::shelf_store(file).placements().size(), 1U);
			// Queued on Chess, then the app moves on to Golf and closes before the import starts.
			host.choose_shelf(chess);
			qputenv("FIM_FIXTURE_HOLD", "yes");
			QVERIFY(host.import_collection(playlist, { first, second }, "en"));
			queued = host.imports().Jobs.back().Id;
			host.pause_import(queued);
			host.choose_shelf(golf);
			QTRY_COMPARE(host.imports().Jobs.back().State, fim::import_state::paused);
		}
		qunsetenv("FIM_FIXTURE_HOLD");
		fim::host  host(data);
		QSignalSpy lists(&host, &fim::host::library_changed);
		QSignalSpy searches(&host, &fim::host::search_changed);
		QSignalSpy sources(&host, &fim::host::collections_changed);
		QTRY_VERIFY(host.shelves().Ready && host.imports().Ready);
		const auto golf  = id(host, "golf");
		const auto chess = id(host, "chess");
		QCOMPARE(host.shelves().Current, golf);
		const auto job = [&] { return *std::ranges::find(host.imports().Jobs, queued, &fim::import_job::Id); };
		QCOMPARE(job().Shelf, chess);
		host.resume_import(queued);
		QTRY_COMPARE(job().State, fim::import_state::complete);
		QVERIFY2(job().Message.ends_with(" 1 on Chess. 1 already on Golf stayed there."), job().Message.c_str());
		QTRY_COMPARE(fim::find_shelf(host.shelves().Shelves, chess)->Items, 1);
		QCOMPARE(fim::find_shelf(host.shelves().Shelves, golf)->Items, 1);
		QTRY_COMPARE(fim::shelf_store(file).remembered(playlist.Source.Url), chess);

		// The list, a search and the sources follow the shelf, and All shelves shows everything.
		const auto listed = [&] { return lists.isEmpty() ? std::int64_t{ -1 } : lists.last().front().value<fim::library_projection>().Total; };
		const auto found  = [&] { return searches.isEmpty() ? std::size_t{ 99 } : searches.last().front().value<fim::search_projection>().Hits.size(); };
		// The playlist, its channel and each video are sources. Golf has one of the two videos.
		const auto origins = [&] { return sources.isEmpty() ? std::size_t{ 99 } : sources.last().front().value<fim::collections_projection>().Collections.size(); };
		QTRY_COMPARE(listed(), 1);
		QTRY_COMPARE(origins(), 3U);
		host.search("rollback");
		QTRY_COMPARE(found(), 1U);
		host.choose_shelf(fim::library_shelf);
		QTRY_COMPARE(origins(), 0U);
		host.choose_shelf(fim::all_shelves);
		QTRY_COMPARE(listed(), 3);
		QTRY_COMPARE(found(), 3U);
		QTRY_COMPARE(origins(), 4U);
		host.choose_shelf(fim::library_shelf);
		QTRY_COMPARE(found(), 1U);
		QTRY_COMPARE(origins(), 0U);
		QTRY_COMPARE(listed(), 1);

		// Everything from a source moves together, and importing it again proposes the new shelf.
		host.move_source(playlist.Source.Url, golf);
		QTRY_COMPARE(fim::find_shelf(host.shelves().Shelves, golf)->Items, 2);
		QCOMPARE(fim::shelf_store(file).remembered(playlist.Source.Url), golf);
		QCOMPARE(host.shelves().Current, fim::library_shelf);
		{
			fim::qt::you_tube_dialog dialog(host, "en");
			dialog.show();
			auto* shelf = dialog.findChild<QComboBox*>("youtubeShelf");
			QCOMPARE(shelf->currentText(), QString("Library"));
			dialog.findChild<QLineEdit*>("youtubeUrl")->setText(QString::fromStdString(playlist.Source.Url));
			dialog.findChild<QPushButton*>("youtubeDiscover")->click();
			QTRY_COMPARE(shelf->currentText(), QString("Golf"));
		}

		// Files imported while every shelf shows go to Library; deleting a shelf returns its recordings there.
		host.choose_shelf(fim::all_shelves);
		host.import_files({ other });
		QCOMPARE(host.imports().Jobs.back().Shelf, fim::library_shelf);
		QTRY_COMPARE(host.imports().Jobs.back().State, fim::import_state::complete);
		host.choose_shelf(golf);
		host.delete_shelf(golf);
		QTRY_COMPARE(host.shelves().Shelves.size(), 2U);
		QCOMPARE(host.shelves().Current, fim::library_shelf);
		QTRY_COMPARE(fim::find_shelf(host.shelves().Shelves, fim::library_shelf)->Items, 4);
		QTRY_COMPARE(listed(), 4);
	}
	void shelves_by_keyboard()
	{
		QTemporaryDir directory;
		{
			fim::library library(directory.filePath("library.sqlite3").toStdString());
			library.import_track({ "/rook.vtt", "Rook endings", "" }, { { { 0, 0, 1000, "keep the tempo and the rook" } }, { } });
			library.import_track({ "/pawn.vtt", "Pawn endings", "" }, { { { 0, 0, 1000, "lose a tempo here" } }, { } });
			library.import_track({ "/swing.vtt", "Swing", "" }, { { { 0, 0, 1000, "the swing has a tempo" } }, { } });
		}
		fim::host       host(directory.path().toStdString());
		fim::qt::window window(host);
		window.resize(1240, 800);
		window.show();
		window.activateWindow();
		QTRY_VERIFY(host.settings().Ready && host.shelves().Ready);
		auto* heading    = window.findChild<QPushButton*>("shelfMenu");
		auto* library    = window.findChild<QListView*>("library");
		auto* query      = window.findChild<QLineEdit*>("search");
		auto* results    = window.findChild<QListView*>("results");
		auto* empty      = window.findChild<QLabel*>("emptyTitle");
		auto* everywhere = window.findChild<QPushButton*>("widenAllShelves");
		auto* scoped     = window.findChild<QPushButton*>("allMedia");
		QVERIFY(heading && library && query && results && empty && everywhere && scoped);
		QTRY_COMPARE(library->model()->rowCount(), 3);
		QTRY_COMPARE(heading->accessibleName(), QString("Shelf: Library, 3 transcripts"));
		// Runs once the named dialog is up, since showing it does not return until it closes.
		const auto inDialog = [&window](const char* aName, auto aAct) {
			auto* poll = new QTimer(&window);
			connect(poll, &QTimer::timeout, &window, [&window, poll, aName, aAct] {
				if (auto* dialog = window.findChild<QDialog*>(aName); dialog && dialog->isActiveWindow()) {
					poll->deleteLater();
					poll->stop();
					aAct(*dialog);
				}
			});
			poll->start(10);
		};
		// The offscreen platform leaves no window active once a dialog closes; a desktop returns to this one.
		const auto press = [&window](Qt::Key aKey, Qt::KeyboardModifiers aModifiers) {
			window.activateWindow();
			QTRY_VERIFY(window.isActiveWindow());
			QTest::keyClick(&window, aKey, aModifiers);
			QTest::keyRelease(&window, Qt::Key_Control); // Letting go of the modifier is an event of its own.
		};
		const auto openMenu = [&] {
			heading->setFocus();
			QTest::keyClick(heading, Qt::Key_Space);
			return qobject_cast<QMenu*>(QApplication::activePopupWidget());
		};
		// Arrow keys reach every command. macOS has no menu mnemonics.
		const auto walkTo = [](QMenu* aMenu, const char* aName) {
			for (int step = 0; step < 20; ++step) {
				QTest::keyClick(aMenu, Qt::Key_Down);
				const auto* action = aMenu->activeAction();
				if (action && (action->objectName() == aName || (action->menu() && action->menu()->objectName() == aName))) {
					return true;
				}
			}
			return false;
		};

		// Pick two recordings, open Move to and make a shelf for them, all from the keyboard.
		library->setFocus();
		library->setCurrentIndex(library->model()->index(0, 0));
		QTest::keyClick(library, Qt::Key_Down, Qt::ShiftModifier);
		QCOMPARE(library->selectionModel()->selectedRows().size(), 2);
		auto* menu = openMenu();
		QVERIFY(menu);
		bool made{ };
		inDialog("shelfEditor", [&made](QDialog& aDialog) {
			auto* name = aDialog.findChild<QLineEdit*>("shelfName");
			QVERIFY(name && name->hasFocus());
			QCOMPARE(name->accessibleName(), QString("Shelf name"));
			QVERIFY(!aDialog.findChild<QLineEdit*>("shelfLanguage")->accessibleName().isEmpty());
			QTest::keyClicks(name, "Chess");
			QTest::keyClick(name, Qt::Key_Return);
			made = !aDialog.isVisible();
		});
		QVERIFY(walkTo(menu, "moveToShelf"));
		QTest::keyClick(menu, Qt::Key_Right);
		QTRY_VERIFY(QApplication::activePopupWidget() != menu);
		auto* targets = qobject_cast<QMenu*>(QApplication::activePopupWidget());
		QVERIFY(targets);
		QVERIFY(targets->title().contains("2 recordings"));
		QTest::keyClick(targets, Qt::Key_Return);
		QVERIFY(made);
		QTRY_COMPARE(heading->accessibleName(), QString("Shelf: Chess, 2 transcripts"));
		QTRY_COMPARE(library->model()->rowCount(), 2);

		// One word on both shelves: each shows its own, All shelves shows both, and the word stays typed.
		query->setText("tempo");
		QTest::keyClick(query, Qt::Key_Return);
		QTRY_COMPARE(results->model()->rowCount(), 2);
		press(Qt::Key_1, Qt::ControlModifier);
		QTRY_COMPARE(results->model()->rowCount(), 1);
		QCOMPARE(heading->accessibleName(), QString("Shelf: Library, 1 transcript"));
		QTRY_COMPARE(library->model()->rowCount(), 1);
		press(Qt::Key_0, Qt::ControlModifier);
		QTRY_COMPARE(results->model()->rowCount(), 3);
		QCOMPARE(heading->accessibleName(), QString("Shelf: All shelves, 3 transcripts"));
		QCOMPARE(query->text(), QString("tempo"));

		// Changing shelf drops a narrower scope.
		QTRY_COMPARE(library->model()->rowCount(), 3);
		library->setCurrentIndex(library->model()->index(2, 0));
		QTRY_COMPARE(results->model()->rowCount(), 1);
		QVERIFY(scoped->isVisible());
		press(Qt::Key_2, Qt::ControlModifier);
		QVERIFY(!scoped->isVisible());
		QTRY_COMPARE(results->model()->rowCount(), 2);

		// A search that finds nothing here says where it looked and offers the other shelves.
		query->setText("swing");
		QTest::keyClick(query, Qt::Key_Return);
		QTRY_COMPARE(empty->text(), QString("No matches for “swing” on Chess"));
		QVERIFY(everywhere->isVisible());
		everywhere->setFocus();
		QTest::keyClick(everywhere, Qt::Key_Space);
		QTRY_COMPARE(results->model()->rowCount(), 1);
		QCOMPARE(host.shelves().Current, fim::all_shelves);

		// A new shelf with habits. A name in use is refused in place.
		query->clear();
		bool refused{ };
		inDialog("shelfEditor", [&refused](QDialog& aDialog) {
			auto* name    = aDialog.findChild<QLineEdit*>("shelfName");
			auto* problem = aDialog.findChild<QLabel*>("shelfProblem");
			QTest::keyClicks(name, "chess");
			QTest::keyClick(name, Qt::Key_Return);
			refused = aDialog.isVisible() && problem->isVisible() && problem->text().contains("already");
			name->selectAll();
			QTest::keyClicks(name, "Golf");
			QTest::keyClicks(aDialog.findChild<QLineEdit*>("shelfLanguage"), "de");
			QTest::keyClick(aDialog.findChild<QCheckBox*>("shelfChess"), Qt::Key_Space);
			QTest::keyClick(name, Qt::Key_Return);
		});
		press(Qt::Key_N, Qt::ControlModifier | Qt::ShiftModifier);
		QVERIFY(refused);
		QTRY_COMPARE(heading->accessibleName(), QString("Shelf: Golf, 0 transcripts"));
		QTRY_COMPARE(empty->text(), QString("Nothing on Golf yet"));

		// Importing here starts from the shelf's habits. Another shelf brings its own, but not over what was typed.
		bool offered{ };
		inDialog("youtubeImport", [&offered](QDialog& aDialog) {
			auto*      shelf    = aDialog.findChild<QComboBox*>("youtubeShelf");
			auto*      language = aDialog.findChild<QLineEdit*>("captionLanguage");
			auto*      chess    = aDialog.findChild<QCheckBox*>("youtubeChess");
			const auto done     = qScopeGuard([&aDialog] { aDialog.reject(); });
			QVERIFY(shelf && shelf->isVisible() && !shelf->accessibleName().isEmpty());
			QCOMPARE(shelf->currentText(), QString("Golf"));
			QCOMPARE(language->text(), QString("de"));
			QVERIFY(chess->isChecked());
			shelf->setCurrentText("Chess");
			QCOMPARE(language->text(), QString("en"));
			QVERIFY(!chess->isChecked());
			language->selectAll();
			QTest::keyClicks(language, "fr");
			shelf->setCurrentText("Golf");
			QCOMPARE(language->text(), QString("fr"));
			offered = true;
		});
		window.findChild<QAction*>("youtubeImportAction")->trigger();
		QVERIFY(offered);

		// Rename from the menu.
		menu = openMenu();
		inDialog("shelfEditor", [](QDialog& aDialog) {
			auto* name = aDialog.findChild<QLineEdit*>("shelfName");
			QCOMPARE(name->text(), QString("Golf"));
			QVERIFY(aDialog.findChild<QCheckBox*>("shelfChess")->isChecked());
			QTest::keyClicks(name, "Golf & swing");
			QTest::keyClick(name, Qt::Key_Return);
		});
		QVERIFY(walkTo(menu, "shelfSettingsAction"));
		QTest::keyClick(menu, Qt::Key_Return);
		QTRY_COMPARE(heading->accessibleName(), QString("Shelf: Golf & swing, 0 transcripts"));
		QVERIFY(heading->text().contains("&&"));

		// Deleting asks first, and Return does not delete. The recordings return to Library.
		press(Qt::Key_2, Qt::ControlModifier);
		QTRY_COMPARE(heading->accessibleName(), QString("Shelf: Chess, 2 transcripts"));
		menu = openMenu();
		inDialog("deleteShelf", [](QDialog& aDialog) { QTest::keyClick(&aDialog, Qt::Key_Return); });
		QVERIFY(walkTo(menu, "deleteShelfAction"));
		QTest::keyClick(menu, Qt::Key_Return);
		QTest::qWait(50);
		QCOMPARE(host.shelves().Shelves.size(), 3U);
		menu = openMenu();
		inDialog("deleteShelf", [](QDialog& aDialog) {
			for (auto* button : aDialog.findChildren<QPushButton*>()) {
				if (button->text() == "Delete shelf") {
					button->setFocus();
					QTest::keyClick(button, Qt::Key_Space);
					return;
				}
			}
			QFAIL("No delete button");
		});
		QVERIFY(walkTo(menu, "deleteShelfAction"));
		QTest::keyClick(menu, Qt::Key_Return);
		QTRY_COMPARE(host.shelves().Shelves.size(), 2U);
		QTRY_COMPARE(heading->accessibleName(), QString("Shelf: Library, 3 transcripts"));
		QTRY_COMPARE(library->model()->rowCount(), 3);
		QVERIFY(!window.findChild<QAction*>("deleteShelfAction")->isEnabled());
	}
	void reading_shelves_creates_nothing()
	{
		QTemporaryDir directory;
		fim::host     host(directory.path().toStdString());
		QTRY_VERIFY(host.shelves().Ready && host.imports().Ready);
		QCOMPARE(host.shelves().Shelves.front().Items, 0);
		QVERIFY(QDir(directory.path()).entryList({ "*.sqlite*" }, QDir::Files).isEmpty());
	}
	void damaged_shelves_hide_nothing()
	{
		QTemporaryDir directory;
		{
			fim::library library(directory.filePath("library.sqlite3").toStdString());
			library.import_track({ "one", "One", "" }, { { { 0, 0, 1000, "rollback" } }, { } });
		}
		const QByteArray damaged(4096, 'x');
		QFile            file(directory.filePath("shelves.sqlite"));
		QVERIFY(file.open(QIODevice::WriteOnly));
		QCOMPARE(file.write(damaged), damaged.size());
		file.close();
		fim::host  host(directory.path().toStdString());
		QSignalSpy lists(&host, &fim::host::library_changed);
		QTRY_VERIFY(host.shelves().Ready && host.imports().Ready);
		QVERIFY(!host.shelves().Error.empty());
		QCOMPARE(host.shelves().Current, fim::all_shelves);
		QVERIFY(!host.save_shelf({ 0, "Golf", "", false, 0 }).empty());
		host.load_library();
		QTRY_VERIFY(!lists.isEmpty() && lists.last().front().value<fim::library_projection>().Total == 1);
		// Importing goes on, and says what it could not do.
		host.import_files({ std::string(FIM_FIXTURES) + "/simple.vtt" });
		QTRY_COMPARE(host.imports().Jobs.back().State, fim::import_state::complete);
		QVERIFY(QString::fromStdString(host.imports().Jobs.back().Message).contains("not put on a shelf"));
		QTRY_COMPARE(lists.last().front().value<fim::library_projection>().Total, 2);
		QVERIFY(file.open(QIODevice::ReadOnly));
		QCOMPARE(file.readAll(), damaged);
	}
	void unattended_queue()
	{
		QTemporaryDir directory;
		const auto    data    = directory.filePath("data");
		const auto    oldPath = qgetenv("PATH");
		const auto    restore = qScopeGuard([&] {
			qputenv("PATH", oldPath);
			qunsetenv("FIM_FIXTURE_429");
			qunsetenv("FIM_FIXTURE_EVENTS");
			qunsetenv("FIM_FIXTURE_SLOW_VIDEO");
		});
		const auto    tool    = directory.filePath("yt-dlp");
		QVERIFY(QFile::copy(QString::fromUtf8(FIM_FIXTURES) + "/../cpp/youtube_fixture.py", tool));
		QVERIFY(QFile::setPermissions(tool, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
		qputenv("PATH", directory.path().toUtf8() + ":" + oldPath);
		auto       one    = fim::resolve_youtube_source("https://www.youtube.com/@first");
		auto       two    = fim::resolve_youtube_source("https://www.youtube.com/@second");
		const auto first  = one.Entries.front().Source.Url;
		const auto second = two.Entries[1].Source.Url;
		const auto events = directory.filePath("events");
		qputenv("FIM_FIXTURE_EVENTS", events.toUtf8());
		qputenv("FIM_FIXTURE_429", "yes");
		const auto calls = [&] {
			QFile log(events);
			return log.open(QIODevice::ReadOnly) ? log.readAll() : QByteArray{ };
		};
		std::string saved;
		{
			fim::host host(data.toStdString());
			QTRY_VERIFY(host.imports().Ready);
			QVERIFY(host.import_collection(one, { first }, "en"));
			QVERIFY(host.import_collection(two, { second }, "en", false, false, true));
			const auto& jobs = host.imports().Jobs;
			QTRY_VERIFY(jobs[1].Request.CaptionsOnly);
			QCOMPARE(jobs[1].State, fim::import_state::queued);
			QVERIFY(host.imports().CaptionRetryAt > QDateTime::currentMSecsSinceEpoch());
			QCOMPARE(jobs[0].Request.Retry.Attempts, 1);
			QCOMPARE(jobs[1].Request.Retry.Attempts, 0);
			QCOMPARE(jobs[1].Current.Items.front().State, std::string("pending"));
			QCOMPARE(jobs[1].Current.Items.front().ChessState, std::string("failed"));
			saved = jobs[1].Current.ChessBatch;
			QVERIFY(!saved.empty());
			QCOMPARE(calls(), QByteArray("caption\nvideo\n"));
			if (qEnvironmentVariableIsSet("FIM_CAPTURE_RECOVERY")) {
				fim::qt::window window(host);
				window.setAttribute(Qt::WA_DontShowOnScreen);
				window.show();
				window.findChild<QAction*>("showImportsAction")->trigger();
				auto* dialog = window.findChild<QDialog*>("importsWindow");
				QVERIFY(dialog);
				QTest::qWait(100);
				QVERIFY(dialog->grab().save(qEnvironmentVariable("FIM_CAPTURE_RECOVERY") + "-waiting.png"));
			}
		}
		// Move just the disposable history deadlines forward. No user action
		// should be necessary after relaunch, even while an entry is waiting.
		const auto due = [&](int aAttempts, int aDelay) {
			QFile file(data + "/imports.json");
			QVERIFY(file.open(QIODevice::ReadOnly));
			auto history = QJsonDocument::fromJson(file.readAll()).object();
			file.close();
			auto jobs = history.value("jobs").toArray();
			QCOMPARE(jobs.size(), 2);
			for (qsizetype i = 0; i < jobs.size(); ++i) {
				auto row = jobs.at(i).toObject();
				QVERIFY(row.value("auto_resume").toBool());
				QVERIFY(row.value("retry_at").toInteger() > 0);
				row.insert("retry_at", QDateTime::currentMSecsSinceEpoch() + aDelay);
				row.insert("rate_limits", aAttempts);
				jobs[i] = row;
			}
			history.insert("jobs", jobs);
			QVERIFY(file.open(QIODevice::WriteOnly));
			QVERIFY(file.write(QJsonDocument(history).toJson()) > 0);
		};
		due(1, 600);
		qunsetenv("FIM_FIXTURE_429");
		{
			fim::host host(data.toStdString());
			QTRY_VERIFY(host.imports().Ready);
			const auto& jobs = host.imports().Jobs;
			QCOMPARE(jobs.front().State, fim::import_state::queued);
			QTRY_COMPARE(jobs.front().State, fim::import_state::complete);
			QTRY_COMPARE(jobs.back().State, fim::import_state::attention);
			QCOMPARE(jobs.back().Current.ChessBatch, saved);
			QCOMPARE(jobs.back().Current.Items.front().State, std::string("imported"));
			QCOMPARE(jobs.back().Current.Items.front().ChessState, std::string("failed"));
			QVERIFY(!host.imports().CaptionRetryAt);
			QCOMPARE(calls(), QByteArray("caption\nvideo\ncaption\ncaption\n"));
		}
		// The caption writer can also wake during a long scan. An access
		// denial for the video stays visible after the caption succeeds.
		qputenv("FIM_FIXTURE_SLOW_VIDEO", "yes");
		std::stop_source    stop;
		fim::source_catalog catalog(directory.filePath("youtube-sources.sqlite").toStdString());
		fim::library        library(directory.filePath("library.sqlite3").toStdString());
		fim::media_request  request{ one, { first }, "en", false, false, true };
		request.Background = true;
		request.Retry.At   = QDateTime::currentMSecsSinceEpoch() + 500;
		const auto result  = fim::import_media(directory.path().toStdString(), catalog, library, request, stop.get_token(), [](const auto&, const auto&) { });
		QCOMPARE(result.Completed, 1);
		QCOMPARE(result.ChessFailed, 1);
		QVERIFY(!result.Limited);
		QVERIFY(calls().endsWith("video\ncaption\n"));

		// Replay complete earlier pages without clearing the final attempt's
		// retry counter. A prior permanent caption failure must not run again.
		qputenv("FIM_FIXTURE_429", "yes");
		one.HasMore          = true;
		auto prior           = fim::create_caption_batch(catalog, one, { first, second }, "en", false);
		prior.Items[0].State = "imported";
		prior.Items[1].State = "failed";
		prior.Items[1].Error = "HTTP Error 403. YouTube denied access.";
		catalog.save_batch(prior);
		auto later     = one;
		later.HasMore  = false;
		later.Offset   = 50;
		later.Snapshot = "second-page";
		later.Entries.resize(1);
		later.Entries.front().Source = fim::plan_youtube_source("https://youtu.be/secondpage0");
		auto               pending   = fim::create_caption_batch(catalog, later, { later.Entries.front().Source.Url }, "en", false);
		fim::media_request limited{ one, { }, "en", false, true };
		limited.Background     = true;
		limited.Retry.Attempts = fim::caption_retry::Maximum;
		limited.Checkpoints    = { { one.Source.Url, 0, prior.Id, { } }, { one.Source.Url, 50, pending.Id, { } } };
		fim::caption_retry finalRetry;
		const auto         before = calls();
		const auto         last   = fim::import_media(directory.path().toStdString(), catalog, library, limited, { }, [&](const auto& aPage, const auto&) { finalRetry = aPage.Retry; });
		QVERIFY(last.Limited && finalRetry.exhausted());
		QCOMPARE(calls(), before + "caption\n");
	}
	void recovered_imports()
	{
		QTemporaryDir directory;
		const auto    data = directory.path().toStdString();
		{
			fim::source_catalog catalog(data + "/youtube-sources.sqlite");
			fim::source_page    page;
			page.Source   = fim::plan_youtube_source("https://www.youtube.com/@endgameworkshop");
			page.Title    = "The Endgame Workshop";
			page.Snapshot = "frozen";
			std::vector<std::string> selected;
			QJsonArray               rows;
			for (int i = 0; i < 50; ++i) {
				fim::source_entry entry;
				entry.Source = fim::plan_youtube_source(QString("https://youtu.be/%1").arg(i, 11, 10, QChar('0')).toStdString());
				entry.Title  = QString("Lesson %1 · %2").arg(i + 1).arg(QStringList{ "Rook endings and the active king", "Finding a passed pawn", "Calculation in quiet positions", "Playing against an isolated pawn", "A practical guide to opposite-coloured bishops" }[i % 5]).toStdString();
				page.Entries.push_back(entry);
				selected.push_back(entry.Source.Url);
				const auto reason = i < 16 ? "budget_exceeded:sidecar" : i < 22 ? "budget_exceeded:wall"
					: i < 25                                                    ? "HTTP Error 403. YouTube denied access. Check availability and update yt-dlp."
					: i == 25                                                   ? "source_changed"
																				: "decoder_timeout";
				rows.append(QJsonObject{ { "id", QUuid::createUuid().toString(QUuid::WithoutBraces) }, { "remote", true }, { "state", i < 27 ? "failed" : "skipped" }, { "error_code", i >= 16 && i < 22 ? "analysis-time-limit" : "extracting-failed" }, { "error", i < 27 ? reason : "already_published" }, { "source", QString::fromStdString(entry.Source.Url) }, { "membership", QJsonObject{ { "kind", "channel" }, { "url", QString::fromStdString(page.Source.Url) }, { "snapshot", "frozen" } } } });
			}
			auto batch                = fim::create_caption_batch(catalog, page, selected, "en", false);
			batch.Items.front().State = "failed";
			batch.Items.front().Error = "HTTP Error 429. YouTube is rate limiting requests. Wait before resuming.";
			catalog.save_batch(batch);
			const auto id     = QUuid::createUuid().toString(QUuid::WithoutBraces);
			const auto folder = directory.filePath("chess-index-jobs/" + id);
			QVERIFY(QDir().mkpath(folder));
			QFile file(folder + "/batch.json");
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(QJsonDocument(QJsonObject{ { "schema", "findinmedia.chess-index-batch.v1" }, { "batch_id", id }, { "asr", "off" }, { "clip_ms", 604800000 }, { "workers", 2 }, { "continue_on_error", true }, { "videos", rows } }).toJson());
			file.close();
			auto mismatch          = batch;
			mismatch.Page.Snapshot = "different";
			QVERIFY(!fim::restore_chess_page(data, id.toStdString(), mismatch));
			// The old wall error is ambiguous. Only a marked cumulative limit
			// should recommend importing the video again.
			auto oldRows = rows;
			auto oldRow  = oldRows[16].toObject();
			oldRow.insert("error_code", "extracting-failed");
			oldRows[16] = oldRow;
			oldRow      = oldRows[17].toObject();
			oldRow.insert("error", "decoder_step_timeout");
			oldRows[17] = oldRow;
			QVERIFY(file.open(QIODevice::ReadOnly));
			const auto original = file.readAll();
			file.close();
			auto legacy = QJsonDocument::fromJson(original).object();
			legacy.insert("videos", oldRows);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(QJsonDocument(legacy).toJson());
			file.close();
			auto oldBatch = batch;
			QVERIFY(fim::restore_chess_page(data, id.toStdString(), oldBatch));
			QVERIFY(oldBatch.Items[16].ChessError.find("saved checkpoint") != std::string::npos);
			QVERIFY(oldBatch.Items[17].ChessError.find("30-second") != std::string::npos);
			QVERIFY(oldBatch.Items[18].ChessError == fim::chess_time_limit);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(original);
			file.close();
			// Replay a full completed checkpoint. Its result exceeds the small progress event limit.
			const auto finishedId  = QUuid::createUuid().toString(QUuid::WithoutBraces);
			const auto finishedDir = directory.filePath("chess-index-jobs/" + finishedId);
			QVERIFY(QDir().mkpath(finishedDir));
			for (qsizetype i = 0; i < rows.size(); ++i) {
				auto row = rows.at(i).toObject();
				row.insert("state", "done");
				row.insert("error", QJsonValue::Null);
				row.insert("title", QString::fromStdString(page.Entries[static_cast<std::size_t>(i)].Title));
				rows[i] = row;
			}
			QFile finished(finishedDir + "/batch.json");
			QVERIFY(finished.open(QIODevice::WriteOnly));
			finished.write(QJsonDocument(QJsonObject{ { "schema", "findinmedia.chess-index-batch.v1" }, { "batch_id", finishedId }, { "asr", "off" }, { "clip_ms", 604800000 }, { "workers", 2 }, { "continue_on_error", true }, { "videos", rows } }).toJson());
			finished.close();
			auto replay = std::async(std::launch::async, [&] {
				int indexed{ };
				fim::index_imported_media(data, page.Source.Url, &page, { }, [&](const auto& aUpdate) {
					if (aUpdate.State == "done" && aUpdate.BatchId == finishedId.toStdString()) {
						++indexed;
					} }, finishedId.toStdString());
				return indexed;
			});
			QCOMPARE(replay.get(), 50);
			QVERIFY(QDir(finishedDir).removeRecursively());
		}
		fim::host       host(data);
		fim::qt::window window(host);
		window.setAttribute(Qt::WA_DontShowOnScreen);
		window.show();
		QTRY_VERIFY(host.imports().Ready && host.settings().Ready);
		const auto& jobs = host.imports().Jobs;
		QCOMPARE(jobs.size(), 1U);
		QVERIFY(jobs.front().Limited && jobs.front().Request.Chess);
		QCOMPARE(jobs.front().issues().size(), 6U);
		QVERIFY(jobs.front().Message.find("23 ready, 27 failed") != std::string::npos);
		fim::qt::apply_theme(fim::qt::theme_mode::dark);
		auto* button = window.findChild<QPushButton*>("showImports");
		QVERIFY(button->text().contains("1 to review"));
		QVERIFY(window.findChild<QAction*>("showImportsAction")->shortcut() == QKeySequence("Ctrl+Shift+I"));
		window.findChild<QAction*>("showImportsAction")->trigger();
		auto* dialog = window.findChild<QDialog*>("importsWindow");
		QVERIFY(dialog);
		auto* issues = dialog->findChild<QTableView*>("importProblems");
		QCOMPARE(issues->model()->rowCount(), 6);
		QCOMPARE(issues->model()->index(0, 2).data().toString(), QString("50"));
		// Library and import history are read by independent workers.
		QTRY_VERIFY(window.findChild<QLabel*>("emptyTitle")->text().contains("429"));
		auto* advice = dialog->findChild<QLabel*>("importAdvice");
		QVERIFY(advice->text().contains("Wait"));
		issues->setCurrentIndex(issues->model()->index(1, 0));
		QVERIFY(advice->text().contains("4 GiB"));
		QVERIFY(dialog->findChild<QPushButton*>("compactChess")->isVisible());
		QCOMPARE(issues->model()->index(1, 2).data().toString(), QString("16"));
		QVERIFY(dialog->findChild<QPushButton*>("resumeCaptions")->isEnabled());
		QVERIFY(dialog->findChild<QPushButton*>("resumeImport")->isVisible());
		auto* affected = dialog->findChild<QPlainTextEdit*>("affectedVideos");
		QCOMPARE(affected->document()->blockCount(), 16);
		if (qEnvironmentVariableIsSet("FIM_CAPTURE_RECOVERY")) {
			const auto prefix = qEnvironmentVariable("FIM_CAPTURE_RECOVERY");
			QTest::qWait(100);
			QVERIFY(window.grab().save(prefix + "-library.png"));
			QVERIFY(dialog->grab().save(prefix + "-dark.png"));
			fim::qt::apply_theme(fim::qt::theme_mode::light);
			dialog->resize(760, 540);
			QTest::qWait(100);
			QVERIFY(dialog->grab().save(prefix + "-light.png"));
		}
		QCOMPARE(affected->horizontalScrollBar()->maximum(), 0);
		QCOMPARE(issues->horizontalScrollBar()->maximum(), 0);
		auto* settings = dialog->findChild<QPushButton*>("indexSettings");
		QVERIFY(settings && settings->isVisible());
		settings->click();
		auto* preferences = window.findChild<QDialog*>("settingsWindow");
		QVERIFY(preferences && preferences->isVisible());
		auto* limit = preferences->findChild<QSpinBox*>("chessIndexLimit");
		QVERIFY(limit && limit->isVisible() && limit->value() == 4);
		preferences->reject();
		const auto oldPath = qgetenv("PATH");
		const auto restore = qScopeGuard([&] {
			qputenv("PATH", oldPath);
			qunsetenv("FIM_FIXTURE_429");
		});
		const auto tool    = directory.filePath("yt-dlp");
		QVERIFY(QFile::copy(QString::fromUtf8(FIM_FIXTURES) + "/../cpp/youtube_fixture.py", tool));
		QVERIFY(QFile::setPermissions(tool, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
		qputenv("PATH", directory.path().toUtf8() + ":" + oldPath);
		qputenv("FIM_FIXTURE_429", "yes");
		const auto saved = jobs.front().Current.ChessBatch;
		QVERIFY(!saved.empty());
		dialog->findChild<QPushButton*>("resumeCaptions")->click();
		QCOMPARE(jobs.front().State, fim::import_state::running);
		QTRY_COMPARE(jobs.front().State, fim::import_state::queued);
		QCOMPARE(jobs.front().Current.ChessBatch, saved);
		QCOMPARE(jobs.front().issues().size(), 6U);
		QVERIFY(jobs.front().Message.find("23 ready, 27 failed") != std::string::npos);
		QVERIFY(host.imports().CaptionRetryAt);
		issues->setCurrentIndex(issues->model()->index(0, 0));
		QVERIFY(advice->text().contains("automatically"));
		QVERIFY(dialog->findChild<QLabel*>("queueWarning")->text().contains("Automatic retry"));
		if (qEnvironmentVariableIsSet("FIM_CAPTURE_RECOVERY")) {
			dialog->resize(970, 650);
			fim::qt::apply_theme(fim::qt::theme_mode::dark);
			QTest::qWait(100);
			QVERIFY(dialog->grab().save(qEnvironmentVariable("FIM_CAPTURE_RECOVERY") + "-retry.png"));
		}
		host.pause_import(jobs.front().Id);
		issues->setCurrentIndex(issues->model()->index(2, 0));
		auto* retry = dialog->findChild<QPushButton*>("retryTimeLimit");
		QVERIFY(retry && retry->isVisible() && retry->text().contains("6 videos"));
		retry->click();
		QCOMPARE(jobs.size(), 2U);
		QCOMPARE(jobs.back().State, fim::import_state::running);
		const auto& next = jobs.back().Request;
		QVERIFY(next.Chess && !next.All && !next.Refresh && next.Checkpoints.empty());
		QCOMPARE(next.Selected.size(), 6U);
		for (std::size_t i = 0; i < 6; ++i) {
			QCOMPARE(next.Selected[i], jobs.front().Current.Items[16 + i].Entry.Source.Url);
		}
	}
	void youtube_import_progress()
	{
		QTemporaryDir directory;
		fim::host     host(directory.path().toStdString());
		QTRY_VERIFY_WITH_TIMEOUT(host.settings().Ready, 5000);
		QTRY_VERIFY(host.imports().Ready);
		QAction                 files, youtube;
		fim::qt::imports_window dialog(host, &files, &youtube);
		fim::qt::apply_theme(fim::qt::theme_mode::dark);
		dialog.setAttribute(Qt::WA_DontShowOnScreen);
		dialog.show();
		fim::caption_batch batch;
		batch.Id             = "fixture";
		batch.CaptionsPaused = true;
		batch.Page.Source    = fim::plan_youtube_source("https://www.youtube.com/@endgameworkshop");
		batch.Page.Snapshot  = "page";
		const QStringList names{ "Finding the best move in a rook endgame", "Five mistakes in the opening", "A complete guide to the Caro-Kann Defence for Black", "How to defend a difficult position", "The knight on the rim", "Trade queens or keep attacking?", "Playing against the London System", "A practical guide to pawn structure", "Why the bishop pair matters", "Converting an extra pawn", "Recognizing tactical patterns", "Three ways to play the Italian Game", "Studying classic games", "What makes a good outpost?" };
		for (int i = 0; i < 50; ++i) {
			fim::batch_item item;
			item.Entry.Title  = (i < names.size() ? names[i] : QString("Lesson %1").arg(i + 1)).toStdString();
			item.Entry.Source = fim::plan_youtube_source(QString("https://youtu.be/%1").arg(i, 11, 10, QChar('0')).toStdString());
			item.ChessState   = "queued";
			batch.Page.Entries.push_back(item.Entry);
			batch.Items.push_back(item);
		}
		batch.Items[0].State         = "failed";
		batch.Items[0].Error         = "HTTP Error 429. Wait before resuming.";
		batch.Items[0].ChessState    = "failed";
		batch.Items[0].ChessError    = "FFmpeg produced too many diagnostics. Check the video and retry.";
		batch.Items[1].ChessState    = "done";
		batch.Items[1].ChessDetail   = "Indexed";
		batch.Items[2].ChessState    = "extracting";
		batch.Items[2].ChessDetail   = "Scanning 13:42 / 32:18";
		batch.Items[2].ChessProgress = 378;
		batch.Items[3].ChessState    = "acquiring";
		batch.Items[3].ChessDetail   = "Downloading · 18 MiB";
		fim::import_queue queue;
		queue.Ready = true;
		batch.Retry.throttle(QDateTime::currentMSecsSinceEpoch());
		queue.CaptionRetryAt = batch.Retry.At;
		fim::import_job job;
		job.Id               = "one";
		job.Title            = "The Endgame Workshop";
		job.Request.Page     = batch.Page;
		job.Request.Language = "en";
		job.Request.All      = true;
		job.Request.Chess    = true;
		job.State            = fim::import_state::running;
		job.update(batch);
		queue.Jobs.push_back(job);
		fim::import_job other;
		other.Id    = "two";
		other.Title = "Opening Ideas for Club Players";
		queue.Jobs.push_back(other);
		other.Id    = "three";
		other.Title = "Tactics in Practice";
		queue.Jobs.push_back(other);
		dialog.present(queue);
		auto* counts = dialog.findChild<QLabel*>("youtubeCounts");
		QVERIFY(counts->text().contains("2 of 50 finished"));
		QVERIFY(counts->text().contains("46 queued"));
		QVERIFY(counts->text().contains("2 active"));
		auto* progress = dialog.findChild<QProgressBar*>("youtubeProgress");
		QVERIFY(progress->isVisible());
		QCOMPARE(progress->value(), 2378);
		QVERIFY(dialog.findChild<QLabel*>("queueWarning")->text().contains("429"));
		QVERIFY(dialog.findChild<QLabel*>("queueWarning")->text().contains("Automatic retry"));
		QVERIFY(dialog.findChild<QLabel*>("importSummary")->text().contains("Indexing chess"));
		auto* videos = dialog.findChild<QTableView*>("importVideos");
		QCOMPARE(videos->model()->index(0, 1).data().toString(), QString("Rate limited"));
		QCOMPARE(videos->model()->index(8, 1).data().toString(), QString("Waiting"));
		QVERIFY(videos->model()->index(2, 2).data().toString().contains("37%"));
		auto* issues = dialog.findChild<QTableView*>("importProblems");
		QCOMPARE(issues->model()->rowCount(), 2);
		if (qEnvironmentVariableIsSet("FIM_CAPTURE_PROGRESS")) {
			QTest::qWait(100);
			QVERIFY(dialog.grab().save(qEnvironmentVariable("FIM_CAPTURE_PROGRESS")));
		}
		QPersistentModelIndex index  = videos->model()->index(2, 2);
		batch.Items[2].ChessProgress = 530;
		queue.Jobs.front().update(batch);
		dialog.present(queue);
		QVERIFY(index.isValid() && index.data().toString().contains("53%"));
		QCOMPARE(progress->value(), 2530);
		queue.Jobs.front().State = fim::import_state::attention;
		dialog.present(queue);
		QVERIFY(!progress->isVisible());
		QVERIFY(issues->isVisible());
		issues->setCurrentIndex(issues->model()->index(1, 0));
		QVERIFY(dialog.findChild<QLabel*>("importAdvice")->text().contains("FFmpeg"));
		QVERIFY(dialog.findChild<QPlainTextEdit*>("affectedVideos")->toPlainText().contains("rook endgame"));
	}
	void youtube_collection_dialog()
	{
		QTemporaryDir directory;
		const auto    oldPath = qgetenv("PATH");
		const auto    tool    = directory.path() + "/yt-dlp";
		QVERIFY(QFile::copy(QString::fromUtf8(FIM_FIXTURES) + "/../cpp/youtube_fixture.py", tool));
		QVERIFY(QFile::setPermissions(tool, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
		// A stand-in for curl, so the imported video's thumbnail never comes from the network.
		QVERIFY(write_picture_tool(directory.path(), "curl", Qt::darkCyan));
		qputenv("PATH", directory.path().toUtf8() + ":" + oldPath);
		fim::host       host((directory.path() + "/data").toStdString());
		fim::qt::window window(host);
		window.show();
		QTRY_VERIFY_WITH_TIMEOUT(host.settings().Ready, 5000);
		bool done{ };
		QTimer::singleShot(0, &window, [&] {
			auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
			QVERIFY(dialog);
			auto* url      = dialog->findChild<QLineEdit*>("youtubeUrl");
			auto* discover = dialog->findChild<QPushButton*>("youtubeDiscover");
			auto* entries  = dialog->findChild<QTreeWidget*>("youtubeEntries");
			QVERIFY(url && discover && entries);
			auto* all   = dialog->findChild<QCheckBox*>("youtubeAll");
			auto* chess = dialog->findChild<QCheckBox*>("youtubeChess");
			QVERIFY(all && chess && !chess->isChecked());
			QVERIFY(window.findChild<QPushButton*>("libraryChess"));
			url->setText("https://www.youtube.com/@fixture");
			discover->click();
			QTRY_COMPARE_WITH_TIMEOUT(entries->topLevelItemCount(), 3, 5000);
			QVERIFY(all->isVisible());
			all->click();
			chess->click();
			QVERIFY(dialog->findChild<QCheckBox*>("youtubeIncludeTabs")->isVisible());
			auto* action = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
			QCOMPARE(action->text(), QString("Import channel"));
			if (qEnvironmentVariableIsSet("FIM_CAPTURE_IMPORT")) {
				QTest::qWait(100);
				QVERIFY(dialog->grab().save(qEnvironmentVariable("FIM_CAPTURE_IMPORT")));
			}
			chess->click();
			all->click();
			auto* page = dialog->findChild<QCheckBox*>("youtubeSelectPage");
			QVERIFY(page && page->isEnabled());
			page->click();
			entries->topLevelItem(0)->setCheckState(0, Qt::Checked);
			action->click();
			QVERIFY(!dialog->isVisible());
			QCOMPARE(host.imports().Jobs.size(), 1U);
			QVERIFY(window.findChild<QPushButton*>("libraryYouTube")->isEnabled());
			QVERIFY(window.findChild<QPushButton*>("importFiles")->isEnabled());
		});
		window.findChild<QAction*>("youtubeImportAction")->trigger();
		QTimer::singleShot(0, &window, [&] {
			auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
			QVERIFY(dialog);
			auto* url      = dialog->findChild<QLineEdit*>("youtubeUrl");
			auto* discover = dialog->findChild<QPushButton*>("youtubeDiscover");
			auto* entries  = dialog->findChild<QTreeWidget*>("youtubeEntries");
			url->setText("https://www.youtube.com/playlist?list=PLoverlap");
			discover->click();
			QTRY_COMPARE_WITH_TIMEOUT(entries->topLevelItemCount(), 1, 5000);
			QVERIFY(QAccessible::queryAccessibleInterface(entries));
			auto* buttons = dialog->findChild<QDialogButtonBox*>();
			buttons->button(QDialogButtonBox::Ok)->click();
			QVERIFY(!dialog->isVisible());
			done = true;
		});
		window.findChild<QAction*>("youtubeImportAction")->trigger();
		QVERIFY(done);
		QCOMPARE(host.imports().Jobs.size(), 2U);
		QTRY_VERIFY_WITH_TIMEOUT(host.imports().Jobs.back().State == fim::import_state::complete, 8000);
		QCOMPARE(host.imports().Jobs.front().Current.Items.size(), 1U);
		QCOMPARE(host.imports().Jobs.front().Current.Items.front().State, std::string("imported"));
		QCOMPARE(host.imports().Jobs.back().Current.Items.front().State, std::string("skipped"));
		auto* scopes = window.findChild<QComboBox*>("sourceScopes");
		QVERIFY(scopes);
		QTRY_VERIFY_WITH_TIMEOUT(scopes->count() > 1, 5000);
		const auto index = scopes->findData(QString("https://www.youtube.com/playlist?list=PLoverlap"));
		QVERIFY(index > 0);
		scopes->setCurrentIndex(index);
		auto* query = window.findChild<QLineEdit*>("search");
		query->setText("rollback");
		QTest::keyClick(query, Qt::Key_Return);
		QTRY_COMPARE_WITH_TIMEOUT(window.findChild<QListView*>("results")->model()->rowCount(), 1,
								  5000);
		// The thumbnail is fetched once through the stand-in and kept in the library folder.
		QTRY_COMPARE_WITH_TIMEOUT(
			QDir(directory.path() + "/data/thumbnails").entryList({ "*.jpg" }, QDir::Files).size(), 1, 5000);
		qputenv("PATH", oldPath);
	}
	void media_pictures()
	{
		QTemporaryDir directory;
		QVERIFY(directory.isValid());
		QVERIFY(write_picture_tool(directory.path(), "reader", Qt::red));
		const auto reader = (directory.path() + "/reader").toStdString();
		const auto clip   = (directory.path() + "/clip.mp4").toStdString();
		{
			QFile file(QString::fromStdString(clip));
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("not really a video");
		}
		// Frames come from linked local files only.
		const auto frame = fim::capture_frame(clip, 1500, { }, reader);
		QVERIFY(QImage::fromData(QByteArray::fromStdString(frame), "JPG").width() == 32);
		QVERIFY(fim::capture_frame(clip + ".missing", 0, { }, reader).empty());
		QVERIFY(fim::capture_frame("https://www.youtube.com/watch?v=abcdefghijk", 0, { }, reader).empty());
		QVERIFY(fim::capture_frame("", 0, { }, reader).empty());
		std::stop_source stopped;
		stopped.request_stop();
		QVERIFY(fim::capture_frame(clip, 0, stopped.get_token(), reader).empty());
		// A tool that writes anything but a JPEG yields no picture.
		QFile junk(directory.path() + "/junk");
		QVERIFY(junk.open(QIODevice::WriteOnly));
		junk.write("#!/bin/sh\necho not a picture\n");
		junk.close();
		QVERIFY(junk.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
		QVERIFY(fim::capture_frame(clip, 0, { }, (directory.path() + "/junk").toStdString()).empty());

		// A YouTube thumbnail is fetched only when allowed, then kept and reused without a fetch.
		const auto cache = std::filesystem::path((directory.path() + "/thumbnails").toStdString());
		const auto video = std::string("https://youtu.be/abcdefghijk");
		QVERIFY(fim::youtube_thumbnail(video, cache, false, { }, reader).empty());
		QVERIFY(!QFile::exists(directory.path() + "/thumbnails/abcdefghijk.jpg"));
		QVERIFY(fim::youtube_thumbnail("https://example.test/watch?v=abcdefghijk", cache, true, { }, reader).empty());
		QVERIFY(fim::youtube_thumbnail(clip, cache, true, { }, reader).empty());
		const auto fetched = fim::youtube_thumbnail(video, cache, true, { }, reader);
		QVERIFY(!fetched.empty());
		QVERIFY(QFile::exists(directory.path() + "/thumbnails/abcdefghijk.jpg"));
		QCOMPARE(fim::youtube_thumbnail(video, cache, false, { }, (directory.path() + "/junk").toStdString()), fetched);
	}
	void media_presentation()
	{
		QTemporaryDir directory;
		QVERIFY(directory.isValid());
		const auto oldPath = qgetenv("PATH");
		// A stand-in for ffmpeg: every frame is one red picture.
		QVERIFY(write_picture_tool(directory.path(), "ffmpeg", Qt::red));
		qputenv("PATH", directory.path().toUtf8() + ":" + oldPath);
		const auto clip = directory.path() + "/talk.mp4";
		{
			QFile file(clip);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("not really a video");
		}
		const auto data = directory.path() + "/data";
		{
			fim::host       host(data.toStdString());
			fim::qt::window window(host);
			window.resize(1100, 720);
			window.show();
			QTRY_VERIFY_WITH_TIMEOUT(host.settings().Ready, 5000);
			// An empty library offers the ways in, and none of the paging or scope controls.
			auto* first = window.findChild<QPushButton*>("emptyImportFiles");
			QVERIFY(first);
			QTRY_VERIFY_WITH_TIMEOUT(first->isVisible(), 5000);
			QVERIFY(window.findChild<QPushButton*>("emptyImportYoutube")->isVisible());
			QVERIFY(!window.findChild<QComboBox*>("sourceScopes")->isVisible());
			QVERIFY(!window.findChild<QPushButton*>("allMedia")->isVisible());
			QVERIFY(!window.findChild<QWidget*>("momentPreview")->isVisible());
			QVERIFY(window.findChild<QLabel*>("contextHint")->isVisible());
		}
		{
			fim::library library((data + "/library.sqlite3").toStdString());
			library.import_track({ "linked", "Linked talk", clip.toStdString() },
								 { { { 0, 1000, 2000, "the release was rolled back" }, { 1, 9000, 9500, "then we shipped again" } }, { } });
			library.import_track({ "words", "Words only", "" }, { { { 0, 3000, 4000, "a release note" } }, { } });
		}
		fim::host                            host(data.toStdString());
		std::vector<fim::preview_projection> pictures;
		connect(&host, &fim::host::preview_changed, this,
				[&pictures](const fim::preview_projection& aPicture) { pictures.push_back(aPicture); });
		fim::qt::window window(host);
		window.resize(1100, 720);
		window.show();
		QTRY_VERIFY_WITH_TIMEOUT(host.settings().Ready, 5000);
		auto* library = window.findChild<QListView*>("library");
		auto* results = window.findChild<QListView*>("results");
		auto* preview = window.findChild<QWidget*>("momentPreview");
		auto* query   = window.findChild<QLineEdit*>("search");
		auto* scope   = window.findChild<QLabel*>("scope");
		auto* all     = window.findChild<QPushButton*>("allMedia");
		QVERIFY(library && results && preview && query && scope && all);
		QTRY_COMPARE_WITH_TIMEOUT(library->model()->rowCount(), 2, 5000);
		QVERIFY(!window.findChild<QPushButton*>("emptyImportFiles")->isVisible());
		// The library asks for the linked item's poster frame; captions alone ask for nothing.
		QTRY_VERIFY_WITH_TIMEOUT(!pictures.empty(), 5000);
		QCOMPARE(pictures.front().Uri, clip.toStdString());
		QVERIFY(!pictures.front().Image.empty());
		const auto red = [](const QImage& aImage, QPoint aAt) {
			const auto pixel = aImage.pixelColor(aAt);
			return pixel.red() > 200 && pixel.green() < 60 && pixel.blue() < 60;
		};
		int linkedRow = -1;
		for (int row = 0; row < library->model()->rowCount(); ++row) {
			if (library->model()->index(row, 0).data().toString().contains("Linked talk")) {
				linkedRow = row;
			}
		}
		QVERIFY(linkedRow >= 0);
		const auto linkedRect = library->visualRect(library->model()->index(linkedRow, 0));
		const auto wordsRect  = library->visualRect(library->model()->index(1 - linkedRow, 0));
		QTRY_VERIFY_WITH_TIMEOUT(
			red(library->viewport()->grab().toImage(), linkedRect.topLeft() + QPoint(20, linkedRect.height() / 2)), 5000);
		QVERIFY(!red(library->viewport()->grab().toImage(), wordsRect.topLeft() + QPoint(20, wordsRect.height() / 2)));

		// A result shows the frame of its own moment, and selecting it shows that moment large.
		query->setText("release");
		QTest::keyClick(query, Qt::Key_Return);
		QTRY_COMPARE_WITH_TIMEOUT(results->model()->rowCount(), 2, 5000);
		QVERIFY(!all->isVisible());
		int linkedHit = -1;
		for (int row = 0; row < results->model()->rowCount(); ++row) {
			if (results->model()->index(row, 0).data(Qt::AccessibleTextRole).toString().contains("Linked talk")) {
				linkedHit = row;
			}
		}
		QVERIFY(linkedHit >= 0);
		results->setCurrentIndex(results->model()->index(linkedHit, 0));
		QTRY_VERIFY_WITH_TIMEOUT(preview->isVisible(), 5000);
		QTRY_VERIFY_WITH_TIMEOUT(red(preview->grab().toImage(), QPoint(preview->width() / 2, 12)), 5000);
		QCOMPARE(preview->accessibleName(), QString("Play from 00:00:01"));
		const auto hitRect = results->visualRect(results->model()->index(linkedHit, 0));
		QTRY_VERIFY_WITH_TIMEOUT(red(results->viewport()->grab().toImage(), hitRect.topLeft() + QPoint(24, 24)), 5000);
		bool asked{ };
		for (const auto& picture : pictures) {
			asked = asked || (picture.Uri == clip.toStdString() && picture.Time == 1000);
		}
		QVERIFY(asked);
		// Captions with no linked media have no picture to show: the preview gives its room to the transcript.
		results->setCurrentIndex(results->model()->index(1 - linkedHit, 0));
		QTRY_VERIFY_WITH_TIMEOUT(!preview->isVisible(), 5000);
		QVERIFY(window.findChild<QTableView*>("transcript")->isVisible());

		// Narrowing to one item names the scope and offers the way back; leaving it removes the line.
		library->setCurrentIndex(library->model()->index(linkedRow, 0));
		QTRY_VERIFY_WITH_TIMEOUT(all->isVisible(), 5000);
		QCOMPARE(scope->text(), QString("In Linked talk"));
		QTRY_COMPARE_WITH_TIMEOUT(results->model()->rowCount(), 1, 5000);
		all->click();
		QVERIFY(!all->isVisible());
		QTRY_COMPARE_WITH_TIMEOUT(results->model()->rowCount(), 2, 5000);
		qputenv("PATH", oldPath);
	}
	void search_flow()
	{
		QTemporaryDir directory;
		{
			fim::library library((directory.path() + "/library.sqlite3").toStdString());
			fim::track   talk;
			for (int n = 0; n < 12; ++n) {
				talk.Cues.push_back({ n, n * 4000, n * 4000 + 3000, n % 3 ? "we keep the pieces active and look for a plan that works" : "the Bishop pair is strong here, so the bishop stays" });
			}
			library.import_track({ "talk", "Bishop talk", "https://www.youtube.com/watch?v=abcdefghijk" }, talk);
			library.import_track({ "notes", "Rook notes", "" }, { { { 0, 3000, 4000, "rook endings are drawn" } }, { } });
		}
		fim::host       host(directory.path().toStdString());
		fim::qt::window window(host);
		window.resize(1240, 800);
		window.show();
		window.activateWindow();
		QTRY_VERIFY_WITH_TIMEOUT(host.settings().Ready, 5000);
		auto* query      = window.findChild<QLineEdit*>("search");
		auto* mode       = window.findChild<QComboBox*>("searchMode");
		auto* results    = window.findChild<QListView*>("results");
		auto* library    = window.findChild<QListView*>("library");
		auto* transcript = window.findChild<QTableView*>("transcript");
		auto* play       = window.findChild<QPushButton*>("openAtTime");
		auto* empty      = window.findChild<QLabel*>("emptyTitle");
		auto* anyWord    = window.findChild<QPushButton*>("widenAnyWord");
		auto* everywhere = window.findChild<QPushButton*>("widenAllMedia");
		QVERIFY(query && mode && results && library && transcript && play && empty && anyWord && everywhere);
		QTRY_COMPARE_WITH_TIMEOUT(library->model()->rowCount(), 2, 5000);
		const auto run = [&](const QString& aText) {
			query->setText(aText);
			QTest::keyClick(query, Qt::Key_Return);
		};

		// A result row is tall enough for its picture: the last line above the next row is the list's own ground.
		run("bishop");
		QTRY_VERIFY_WITH_TIMEOUT(results->model()->rowCount() > 1, 5000);
		const auto second = results->visualRect(results->model()->index(1, 0));
		const auto grab   = results->viewport()->grab().toImage();
		const auto ratio  = grab.devicePixelRatio();
		const auto pixel  = [&](int aX, int aY) { return grab.pixelColor(static_cast<int>(aX * ratio), static_cast<int>(aY * ratio)); };
		QCOMPARE(pixel(second.left() + 60, second.bottom() - 4), pixel(second.left() + 3, second.bottom() - 4));

		// Down enters the results, Up from the first goes back, Return plays the moment, Escape returns to the words.
		QTRY_VERIFY_WITH_TIMEOUT(transcript->model()->rowCount() > 0, 5000);
		query->setFocus();
		QTRY_VERIFY_WITH_TIMEOUT(query->hasFocus(), 3000);
		QTest::keyClick(query, Qt::Key_Down);
		QVERIFY(results->hasFocus());
		QCOMPARE(results->currentIndex().row(), 0);
		QTest::keyClick(results, Qt::Key_Down);
		QCOMPARE(results->currentIndex().row(), 1);
		QTest::keyClick(results, Qt::Key_Up);
		QVERIFY(results->hasFocus());
		QTest::keyClick(results, Qt::Key_Up);
		QVERIFY(query->hasFocus());
		QCOMPARE(query->selectedText(), QString("bishop"));
		Opened.clear();
		QDesktopServices::setUrlHandler("https", this, "capture");
		QTest::keyClick(query, Qt::Key_Down);
		QTest::keyClick(results, Qt::Key_Return);
		QTRY_VERIFY_WITH_TIMEOUT(Opened.toString().contains("abcdefghijk"), 5000);
		QDesktopServices::unsetUrlHandler("https");
		QVERIFY(play->text().startsWith("Play from 00:00:"));

		// The strip under the picture shows every match in the recording: Right and Left walk them and a click goes to one.
		auto* timeline = window.findChild<QWidget*>("matchTimeline");
		QVERIFY(timeline && timeline->isVisible());
		QVERIFY(timeline->accessibleDescription().startsWith(QString::number(results->model()->rowCount()) + " matches"));
		QTest::mouseClick(timeline, Qt::LeftButton, Qt::NoModifier, QPoint(6, timeline->height() / 2));
		QTRY_COMPARE_WITH_TIMEOUT(play->text(), QString("Play from 00:00:00"), 5000);
		const int first = results->currentIndex().row();
		QTest::keyClick(timeline, Qt::Key_Left);
		QCOMPARE(results->currentIndex().row(), first);
		QTest::keyClick(timeline, Qt::Key_Right);
		QVERIFY(results->currentIndex().row() != first);
		QTRY_VERIFY_WITH_TIMEOUT(play->text() != QString("Play from 00:00:00"), 5000);
		QTest::keyClick(timeline, Qt::Key_Left);
		QCOMPARE(results->currentIndex().row(), first);
		QTRY_COMPARE_WITH_TIMEOUT(play->text(), QString("Play from 00:00:00"), 5000);

		// The transcript marks the searched word, whatever its case, and keeps every line whole at any width.
		const auto marked = [&](int aRow) {
			transcript->selectRow((aRow + 1) % transcript->model()->rowCount());
			transcript->scrollTo(transcript->model()->index(aRow, 1));
			const auto area  = transcript->visualRect(transcript->model()->index(aRow, 1));
			const auto image = transcript->viewport()->grab().toImage();
			const auto ink   = fim::qt::current_theme_colors().Marker;
			for (int x = area.left(); x < std::min(area.right(), transcript->viewport()->width()); ++x) {
				const auto at = image.pixelColor(static_cast<int>(x * image.devicePixelRatio()), static_cast<int>((area.top() + 6) * image.devicePixelRatio()));
				if (std::abs(at.red() - ink.red()) < 4 && std::abs(at.green() - ink.green()) < 4 && std::abs(at.blue() - ink.blue()) < 4) {
					return true;
				}
			}
			return false;
		};
		QVERIFY(marked(0));
		QVERIFY(!marked(1));
		const int wide = transcript->rowHeight(1);
		window.findChild<QSplitter*>("panes")->setSizes({ 270, 730, 210 });
		QTRY_VERIFY_WITH_TIMEOUT(transcript->rowHeight(1) > wide, 3000);

		// Nothing found: say where it looked and offer only the ways to widen that apply.
		run("bishop endings");
		QTRY_VERIFY_WITH_TIMEOUT(empty->isVisible() && empty->text().contains("bishop endings"), 5000);
		QVERIFY(anyWord->isVisible() && !everywhere->isVisible());
		anyWord->click();
		QCOMPARE(mode->currentText(), QString("Any word"));
		QTRY_VERIFY_WITH_TIMEOUT(results->model()->rowCount() > 1, 5000);
		mode->setCurrentIndex(0);
		run("rook");
		QTRY_COMPARE_WITH_TIMEOUT(results->model()->rowCount(), 1, 5000);
		for (int row = 0; row < 2; ++row) {
			if (library->model()->index(row, 0).data().toString().contains("Bishop talk")) {
				library->setCurrentIndex(library->model()->index(row, 0));
			}
		}
		QTRY_VERIFY_WITH_TIMEOUT(everywhere->isVisible(), 5000);
		QVERIFY(empty->text().contains("in Bishop talk"));
		everywhere->click();
		QTRY_COMPARE_WITH_TIMEOUT(results->model()->rowCount(), 1, 5000);

		// Captions with no video say so instead of offering a time to play from.
		QTRY_COMPARE_WITH_TIMEOUT(play->text(), QString("Play"), 5000);
		QVERIFY(!play->isEnabled() && play->toolTip().contains("No video"));
		query->setFocus();
		QTest::keyClick(query, Qt::Key_Escape);
		QVERIFY(query->text().isEmpty());
	}
	void strip_covers_the_recording()
	{
		QTemporaryDir directory;
		{
			fim::library library((directory.path() + "/library.sqlite3").toStdString());
			fim::track   talk;
			for (int n = 0; n < 160; ++n) {
				talk.Cues.push_back({ n, n * 60'000, n * 60'000 + 3000, "castle here, then the café and another castle" });
			}
			library.import_track({ "talk", "Long talk", "https://www.youtube.com/watch?v=abcdefghijk" }, talk);
			library.import_track({ "notes", "Notes", "" }, { { { 0, 3000, 4000, "rook endings" } }, { } });
		}
		fim::host       host(directory.path().toStdString());
		fim::qt::window window(host);
		window.resize(1240, 800);
		window.show();
		auto* query    = window.findChild<QLineEdit*>("search");
		auto* results  = window.findChild<QListView*>("results");
		auto* timeline = window.findChild<QWidget*>("matchTimeline");
		auto* play     = window.findChild<QPushButton*>("openAtTime");
		QVERIFY(query && results && timeline && play);
		QTRY_VERIFY_WITH_TIMEOUT(host.settings().Ready, 5000);
		QSignalSpy surveys(&host, &fim::host::moments_changed);
		query->setText("castle");
		QTest::keyClick(query, Qt::Key_Return);
		QTRY_COMPARE_WITH_TIMEOUT(results->model()->rowCount(), 100, 5000);
		// The list stops at its limit; the strip does not.
		QTRY_VERIFY_WITH_TIMEOUT(timeline->accessibleDescription().startsWith("160 matches"), 5000);
		QTest::mouseClick(timeline, Qt::LeftButton, Qt::NoModifier, QPoint(timeline->width() - 7, timeline->height() / 2));
		QTRY_COMPARE_WITH_TIMEOUT(play->text(), QString("Play from 02:39:00"), 5000);
		QVERIFY(!results->currentIndex().isValid());
		QVERIFY(timeline->accessibleDescription().startsWith("160 matches"));
		QTest::keyClick(timeline, Qt::Key_Left);
		QTRY_COMPARE_WITH_TIMEOUT(play->text(), QString("Play from 02:38:00"), 5000);
		QTest::keyClick(timeline, Qt::Key_Right);
		QTRY_COMPARE_WITH_TIMEOUT(play->text(), QString("Play from 02:39:00"), 5000);
		// Walking to a listed match selects its row again.
		QTest::mouseClick(timeline, Qt::LeftButton, Qt::NoModifier, QPoint(6, timeline->height() / 2));
		QTRY_COMPARE_WITH_TIMEOUT(play->text(), QString("Play from 00:00:00"), 5000);
		QVERIFY(results->currentIndex().isValid());
		// One recording is surveyed once per search, however often the selection moves.
		const auto surveyed = std::count_if(surveys.begin(), surveys.end(), [](const auto& aCall) { return aCall.at(0).template value<fim::moments_projection>().MediaId != 0; });
		QCOMPARE(surveyed, 1);

		// An excerpt marks each searched word that matched, accents and all.
		query->setText("castle cafe");
		QTest::keyClick(query, Qt::Key_Return);
		QTRY_VERIFY_WITH_TIMEOUT(results->model()->rowCount() == 100 && results->model()->index(0, 0).data().toString().contains("café"), 5000);
		QTest::qWait(50);
		const auto marked_runs = [&] {
			const auto image = results->viewport()->grab(results->visualRect(results->model()->index(1, 0))).toImage();
			const auto ink   = fim::qt::current_theme_colors().Marker;
			int        best{ };
			for (int y = 0; y < image.height(); ++y) {
				int  runs{ };
				bool inside{ };
				int  gap{ };
				for (int x = 0; x < image.width(); ++x) {
					const auto at   = image.pixelColor(x, y);
					const bool here = std::abs(at.red() - ink.red()) < 4 && std::abs(at.green() - ink.green()) < 4 && std::abs(at.blue() - ink.blue()) < 4;
					gap             = here ? 0 : gap + 1;
					runs += here && !inside;
					inside = here || (inside && gap < 12);
				}
				best = std::max(best, runs);
			}
			return best;
		};
		QVERIFY(marked_runs() >= 2);

		// A search that lists everything has nothing more to ask.
		surveys.clear();
		query->setText("rook");
		QTest::keyClick(query, Qt::Key_Return);
		QTRY_COMPARE_WITH_TIMEOUT(results->model()->rowCount(), 1, 5000);
		QTRY_VERIFY_WITH_TIMEOUT(timeline->accessibleDescription().startsWith("1 match"), 5000);
		QTest::qWait(50);
		for (const auto& call : surveys) {
			QCOMPARE(call.at(0).value<fim::moments_projection>().MediaId, fim::media_id{ });
		}
	}
	void scrolling_captions_read_once()
	{
		QTemporaryDir directory;
		const auto    line = [](int aLine) { return "line" + std::to_string(aLine) + " spoken"; };
		{
			fim::library library((directory.path() + "/library.sqlite3").toStdString());
			fim::track   track;
			for (int n = 0; n < 150; ++n) {
				track.Cues.push_back({ 2 * n, n * 3000 + (n ? 10 : 0), n * 3000 + 3000, n ? line(n - 1) + " " + line(n) : line(0) });
				track.Cues.push_back({ 2 * n + 1, n * 3000 + 3000, n * 3000 + 3010, line(n) });
			}
			library.import_track({ "talk", "Scrolling talk", "" }, track);
		}
		fim::host       host(directory.path().toStdString());
		fim::qt::window window(host);
		window.resize(1240, 800);
		window.show();
		auto*      library    = window.findChild<QListView*>("library");
		auto*      transcript = window.findChild<QTableView*>("transcript");
		auto*      query      = window.findChild<QLineEdit*>("search");
		auto       buttons    = window.findChildren<QPushButton*>();
		const auto named      = [&](const char* aName) {
			const auto found = std::find_if(buttons.begin(), buttons.end(), [&](const auto* aButton) { return aButton->accessibleName() == aName; });
			return found == buttons.end() ? nullptr : *found;
		};
		auto* earlier = named("Earlier transcript captions");
		auto* later   = named("Later transcript captions");
		QVERIFY(earlier && later);
		const auto text = [&](int aRow) { return transcript->model()->index(aRow, 1).data().toString().toStdString(); };
		QTRY_COMPARE_WITH_TIMEOUT(library->model()->rowCount(), 1, 5000);
		library->setCurrentIndex(library->model()->index(0, 0));
		// A page holds a hundred lines as they are read, not a hundred cues of which most repeat.
		QTRY_COMPARE_WITH_TIMEOUT(transcript->model()->rowCount(), 100, 5000);
		QCOMPARE(text(0), line(0));
		QCOMPARE(text(99), line(99));
		QVERIFY(!earlier->isEnabled() && later->isEnabled());
		later->click();
		QTRY_VERIFY_WITH_TIMEOUT(transcript->model()->rowCount() > 0 && text(transcript->model()->rowCount() - 1) == line(149), 5000);
		QVERIFY(earlier->isEnabled() && !later->isEnabled());
		earlier->click();
		QTRY_VERIFY_WITH_TIMEOUT(transcript->model()->rowCount() > 0 && text(0) != line(94), 5000);
		QVERIFY(later->isEnabled());
		query->setText("line120");
		QTest::keyClick(query, Qt::Key_Return);
		QTRY_VERIFY_WITH_TIMEOUT(transcript->currentIndex().isValid() && text(transcript->currentIndex().row()) == line(120), 5000);
		QCOMPARE(transcript->currentIndex().row(), 5);
		QCOMPARE(window.findChild<QListView*>("results")->model()->rowCount(), 1);
	}
	void window_layout()
	{
		QTemporaryDir          directory;
		fim::host              host(directory.path().toStdString());
		fim::qt::window_layout saved;
		QList<int>             chosen;
		{
			fim::qt::window window(host);
			window.set_on_close([&saved](const fim::qt::window_layout& aLayout) { saved = aLayout; });
			window.resize(800, 600);
			window.show();
			window.findChild<QSplitter*>("panes")->setSizes({ 210, 330, 230 });
			chosen = window.findChild<QSplitter*>("panes")->sizes();
			window.close();
		}
		QVERIFY(!saved.Geometry.isEmpty() && !saved.Panes.isEmpty());
		fim::qt::window window(host);
		window.restore_layout(saved);
		window.show();
		QTRY_COMPARE(window.size(), QSize(800, 600));
		QCOMPARE(window.findChild<QSplitter*>("panes")->sizes(), chosen);
		window.findChild<QAction*>("resetLayoutAction")->trigger();
		QTRY_COMPARE(window.size(), QSize(1240, 800));
		QVERIFY(window.findChild<QSplitter*>("panes")->sizes() != chosen);
		// Nonsense from a damaged file leaves the window usable at its default size.
		fim::qt::window other(host);
		other.restore_layout({ "nonsense", "nonsense" });
		other.show();
		QCOMPARE(other.size(), QSize(1240, 800));
	}
	void youtube_port()
	{
		QCOMPARE(fim::canonical_youtube_url("https://youtu.be/abcdefghijk?t=10"),
				 std::string("https://www.youtube.com/watch?v=abcdefghijk"));
		QVERIFY_THROWS_EXCEPTION(
			fim::error,
			fim::canonical_youtube_url("https://youtube.com.evil.test/watch?v=abcdefghijk"));
		QVERIFY_THROWS_EXCEPTION(
			fim::error, fim::canonical_youtube_url("https://youtube.com/playlist?list=abc"));
		QVERIFY_THROWS_EXCEPTION(fim::error, fim::canonical_youtube_url("file:///tmp/abcdefghijk"));
		QTemporaryDir directory;
		const auto    script = directory.path() + "/fixture-downloader";
		QFile         file(script);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("#!/usr/bin/env python3\nimport sys,json\nfrom pathlib import Path\n"
				   "assert '--ignore-config' in sys.argv and '--no-playlist' in sys.argv\n"
				   "base=sys.argv[sys.argv.index('-o')+1]\n"
				   "Path(base+'.en.vtt').write_text('WEBVTT\\n\\n00:00:01.000 --> "
				   "00:00:03.000\\nfixture words\\n')\n"
				   "Path(base+'.info.json').write_text(json.dumps({'title':'Caption fixture'}))\n");
		file.close();
		QVERIFY(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
		const auto download = fim::download_captions("https://youtu.be/abcdefghijk", "en", { }, script.toStdString());
		QCOMPARE(download.Title, std::string("Caption fixture"));
		QCOMPARE(download.Track.Cues.size(), std::size_t(1));
		QVERIFY_THROWS_EXCEPTION(fim::error,
								 fim::download_captions("https://youtu.be/abcdefghijk", "en;bad",
														{ }, script.toStdString()));
		std::stop_source stop;
		stop.request_stop();
		QVERIFY_THROWS_EXCEPTION(fim::error,
								 fim::download_captions("https://youtu.be/abcdefghijk", "en",
														stop.get_token(), script.toStdString()));
	}
	void downloader_failure_limits()
	{
		QTemporaryDir directory;
		const auto    script      = directory.path() + "/fixture-downloader";
		auto          writeScript = [&](const QByteArray& aBody) {
			QFile file(script);
			if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
				return false;
			}
			file.write("#!/usr/bin/env python3\n");
			file.write(aBody);
			file.close();
			return file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
		};
		auto refusal = [&](std::stop_token aStop = { }) {
			try {
				fim::download_captions("https://youtu.be/abcdefghijk", "en", aStop,
									   script.toStdString());
				return std::string{ };
			} catch (const fim::error& error) {
				return std::string(error.what());
			}
		};
		QVERIFY(writeScript("import sys\nsys.stdout.write('x'*2097152)\nsys.stdout.flush()\n"));
		QVERIFY(refusal().find("output limit") != std::string::npos);
		QVERIFY(writeScript("import sys\nfrom pathlib import Path\n"
							"base=sys.argv[sys.argv.index('-o')+1]\n"
							"with open(base+'.en.vtt','wb') as f: f.truncate(70*1024*1024)\n"));
		QVERIFY(refusal().find("size limit") != std::string::npos);
		QVERIFY(writeScript("import sys\nfrom pathlib import Path\n"
							"base=sys.argv[sys.argv.index('-o')+1]\n"
							"for i in range(33): Path(base+str(i)).write_text('x')\n"));
		QVERIFY(refusal().find("file limit") != std::string::npos);
		QVERIFY(writeScript("import sys\nprint('fixture failure');sys.exit(17)\n"));
		const auto reason = refusal();
		QVERIFY(reason.starts_with("YouTube request failed"));
		QVERIFY(reason.find("fixture failure") == std::string::npos);
		QVERIFY(writeScript("import sys\nprint('WARNING: No supported JavaScript runtime\\nERROR: HTTP Error 429: raw private details');sys.exit(1)\n"));
		const auto limited = refusal();
		QVERIFY(limited.starts_with("HTTP Error 429"));
		QVERIFY(limited.find("private details") == std::string::npos);
		QVERIFY(writeScript("import time\nfrom pathlib import Path\n"
							"Path(__file__+'.started').touch()\n"
							"while True: time.sleep(0.05)\n"));
		std::stop_source stop;
		const auto       marker = script + ".started";
		std::jthread     canceller([&] {
			const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
			while (!QFileInfo::exists(marker) && std::chrono::steady_clock::now() < deadline) {
				std::this_thread::sleep_for(std::chrono::milliseconds(10));
			}
			stop.request_stop();
		});
		QElapsedTimer    elapsed;
		elapsed.start();
		QCOMPARE(refusal(stop.get_token()), std::string("Cancelled"));
		QVERIFY(QFileInfo::exists(marker));
		QVERIFY(elapsed.elapsed() < 5000);
	}
};
QTEST_MAIN(host_tests)
#include "host_tests.moc"
