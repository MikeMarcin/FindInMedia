#ifndef FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_MODELS_HPP
#define FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_MODELS_HPP

#include "fim/presentation.hpp"
#include <QAbstractListModel>
#include <QAbstractTableModel>
#include <algorithm>
#include <type_traits>

namespace fim::qt {
	/// \brief Converts UTF-8 text to a QString.
	inline QString q(std::string_view aS)
	{
		return QString::fromUtf8(aS.data(), static_cast<qsizetype>(aS.size()));
	}
	inline bool same_key(const media& aA, const media& aB)
	{
		return aA.Id == aB.Id;
	}
	inline bool same_key(const hit& aA, const hit& aB)
	{
		return aA.Key == aB.Key;
	}

	/// \brief A list model of media or hits that preserves rows by semantic identity.
	template <class Row>
	class rows_model : public QAbstractListModel
	{
	public:
		explicit rows_model(QObject* aParent = nullptr)
			: QAbstractListModel(aParent)
		{ }
		int rowCount(const QModelIndex& aParent = { }) const override
		{
			return aParent.isValid() ? 0 : static_cast<int>(Rows.size());
		}
		QVariant data(const QModelIndex& aIndex, int aRole) const override
		{
			const auto* row = at(aIndex.row());
			if (!row || !aIndex.isValid()) {
				return { };
			}
			QString text;
			if constexpr (std::is_same_v<Row, media>) {
				text = q(row->Title);
			} else {
				text = q(timecode(row->StartMs)) + ", " + q(row->Title) + "\n" + (row->Key.Topic ? "Topic: " : "") + q(row->Text);
				if (!row->Quote.empty()) {
					text += "\nSaid: “" + q(row->Quote) + "”";
				}
				if (row->MatchClass != match_class::exact) {
					text += "\n[" + q(match_class_name(row->MatchClass)) + ": " + q(row->MatchedTerm) + "]";
				}
			}
			if (aRole == Qt::DisplayRole || aRole == Qt::AccessibleTextRole) {
				return text;
			}
			if (aRole == Qt::ToolTipRole) {
				if constexpr (std::is_same_v<Row, media>) {
					return text + "\n" + QString::number(row->CueCount) + " captions, " + q(timecode(row->DurationMs));
				} else {
					return text;
				}
			}
			return { };
		}
		/// \brief The row at an index, or null when out of range.
		const Row* at(int aIndex) const
		{
			return aIndex >= 0 && static_cast<std::size_t>(aIndex) < Rows.size()
				? &Rows[static_cast<std::size_t>(aIndex)]
				: nullptr;
		}
		/// \brief Replaces the rows with minimal insert, move, change and remove notifications.
		void apply(std::vector<Row> aNext)
		{
			for (std::size_t i = 0; i < aNext.size(); ++i) {
				if (i >= Rows.size() || !same_key(Rows[i], aNext[i])) {
					auto found = std::find_if(
						Rows.begin() + static_cast<std::ptrdiff_t>(std::min(i, Rows.size())),
						Rows.end(), [&](const Row& aRow) { return same_key(aRow, aNext[i]); });
					if (found == Rows.end()) {
						beginInsertRows({ }, static_cast<int>(i), static_cast<int>(i));
						Rows.insert(Rows.begin() + static_cast<std::ptrdiff_t>(i), aNext[i]);
						endInsertRows();
					} else {
						const auto from = static_cast<int>(found - Rows.begin());
						beginMoveRows({ }, from, from, { }, static_cast<int>(i));
						auto moved = std::move(*found);
						Rows.erase(found);
						Rows.insert(Rows.begin() + static_cast<std::ptrdiff_t>(i), std::move(moved));
						endMoveRows();
					}
				}
				if (Rows[i] != aNext[i]) {
					Rows[i] = std::move(aNext[i]);
					emit dataChanged(index(static_cast<int>(i)), index(static_cast<int>(i)));
				}
			}
			if (Rows.size() > aNext.size()) {
				beginRemoveRows({ }, static_cast<int>(aNext.size()), static_cast<int>(Rows.size() - 1));
				Rows.resize(aNext.size());
				endRemoveRows();
			}
		}

	private:
		std::vector<Row> Rows;
	};
	using media_model  = rows_model<media>;
	using result_model = rows_model<hit>;

	/// \brief A two-column table of transcript cues.
	class cue_model final : public QAbstractTableModel
	{
	public:
		explicit cue_model(QObject* aParent = nullptr)
			: QAbstractTableModel(aParent)
		{ }
		int rowCount(const QModelIndex& aParent = { }) const override
		{
			return aParent.isValid() ? 0 : static_cast<int>(Cues.size());
		}
		int columnCount(const QModelIndex& aParent = { }) const override
		{
			return aParent.isValid() ? 0 : 2;
		}
		QVariant data(const QModelIndex& aIndex, int aRole) const override
		{
			const auto* cue = at(aIndex.row());
			if (!aIndex.isValid() || !cue) {
				return { };
			}
			if (aRole == Qt::DisplayRole || aRole == Qt::AccessibleTextRole) {
				return aIndex.column() == 0 ? q(timecode(cue->StartMs)) : q(cue->Text);
			}
			if (aRole == Qt::ToolTipRole) {
				return q(cue->Text);
			}
			return { };
		}
		/// \brief The cue at a row, or null when out of range.
		const cue* at(int aRow) const
		{
			return aRow >= 0 && static_cast<std::size_t>(aRow) < Cues.size()
				? &Cues[static_cast<std::size_t>(aRow)]
				: nullptr;
		}
		/// \brief Replaces every cue.
		void apply(std::vector<cue> aCues)
		{
			if (!Cues.empty()) {
				beginRemoveRows({ }, 0, static_cast<int>(Cues.size() - 1));
				Cues.clear();
				endRemoveRows();
			}
			if (!aCues.empty()) {
				beginInsertRows({ }, 0, static_cast<int>(aCues.size() - 1));
				Cues = std::move(aCues);
				endInsertRows();
			}
		}

	private:
		std::vector<cue> Cues;
	};
} // namespace fim::qt

#endif // FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_MODELS_HPP
