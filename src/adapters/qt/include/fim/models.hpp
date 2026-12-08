#pragma once

#include "fim/presentation.hpp"
#include <QAbstractListModel>
#include <QAbstractTableModel>
#include <algorithm>
#include <type_traits>

namespace fim::qt {
inline QString q(std::string_view s) {
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}
inline bool same_key(const Media &a, const Media &b) {
    return a.id == b.id;
}
inline bool same_key(const Hit &a, const Hit &b) {
    return a.key == b.key;
}

template <class Row> class RowsModel : public QAbstractListModel {
  public:
    explicit RowsModel(QObject *parent = nullptr) : QAbstractListModel(parent) {}
    int rowCount(const QModelIndex &parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(rows_.size());
    }
    QVariant data(const QModelIndex &index, int role) const override {
        const auto *row = at(index.row());
        if (!row || !index.isValid())
            return {};
        QString text;
        if constexpr (std::is_same_v<Row, Media>)
            text = q(row->title);
        else {
            text = q(timecode(row->start_ms)) + " · " + q(row->title) + "\n" + q(row->text);
            if (row->match_class != MatchClass::exact)
                text += "\n[" + q(match_class_name(row->match_class)) + ": " +
                        q(row->matched_term) + "]";
        }
        if (role == Qt::DisplayRole || role == Qt::AccessibleTextRole)
            return text;
        if (role == Qt::ToolTipRole) {
            if constexpr (std::is_same_v<Row, Media>)
                return text + "\n" + QString::number(row->cue_count) + " captions · " +
                       q(timecode(row->duration_ms));
            else
                return text;
        }
        return {};
    }
    const Row *at(int index) const {
        return index >= 0 && static_cast<std::size_t>(index) < rows_.size()
                   ? &rows_[static_cast<std::size_t>(index)]
                   : nullptr;
    }
    void apply(std::vector<Row> next) {
        for (std::size_t i = 0; i < next.size(); ++i) {
            if (i >= rows_.size() || !same_key(rows_[i], next[i])) {
                auto found = std::find_if(
                    rows_.begin() + static_cast<std::ptrdiff_t>(std::min(i, rows_.size())),
                    rows_.end(), [&](const Row &row) { return same_key(row, next[i]); });
                if (found == rows_.end()) {
                    beginInsertRows({}, static_cast<int>(i), static_cast<int>(i));
                    rows_.insert(rows_.begin() + static_cast<std::ptrdiff_t>(i), next[i]);
                    endInsertRows();
                } else {
                    const auto from = static_cast<int>(found - rows_.begin());
                    beginMoveRows({}, from, from, {}, static_cast<int>(i));
                    auto moved = std::move(*found);
                    rows_.erase(found);
                    rows_.insert(rows_.begin() + static_cast<std::ptrdiff_t>(i), std::move(moved));
                    endMoveRows();
                }
            }
            if (rows_[i] != next[i]) {
                rows_[i] = std::move(next[i]);
                emit dataChanged(index(static_cast<int>(i)), index(static_cast<int>(i)));
            }
        }
        if (rows_.size() > next.size()) {
            beginRemoveRows({}, static_cast<int>(next.size()), static_cast<int>(rows_.size() - 1));
            rows_.resize(next.size());
            endRemoveRows();
        }
    }

  private:
    std::vector<Row> rows_;
};
using MediaModel = RowsModel<Media>;
using ResultModel = RowsModel<Hit>;

class CueModel final : public QAbstractTableModel {
  public:
    explicit CueModel(QObject *parent = nullptr) : QAbstractTableModel(parent) {}
    int rowCount(const QModelIndex &parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(cues_.size());
    }
    int columnCount(const QModelIndex &parent = {}) const override {
        return parent.isValid() ? 0 : 2;
    }
    QVariant data(const QModelIndex &index, int role) const override {
        const auto *cue = at(index.row());
        if (!index.isValid() || !cue)
            return {};
        if (role == Qt::DisplayRole || role == Qt::AccessibleTextRole)
            return index.column() == 0 ? q(timecode(cue->start_ms)) : q(cue->text);
        if (role == Qt::ToolTipRole)
            return q(cue->text);
        return {};
    }
    const Cue *at(int row) const {
        return row >= 0 && static_cast<std::size_t>(row) < cues_.size()
                   ? &cues_[static_cast<std::size_t>(row)]
                   : nullptr;
    }
    void apply(std::vector<Cue> cues) {
        if (!cues_.empty()) {
            beginRemoveRows({}, 0, static_cast<int>(cues_.size() - 1));
            cues_.clear();
            endRemoveRows();
        }
        if (!cues.empty()) {
            beginInsertRows({}, 0, static_cast<int>(cues.size() - 1));
            cues_ = std::move(cues);
            endInsertRows();
        }
    }

  private:
    std::vector<Cue> cues_;
};
} // namespace fim::qt
