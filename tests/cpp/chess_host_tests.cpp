#include "fim/chess_service.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QThread>
#include <iostream>

namespace {
	int failures{ };
#define CHECK(x)                                   \
	do {                                           \
		if (!(x)) {                                \
			std::cerr << __LINE__ << ": " #x "\n"; \
			++failures;                            \
		}                                          \
	} while (false)
	template <class F>
	bool until(F aPredicate, int aMilliseconds = 5000)
	{
		QElapsedTimer timer;
		timer.start();
		while (!aPredicate() && timer.elapsed() < aMilliseconds) {
			QCoreApplication::processEvents();
			QThread::msleep(2);
		}
		return aPredicate();
	}
	std::string start_fen()
	{
		return "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
	}
} // namespace
int main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	QTemporaryDir    root;
	CHECK(root.isValid());
	std::vector<fim::chess_completion> observed;
	fim::chess_service                 service(root.path().toStdString());
	QObject::connect(&service, &fim::chess_service::completed, &app, [&](const auto& aC) {
		CHECK(QThread::currentThread() == app.thread());
		observed.push_back(aC);
	});
	service.request({ "import-observations", FIM_CHESS_FIXTURE });
	CHECK(until([&] { return observed.size() == 1; }));
	CHECK(observed.back().Error.empty());
	CHECK(QJsonDocument::fromJson(QByteArray::fromStdString(observed.back().Json))
			  .object()
			  .value("published")
			  .toBool());
	observed.clear();
	service.request({ "query", "--fen", "malformed" });
	service.request({ "query", "--fen", start_fen() });
	CHECK(until([&] { return !observed.empty(); }));
	CHECK(observed.size() == 1);
	CHECK(observed.back().Error.empty());
	auto last = observed.back().Ticket;
	service.request({ "query", "--fen", start_fen() });
	service.cancel();
	QElapsedTimer quiet;
	quiet.start();
	until([&] { return quiet.elapsed() > 100; });
	CHECK(observed.size() == 1);
	service.request({ "query", "--fen", start_fen() });
	CHECK(until([&] { return observed.size() == 2; }));
	CHECK(observed.back().Ticket.Generation > last.Generation);
	CHECK(observed.back().Error.empty());
	bool callbackAfterDestruction{ };
	{
		fim::chess_service retiring(root.path().toStdString());
		QObject::connect(&retiring, &fim::chess_service::completed, &app,
						 [&](const auto&) { callbackAfterDestruction = true; });
		retiring.request({ "query", "--fen", start_fen() });
	}
	QCoreApplication::processEvents();
	CHECK(!callbackAfterDestruction);
	return failures ? 1 : 0;
}
