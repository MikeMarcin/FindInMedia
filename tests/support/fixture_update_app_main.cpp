// A stand-in for both programs in FindInMedia.app. It behaves as the bundle's "behavior" file says.
#include "fim/app_replacement.hpp"

#include <QCoreApplication>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "fim/process_control.hpp"

namespace {

	std::string first_line(const std::filesystem::path& aPath)
	{
		std::ifstream in(aPath);
		std::string   line;
		std::getline(in, line);
		return line;
	}

	bool launch(const std::filesystem::path& aBundle, const std::vector<std::string>& aArguments)
	{
		QStringList arguments;
		for (const auto& argument : aArguments) {
			arguments << QString::fromStdString(argument);
		}
		return fim::start_detached(QString::fromStdString((aBundle / "Contents/MacOS/FindInMedia").string()), arguments);
	}

	bool start(const std::filesystem::path& aBundle, const std::vector<std::string>& aArguments, bool aNew)
	{
		// "Activating" a running copy is only recorded. Real activation needs a desktop session.
		return !aNew || launch(aBundle, aArguments);
	}

} // namespace

int main(int aArgc, char** aArgv)
{
	const QCoreApplication         app(aArgc, aArgv);
	const std::vector<std::string> args(aArgv + 1, aArgv + aArgc);
	const auto                     bundle  = fim::update::bundle_of(QCoreApplication::applicationFilePath().toStdString());
	const auto                     content = bundle / "Contents/Resources";
	const std::filesystem::path    log     = first_line(content / "log");

	if (args.size() == 3U && args[0] == "update" && args[1] == "--finish") {
		fim::update::install_options options;
		options.Trust = {
			.Image     = "identifier \"fim-update-image\"",
			.App       = "identifier \"com.findinmedia.qt\"",
			.Installed = "identifier \"com.findinmedia.qt\"",
		};
		options.QuitWait    = std::chrono::seconds{ 3 };
		options.ReceiptWait = std::chrono::seconds{ 8 };
		options.RunningWait = std::chrono::seconds{ 10 };
		options.Open        = start;
		const auto result   = fim::update::finish_update(args[2], options);
		std::ofstream(log, std::ios::app) << "installer " << static_cast<int>(result) << '\n';
		return 0;
	}

	const auto  facts = fim::update::read_bundle(bundle);
	const auto  mode  = first_line(content / "behavior");
	std::string said  = "opened " + (facts.has_value() ? facts->Version : std::string("?"));
	for (const auto& arg : args) {
		said += " " + arg;
	}
	fim::update::bundle_lock running;
	const bool               held = running.take(bundle, fim::update::bundle_lock::kind::shared, std::chrono::seconds{ 5 }) == fim::update::bundle_lock::status::held;
	std::ofstream(log, std::ios::app) << said << (held ? "" : " unlocked") << '\n';
	const auto tell = [&](const auto& aNote) {
		for (std::size_t idx = 0; idx + 1U < args.size(); ++idx) {
			if (args[idx] == fim::update::receipt_argument) {
				static_cast<void>(aNote(args[idx + 1U], bundle, facts->Version));
			}
		}
	};
	if (mode == "dead") {
		return 3; // Before it could say anything.
	}
	if (mode == "slow") {
		// A "fim" command of the new version comes and goes while the app is still opening.
		running.release();
		std::this_thread::sleep_for(std::chrono::seconds{ 1 });
	}
	tell(fim::update::mark_started);
	if (mode == "crash") {
		return 3;
	}
	if (mode != "silent") {
		tell(fim::update::confirm_update);
	}
	std::this_thread::sleep_for(std::chrono::seconds{ mode == "silent" ? 14 : 1 });
	return 0;
}
