// The software update window, notice and menu command, and how running work makes way for an update.
#include "fim/app_update.hpp"
#include "fim/library.hpp"
#include "fim/ui_kit.hpp"
#include "fim/update_dialog.hpp"
#include "fim/window.hpp"
#include "fim/youtube_sources.hpp"

#include <QAction>
#include <QCheckBox>
#include <QFile>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

namespace {
	using fim::update_phase;

	fim::app_release release()
	{
		fim::app_release out;
		out.Version      = { 0, 3, 0 };
		out.Notes        = "New\n- One thing";
		out.PageUrl      = "https://github.com/MikeMarcin/FindInMedia/releases/tag/v0.3.0";
		out.PackageBytes = 1000;
		return out;
	}
	fim::update_config offline(const QTemporaryDir& aFolder)
	{
		fim::update_config config;
		config.DataDirectory  = aFolder.filePath("updates").toStdString();
		config.Executable     = QCoreApplication::applicationFilePath().toStdString();
		config.RunningVersion = "0.2.0";
		config.ApiUrl         = "http://127.0.0.1:1/latest";
		return config;
	}
} // namespace

class update_window_tests final : public QObject
{
	Q_OBJECT
private slots:
	void one_next_step_in_every_state()
	{
		const QTemporaryDir    folder;
		fim::update_service    service(offline(folder));
		std::string            opened;
		fim::qt::update_dialog dialog(service, [&opened](const std::string& aUrl) { opened = aUrl; });
		const auto*            heading   = dialog.findChild<QLabel*>("UpdateHeading");
		const auto*            installed = dialog.findChild<QLabel*>("UpdateInstalled");
		const auto*            detail    = dialog.findChild<QLabel*>("UpdateDetail");
		const auto*            notes     = dialog.findChild<QPlainTextEdit*>("UpdateNotes");
		const auto*            progress  = dialog.findChild<QProgressBar*>("UpdateProgress");
		const auto*            automatic = dialog.findChild<QCheckBox*>("UpdateAutomatic");
		const auto*            page      = dialog.findChild<QPushButton*>("UpdatePage");
		const auto*            skip      = dialog.findChild<QPushButton*>("UpdateSkip");
		const auto*            next      = dialog.findChild<QPushButton*>("UpdateNext");
		dialog.show();
		QCOMPARE(heading->text(), QString("FindInMedia 0.2.0"));
		QCOMPARE(next->text(), QString("Check Again"));
		QVERIFY(!page->isVisible() && !skip->isVisible() && !notes->isVisible() && !progress->isVisible());

		fim::update_view view;
		view.Running        = "0.2.0";
		view.Release        = release();
		view.CanInstall     = true;
		view.CanCheckItself = true;
		view.Heading        = "FindInMedia 0.3.0 is available";
		const auto show     = [&](update_phase aPhase) {
			view.Phase = aPhase;
			dialog.present(view);
			return next->text();
		};
		QCOMPARE(show(update_phase::available), QString("Download"));
		QCOMPARE(installed->text(), QString("You have version 0.2.0."));
		QVERIFY(page->isVisible() && skip->isVisible() && automatic->isVisible() && automatic->isChecked() && !progress->isVisible());
		QCOMPARE(notes->toPlainText(), QString("New\n- One thing"));
		QVERIFY(!detail->isVisible());
		dialog.findChild<QPushButton*>("UpdatePage")->click();
		QCOMPARE(opened, release().PageUrl);
		view.Skipped = true;
		QCOMPARE(show(update_phase::available), QString("Download"));
		QVERIFY(!skip->isVisible());

		view.Received = 500;
		QCOMPARE(show(update_phase::downloading), QString("Cancel"));
		QVERIFY(progress->isVisible() && !skip->isVisible());
		QCOMPARE(progress->value() * 2, progress->maximum());
		QCOMPARE(show(update_phase::ready), QString("Install and Restart"));
		QVERIFY(!progress->isVisible() && next->isEnabled());
		QCOMPARE(show(update_phase::pausing), QString("Cancel"));
		QVERIFY(progress->isVisible() && next->isEnabled());
		show(update_phase::restarting);
		QVERIFY(!next->isEnabled());

		// A copy that can't replace itself still offers the page, and nothing that would not work.
		view.CanInstall     = false;
		view.CanCheckItself = false;
		view.Detail         = fim::describe_blocker(fim::update::update_blocker::unsigned_app);
		QCOMPARE(show(update_phase::available), QString("Check Again"));
		QVERIFY(page->isVisible() && !skip->isVisible() && !automatic->isVisible());
		QVERIFY(detail->text().contains("release page"));
		for (const auto blocker : { fim::update::update_blocker::unsupported, fim::update::update_blocker::not_packaged, fim::update::update_blocker::temporary, fim::update::update_blocker::read_only }) {
			QVERIFY(!fim::describe_blocker(blocker).empty());
		}
		QVERIFY(fim::describe_blocker(fim::update::update_blocker::none).empty());
	}
	void offered_from_the_menu_and_the_notice()
	{
		const QTemporaryDir folder;
		fim::host           host(folder.filePath("data").toStdString());
		fim::qt::window     window(host);
		fim::update_service service(offline(folder));
		window.offer_updates(service, { });
		window.show();
		auto*       notice = window.findChild<QWidget*>("UpdateNotice");
		const auto* line   = window.findChild<QLabel*>("UpdateNoticeText");
		QVERIFY(!notice->isVisible());
		auto* check = window.findChild<QAction*>("checkForUpdatesAction");
		QCOMPARE(check->menuRole(), QAction::ApplicationSpecificRole);
		QCOMPARE(check->text().remove('&'), QString("Check for Updates…"));
		check->trigger();
		QPointer<fim::qt::update_dialog> dialog = dynamic_cast<fim::qt::update_dialog*>(window.findChild<QDialog*>("UpdateDialog"));
		QVERIFY(dialog && dialog->isVisible() && !dialog->isModal());
		QTRY_COMPARE_WITH_TIMEOUT(service.view().Phase, update_phase::failed, 20000);
		QCOMPARE(dialog->findChild<QLabel*>("UpdateHeading")->text(), QString("Couldn't check for updates"));
		QVERIFY(dialog->findChild<QLabel*>("UpdateDetail")->text().contains("connection"));
		QVERIFY(!notice->isVisible());
		dialog->close();
		QTRY_VERIFY(dialog.isNull());

		// What the installer reports is a line in the window, and leads to the same place.
		service.start({ }, "failed");
		QVERIFY(notice->isVisible());
		QCOMPARE(line->text(), QString("The update didn't finish."));
		if (const auto capture = qEnvironmentVariable("FIM_CAPTURE_UPDATE"); !capture.isEmpty()) {
			QVERIFY(window.grab().save(capture + "-notice.png"));
		}
		window.findChild<QPushButton*>("UpdateNoticeOpen")->click();
		dialog = dynamic_cast<fim::qt::update_dialog*>(window.findChild<QDialog*>("UpdateDialog"));
		QVERIFY(dialog);
		QVERIFY(dialog->findChild<QLabel*>("UpdateDetail")->text().contains("you still have 0.2.0"));
		window.findChild<QPushButton*>("UpdateNoticeDismiss")->click();
		QVERIFY(!notice->isVisible());
	}
	void running_work_makes_way()
	{
		const QTemporaryDir directory;
		const auto          data    = directory.filePath("data").toStdString();
		const auto          simple  = std::string(FIM_FIXTURES) + "/simple.vtt";
		const auto          oldPath = qgetenv("PATH");
		const auto          restore = qScopeGuard([&] { qputenv("PATH", oldPath); qunsetenv("FIM_FIXTURE_HOLD"); });
		const auto          tool    = directory.filePath("yt-dlp");
		QVERIFY(QFile::copy(QString::fromUtf8(FIM_FIXTURES) + "/../cpp/youtube_fixture.py", tool));
		QVERIFY(QFile::setPermissions(tool, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
		qputenv("PATH", directory.path().toUtf8() + ":" + oldPath);
		auto one = fim::resolve_youtube_source("https://www.youtube.com/@first");
		one.Entries.resize(2);
		std::string batch;
		{
			fim::host host(data);
			QTRY_VERIFY(host.imports().Ready);
			QTRY_VERIFY(host.at_rest());
			const auto& jobs = host.imports().Jobs;
			qputenv("FIM_FIXTURE_HOLD", "yes");
			QVERIFY(host.import_collection(one, { }, "en", false, true));
			QTRY_VERIFY(!jobs.front().Current.ActiveCaption.empty());
			QVERIFY(!host.at_rest());

			// The running import stops, and one that arrives meanwhile waits.
			host.hold_work(true);
			host.import_files({ simple });
			QTRY_VERIFY(host.at_rest());
			QCOMPARE(jobs[0].State, fim::import_state::queued);
			QCOMPARE(jobs[1].State, fim::import_state::queued);
			QVERIFY(jobs[0].Message.find("update") != std::string::npos);
			QTest::qWait(200);
			QVERIFY(host.at_rest());

			// Changing your mind starts both again.
			host.hold_work(false);
			QTRY_VERIFY(!jobs[0].Current.ActiveCaption.empty() && jobs[0].State == fim::import_state::running);
			batch = jobs[0].Current.Id;
			host.hold_work(true);
			QTRY_VERIFY(host.at_rest());
		}
		qunsetenv("FIM_FIXTURE_HOLD");
		fim::host host(data);
		QTRY_VERIFY(host.imports().Ready);
		const auto& jobs = host.imports().Jobs;
		QCOMPARE(jobs.size(), 2U);
		// The YouTube import goes on by itself where it was. The files wait to be resumed.
		QTRY_COMPARE(jobs[0].State, fim::import_state::complete);
		QCOMPARE(jobs[0].Current.Id, batch);
		QCOMPARE(jobs[1].State, fim::import_state::paused);
		host.resume_import(jobs[1].Id);
		QTRY_COMPARE(jobs[1].State, fim::import_state::complete);

		// An export is finished, not cut off.
		const auto written = directory.filePath("out.txt");
		QTRY_VERIFY(host.at_rest());
		host.export_media(1, written.toStdString(), "txt");
		host.hold_work(true);
		QVERIFY(!host.at_rest());
		QTRY_VERIFY(host.at_rest());
		QVERIFY(QFile::exists(written));
	}
	void chess_analysis_makes_way()
	{
		const QTemporaryDir directory;
		const auto          movie   = directory.filePath("lesson.mkv");
		const auto          started = directory.filePath("started");
		const auto          oldPath = qgetenv("PATH");
		const auto          restore = qScopeGuard([&] { qputenv("PATH", oldPath); });
		const auto          write   = [](const QString& aPath, const QByteArray& aText) {
			QFile file(aPath);
			return file.open(QIODevice::WriteOnly) && file.write(aText) == aText.size() && file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
		};
		QVERIFY(write(movie, "a made-up video"));
		// Video tools that never finish by themselves.
		for (const auto* tool : { "ffprobe", "ffmpeg" }) {
			QVERIFY(write(directory.filePath(tool), "#!/bin/sh\necho $$ >> '" + started.toUtf8() + "'\nexec sleep 60\n"));
		}
		qputenv("PATH", directory.path().toUtf8() + ":" + oldPath);
		const auto runs = [&started] {
			QFile file(started);
			return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
		};
		fim::host host(directory.filePath("data").toStdString());
		QTRY_VERIFY(host.imports().Ready);
		const auto& jobs = host.imports().Jobs;
		host.import_files({ std::string(FIM_FIXTURES) + "/simple.vtt", movie.toStdString() }, true);
		QTRY_VERIFY_WITH_TIMEOUT(runs() > 0, 10000);
		QVERIFY(!host.at_rest());
		host.hold_work(true);
		QTRY_VERIFY_WITH_TIMEOUT(host.at_rest(), 10000);
		QCOMPARE(jobs[0].State, fim::import_state::queued);
		// What was finished stays finished, so only the video is left to do.
		QCOMPARE(jobs[0].Files, std::vector{ movie.toStdString() });
		const auto before = runs();
		QTest::qWait(200);
		QCOMPARE(runs(), before);
		host.hold_work(false);
		QTRY_VERIFY_WITH_TIMEOUT(runs() > before, 10000);
		QCOMPARE(jobs[0].State, fim::import_state::running);
	}
};
QTEST_MAIN(update_window_tests)
#include "update_window_tests.moc"
