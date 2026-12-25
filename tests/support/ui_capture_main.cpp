// Renders the main window and every Settings page off screen, one PNG per theme, for visual review.
// Usage: fim_ui_capture --data-dir <disposable library> --out <directory> [--query <text>] [--themes id,id,...] [--compact 1]

#include "fim/app_update.hpp"
#include "fim/appearance.hpp"
#include "fim/host.hpp"
#include "fim/update_dialog.hpp"
#include "fim/window.hpp"

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMenu>
#include <QPixmap>
#include <QPushButton>
#include <QTimer>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
	void pump(int aMilliseconds)
	{
		QElapsedTimer timer;
		timer.start();
		while (timer.elapsed() < aMilliseconds) {
			QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
		}
	}
	bool save(QWidget& aWidget, const QString& aOutDir, const QString& aName)
	{
		const auto path = QDir(aOutDir).filePath(aName + ".png");
		const bool ok   = aWidget.grab().save(path);
		std::printf("%s %s\n", ok ? "wrote" : "FAILED", path.toUtf8().constData());
		return ok;
	}
} // namespace

int main(int aArgc, char** aArgv)
{
	QApplication application(aArgc, aArgv);
	std::string  dataDir;
	QString      outDir;
	QString      query = "italian";
	QString      themeList;
	bool         compact{ };
	for (int index = 1; index + 1 < aArgc; index += 2) {
		const std::string_view argument(aArgv[index]);
		if (argument == "--data-dir") {
			dataDir = aArgv[index + 1];
		} else if (argument == "--out") {
			outDir = QString::fromLocal8Bit(aArgv[index + 1]);
		} else if (argument == "--query") {
			query = QString::fromLocal8Bit(aArgv[index + 1]);
		} else if (argument == "--themes") {
			themeList = QString::fromLocal8Bit(aArgv[index + 1]);
		} else if (argument == "--compact") {
			compact = std::string_view(aArgv[index + 1]) == "1";
		}
	}
	if (dataDir.empty() || outDir.isEmpty() || !QDir().mkpath(outDir)) {
		std::fputs("usage: fim_ui_capture --data-dir <library> --out <directory> [--query <text>] [--themes id,id,...] [--compact 1]\n", stderr);
		return 2;
	}
	std::vector<fim::qt::theme_mode> themes;
	for (const auto& id : themeList.split(',', Qt::SkipEmptyParts)) {
		themes.push_back(fim::qt::theme_mode_from_id(id.trimmed().toStdString()));
	}
	if (themes.empty()) {
		themes = { fim::qt::theme_mode::light, fim::qt::theme_mode::dark };
	}

	fim::host       host(dataDir);
	fim::qt::window window(host);
	window.setAttribute(Qt::WA_DontShowOnScreen, true);
	if (compact) {
		window.resize(window.minimumSize());
	}
	fim::update_config updates;
	updates.DataDirectory  = dataDir;
	updates.RunningVersion = "0.2.0";
	fim::update_service updater(updates);
	window.offer_updates(updater, { });
	window.show();
	pump(1500);

	bool ok = true;
	for (const auto theme : themes) {
		const auto id = QString::fromUtf8(fim::qt::theme_mode_id(theme).data());
		// Through the View menu, so the choice is saved and the Settings window opens on the same theme.
		if (auto* choice = window.findChild<QAction*>("themeAction_" + id)) {
			choice->trigger();
		} else {
			fim::qt::apply_theme(theme);
		}
		auto* search = window.findChild<QLineEdit*>("search");
		search->clear();
		pump(500);
		ok = save(window, outDir, "fim-" + id + "-empty") && ok;
		search->setText(query);
		pump(2500);
		ok = save(window, outDir, "fim-" + id + "-results") && ok;
		// Further moments: one from another item, so the preview and transcript follow the selection.
		if (auto* results = window.findChild<QListView*>("results")) {
			for (const int row : { 3, 5 }) {
				if (row < results->model()->rowCount()) {
					results->setCurrentIndex(results->model()->index(row, 0));
					pump(1200);
					ok = save(window, outDir, "fim-" + id + "-moment-" + QString::number(row)) && ok;
				}
			}
		}

		search->setText("bishop nowhere");
		pump(900);
		ok = save(window, outDir, "fim-" + id + "-no-matches") && ok;

		// A recording's topics beside its transcript, and the question before an agent reads.
		if (auto* library = window.findChild<QListView*>("library"); library && library->model()->rowCount()) {
			search->clear();
			library->setCurrentIndex(library->model()->index(0, 0));
			pump(1200);
			ok = save(window, outDir, "fim-" + id + "-contents") && ok;
			QTimer::singleShot(2000, &window, [&] {
				if (auto* dialog = window.findChild<QDialog*>("findTopics")) {
					ok = save(*dialog, outDir, "fim-" + id + "-find-topics") && ok;
					dialog->reject();
				}
			});
			window.findChild<QAction*>("findTopicsAction")->trigger();
			window.findChild<QPushButton*>("allMedia")->click();
			pump(300);
		}

		// The shelf menu under the library's heading, and the editor behind New shelf.
		if (auto* shelf = window.findChild<QPushButton*>("shelfMenu")) {
			shelf->menu()->popup(QPoint(0, 0));
			pump(200);
			ok = save(*shelf->menu(), outDir, "fim-" + id + "-shelf-menu") && ok;
			shelf->menu()->close();
			QTimer::singleShot(300, &window, [&] {
				if (auto* dialog = window.findChild<QDialog*>("shelfEditor")) {
					ok = save(*dialog, outDir, "fim-" + id + "-shelf-editor") && ok;
					dialog->reject();
				}
			});
			window.findChild<QAction*>("newShelfAction")->trigger();
		}

		// The windows behind the library's buttons. The YouTube dialog is modal, so a timer takes its picture.
		for (const auto& [action, dialogName] : { std::pair{ "showImportsAction", "importsWindow" }, std::pair{ "chessStudyAction", "chessStudy" } }) {
			window.findChild<QAction*>(action)->trigger();
			pump(300);
			auto* dialog = window.findChild<QDialog*>(dialogName);
			if (!dialog) {
				ok = false;
				continue;
			}
			if (compact) {
				dialog->resize(dialog->minimumSizeHint());
				pump(150);
			}
			ok = save(*dialog, outDir, "fim-" + id + "-" + dialogName) && ok;
			if (auto* position = dialog->findChild<QLineEdit*>("chessPosition")) {
				position->setText("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
				dialog->findChild<QPushButton*>("chessFind")->click();
				pump(900);
				ok = save(*dialog, outDir, "fim-" + id + "-chess-found") && ok;
				dialog->findChild<QPushButton*>("chessTools")->click();
				pump(150);
				ok = save(*dialog, outDir, "fim-" + id + "-chess-tools") && ok;
			}
			dialog->close();
			pump(100);
		}
		QTimer::singleShot(400, &window, [&] {
			if (auto* dialog = window.findChild<QDialog*>("youtubeImport")) {
				ok = save(*dialog, outDir, "fim-" + id + "-youtube") && ok;
				dialog->reject();
			}
		});
		window.findChild<QAction*>("youtubeImportAction")->trigger();

		// The updater, in states a real check would lead to. Nothing here contacts GitHub.
		{
			using fim::update_phase;
			fim::qt::update_dialog dialog(updater, { }, &window);
			dialog.setAttribute(Qt::WA_DontShowOnScreen, true);
			fim::update_view view;
			view.Running               = "0.2.0";
			view.CanCheckItself        = true;
			view.CanInstall            = true;
			view.Phase                 = update_phase::available;
			view.Heading               = "FindInMedia 0.3.0 is available";
			view.Release               = fim::app_release{ };
			view.Release->Version      = { 0, 3, 0 };
			view.Release->Notes        = "New\n- Search your golf lessons by swing position.\n- Move several recordings to a shelf at once.\n\nFixed\n- The match strip keeps its place when the window is resized.";
			view.Release->PackageBytes = 48'000'000;
			const auto shot            = [&](const char* aName) {
				dialog.present(view);
				dialog.show();
				pump(80);
				ok = save(dialog, outDir, "fim-" + id + "-update-" + aName) && ok;
			};
			shot("available");
			view.Phase    = update_phase::downloading;
			view.Heading  = "Downloading FindInMedia 0.3.0…";
			view.Received = 17'000'000;
			shot("downloading");
			view.Phase   = update_phase::ready;
			view.Heading = "FindInMedia 0.3.0 is ready to install";
			view.Detail  = "FindInMedia closes, updates and opens again. Your library and settings stay as they are. Anything still running is paused first.";
			shot("ready");
			view.Phase   = update_phase::pausing;
			view.Heading = "Waiting for running work to pause…";
			view.Detail  = "Everything that is finished is kept. FindInMedia then closes, updates and opens again.";
			shot("pausing");
			view.Phase          = update_phase::available;
			view.Heading        = "FindInMedia 0.3.0 is available";
			view.CanInstall     = false;
			view.CanCheckItself = false;
			view.Detail         = fim::describe_blocker(fim::update::update_blocker::unsigned_app);
			shot("blocked");
			view         = { };
			view.Running = "0.2.0";
			view.Phase   = update_phase::failed;
			view.Heading = "Couldn't check for updates";
			view.Detail  = "GitHub can't be reached. Check your connection and try again.";
			shot("failed");
			dialog.close();
			auto* notice = dynamic_cast<fim::qt::update_notice*>(window.findChild<QWidget*>("UpdateNotice"));
			notice->present("FindInMedia 0.3.0 is available.");
			pump(150);
			ok = save(window, outDir, "fim-" + id + "-update-notice") && ok;
			notice->present({ });
		}

		window.findChild<QAction*>("settingsAction")->trigger();
		pump(200);
		if (auto* dialog = window.findChild<QDialog*>("settingsWindow")) {
			if (compact) {
				dialog->resize(dialog->minimumSize());
			}
			auto* pages = dialog->findChild<QListWidget*>("settingsPages");
			for (int page = 0; pages && page < pages->count(); ++page) {
				pages->setCurrentRow(page);
				pump(250);
				ok = save(*dialog, outDir, "fim-" + id + "-settings-" + QString::number(page)) && ok;
			}
			dialog->reject();
			pump(200);
		}
	}
	window.close();
	return ok ? 0 : 1;
}
