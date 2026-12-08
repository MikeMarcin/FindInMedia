#include "fim/chess_service.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QThread>
#include <iostream>

namespace {
int failures{};
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            std::cerr << __LINE__ << ": " #x "\n";                                                 \
            ++failures;                                                                            \
        }                                                                                          \
    } while (false)
template <class F> bool until(F predicate, int milliseconds = 5000) {
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < milliseconds) {
        QCoreApplication::processEvents();
        QThread::msleep(2);
    }
    return predicate();
}
const std::string fen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
} // namespace
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir root;
    CHECK(root.isValid());
    std::vector<fim::ChessCompletion> observed;
    fim::ChessService service(root.path().toStdString());
    QObject::connect(&service, &fim::ChessService::completed, &app, [&](const auto &c) {
        CHECK(QThread::currentThread() == app.thread());
        observed.push_back(c);
    });
    service.request({"import-observations", FIM_CHESS_FIXTURE});
    CHECK(until([&] { return observed.size() == 1; }));
    CHECK(observed.back().error.empty());
    CHECK(QJsonDocument::fromJson(QByteArray::fromStdString(observed.back().json))
              .object()
              .value("published")
              .toBool());
    observed.clear();
    service.request({"query", "--fen", "malformed"});
    service.request({"query", "--fen", fen});
    CHECK(until([&] { return !observed.empty(); }));
    CHECK(observed.size() == 1);
    CHECK(observed.back().error.empty());
    auto last = observed.back().ticket;
    service.request({"query", "--fen", fen});
    service.cancel();
    QElapsedTimer quiet;
    quiet.start();
    until([&] { return quiet.elapsed() > 100; });
    CHECK(observed.size() == 1);
    service.request({"query", "--fen", fen});
    CHECK(until([&] { return observed.size() == 2; }));
    CHECK(observed.back().ticket.generation > last.generation);
    CHECK(observed.back().error.empty());
    bool callback_after_destruction{};
    {
        fim::ChessService retiring(root.path().toStdString());
        QObject::connect(&retiring, &fim::ChessService::completed, &app,
                         [&](const auto &) { callback_after_destruction = true; });
        retiring.request({"query", "--fen", fen});
    }
    QCoreApplication::processEvents();
    CHECK(!callback_after_destruction);
    return failures ? 1 : 0;
}
