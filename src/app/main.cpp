#include "fim/diagnostics.hpp"
#include "fim/host.hpp"
#include "fim/library.hpp"
#include "fim/window.hpp"
#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QMessageBox>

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
	parser.process(application);
	try {
		auto directory = parser.value(data).toStdString();
		if (directory.empty()) {
			const auto value = fim::default_data_directory().u8string();
			directory.assign(reinterpret_cast<const char*>(value.data()), value.size());
		}
		fim::diagnostics::session diagnostics(directory);
		fim::host                 host(directory);
		fim::qt::window           window(host);
		window.show();
		return QApplication::exec();
	} catch (const std::exception& e) {
		QMessageBox::critical(nullptr, "FindInMedia could not start", QString::fromUtf8(e.what()));
		return 1;
	}
}
