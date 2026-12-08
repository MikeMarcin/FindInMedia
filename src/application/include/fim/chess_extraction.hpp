#pragma once
#include "fim/chess_store.hpp"
#include <QJsonObject>
#include <functional>

namespace fim {
// Called only by the ChessService owning worker. Publication uses the same retained projector.
std::string extract_chess(chess::Store &store, const std::filesystem::path &directory,
                          std::string_view manifest, bool stage_only, std::stop_token stop,
                          const std::function<QJsonObject(QJsonObject, bool)> &publish);
} // namespace fim
