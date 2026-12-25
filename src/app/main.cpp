#include "fim/app_update.hpp"
#include "fim/diagnostics.hpp"
#include "fim/host.hpp"
#include "fim/library.hpp"
#include "fim/window.hpp"
#include <QApplication>
#include <QCommandLineParser>
#include <QDesktopServices>
#include <QFileInfo>
#include <QIcon>
#include <QMessageBox>
#include <QSettings>
#include <QUrl>

int main(int argc, char** argv)
{
	QApplication application(argc, argv);
	QApplication::setApplicationName("FindInMedia");
	QApplication::setApplicationVersion(FIM_BINARY_VERSION);
	QApplication::setOrganizationName("FindInMedia");
	QApplication::setWindowIcon(QIcon(":/brand/FindInMedia.png"));
	QCommandLineParser parser;
	parser.setApplicationDescription("Local, timestamped search for spoken media");
	parser.addHelpOption();
	parser.addVersionOption();
	QCommandLineOption data("data-dir", "Use a separate local library directory", "directory");
	parser.addOption(data);
	// What the update installer says to the app it opens.
	QCommandLineOption receipt(QString::fromUtf8(fim::update::receipt_argument).mid(2), "An update waits for this copy to confirm itself", "folder");
	QCommandLineOption outcome(QString::fromUtf8(fim::update::outcome_argument).mid(2), "How an update ended", "outcome");
	for (auto* internal : { &receipt, &outcome }) {
		internal->setFlags(QCommandLineOption::HiddenFromHelp);
		parser.addOption(*internal);
	}
	parser.process(application);

	fim::update_config updates;
	updates.Executable     = QApplication::applicationFilePath().toStdString();
	updates.RunningVersion = FIM_BINARY_VERSION;
	if (parser.isSet(data)) {
		// The installer starts the app from another folder, so a relative one would mean something else there.
		updates.Arguments = { "--data-dir", QFileInfo(parser.value(data)).absoluteFilePath().toStdString() };
	}
	// Held until the app has quit, so an update never replaces a copy that is still running.
	fim::update::bundle_lock running;
	const auto               bundle = fim::update::bundle_of(updates.Executable);
	if (!bundle.empty()) {
		switch (running.take(bundle, fim::update::bundle_lock::kind::shared, std::chrono::seconds{ 10 })) {
		case fim::update::bundle_lock::status::replaced:
			static_cast<void>(fim::update::reopen(bundle, updates.Arguments));
			return 0;
		case fim::update::bundle_lock::status::busy:
			QMessageBox::information(nullptr, "FindInMedia", "FindInMedia is being updated. Open it again in a moment.");
			return 0;
		case fim::update::bundle_lock::status::held:
		case fim::update::bundle_lock::status::missing:
			break;
		}
	}
	const auto receiptFolder = parser.value(receipt).toStdString();
	if (!receiptFolder.empty()) {
		static_cast<void>(fim::update::mark_started(receiptFolder, bundle, updates.RunningVersion));
	}
	try {
		auto directory = parser.value(data).toStdString();
		if (directory.empty()) {
			const auto value = fim::default_data_directory().u8string();
			directory.assign(reinterpret_cast<const char*>(value.data()), value.size());
		}
		fim::diagnostics::session diagnostics(directory);
		fim::host                 host(directory);
		fim::qt::window           window(host);
		// Beside the library, so a separate --data-dir keeps its own window too.
		const auto layout = QString::fromStdString(directory) + "/window.ini";
		{
			const QSettings stored(layout, QSettings::IniFormat);
			window.restore_layout({ stored.value("geometry").toByteArray(), stored.value("panes").toByteArray() });
		}
		window.set_on_close([layout](const fim::qt::window_layout& aLayout) {
			QSettings stored(layout, QSettings::IniFormat);
			stored.setValue("geometry", aLayout.Geometry);
			stored.setValue("panes", aLayout.Panes);
		});

		updates.DataDirectory = directory;
		updates.Rest          = [&host] {
			host.hold_work(true);
			return host.at_rest();
		};
		updates.Resume = [&host] { host.hold_work(false); };
		updates.Quit   = [] { QApplication::quit(); };
		fim::update_service updater(std::move(updates));
		window.offer_updates(updater, [](const std::string& aUrl) { static_cast<void>(QDesktopServices::openUrl(QUrl(QString::fromStdString(aUrl)))); });
		// The library has answered and events flow. That is what "it works" means to the installer.
		QObject::connect(
			&host, &fim::host::library_changed, &window,
			[&updater, receiptFolder, ended = parser.value(outcome).toStdString()] { updater.start(receiptFolder, ended); }, Qt::SingleShotConnection);
		window.show();
		return QApplication::exec();
	} catch (const std::exception& e) {
		QMessageBox::critical(nullptr, "FindInMedia could not start", QString::fromUtf8(e.what()));
		return 1;
	}
}
