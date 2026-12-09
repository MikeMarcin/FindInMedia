#include "fim/accessibility.hpp"
#include "fim/host.hpp"
#include "fim/media_tools.hpp"
#include "fim/models.hpp"
#include "fim/settings_store.hpp"
#include "fim/window.hpp"
#include "fim/youtube_sources.hpp"

#include <QAccessible>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPointer>
#include <QPushButton>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>
#include <QtTest>
#include <chrono>
#include <future>
#include <thread>

class host_tests final : public QObject
{
	Q_OBJECT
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
		auto* reason   = window.findChild<QLabel*>("captionVariantsReason");
		auto* results  = window.findChild<QListView*>("results");
		QVERIFY(query && mode && variants && reason && results);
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
		QVERIFY(reason->text().contains("outside Exact phrase"));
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
		fim::write_settings(name, values);
		QCOMPARE(fim::read_settings(name).Values, values);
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
		auto object            = QJsonDocument::fromJson(saved).object();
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
		lead->setValue(3);
		language->setText("en;bad");
		buttons->button(QDialogButtonBox::Save)->click();
		QVERIFY(dialog->isVisible());
		QCOMPARE(host.settings().Values, fim::settings{ });
		QVERIFY(dialog->findChild<QLabel*>("settingsStatus")->text().contains("language code"));
		language->setText("pt-BR");
		format->setCurrentIndex(3);
		const fim::settings values{ fim::search_mode::phrase, false, 25, 3, "pt-BR", "srt" };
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
		bool inspectedExport{ };
		QTimer::singleShot(0, &window, [&] {
			auto* exportDialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
			QVERIFY(exportDialog);
			QCOMPARE(exportDialog->selectedNameFilter(), QString("SubRip (*.srt)"));
			QVERIFY(exportDialog->selectedFiles().front().endsWith("transcript.srt"));
			inspectedExport = true;
			exportDialog->reject();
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
	void youtube_collection_dialog()
	{
		QTemporaryDir directory;
		const auto    oldPath = qgetenv("PATH");
		const auto    tool    = directory.path() + "/yt-dlp";
		QVERIFY(QFile::copy(QString::fromUtf8(FIM_FIXTURES) + "/../cpp/youtube_fixture.py", tool));
		QVERIFY(QFile::setPermissions(tool, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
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
			url->setText("https://www.youtube.com/playlist?list=PLoverlap");
			discover->click();
			QTRY_COMPARE_WITH_TIMEOUT(entries->topLevelItemCount(), 1, 5000);
			QVERIFY(QAccessible::queryAccessibleInterface(entries));
			auto* buttons = dialog->findChild<QDialogButtonBox*>();
			buttons->button(QDialogButtonBox::Ok)->click();
			QTRY_VERIFY_WITH_TIMEOUT(entries->topLevelItem(0)->text(2).contains("imported"), 5000);
			done = true;
			dialog->reject();
		});
		window.findChild<QAction*>("youtubeImportAction")->trigger();
		QVERIFY(done);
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
		qputenv("PATH", oldPath);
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
		QVERIFY(refusal().find("fixture failure") != std::string::npos);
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
