#include "fim/chess_study.hpp"
#include "fim/accessibility.hpp"
#include "fim/chess.hpp"
#include "fim/chess_service.hpp"
#include "fim/models.hpp"
#include "fim/shelf_menu.hpp"
#include "fim/ui_kit.hpp"
#include "fim/youtube_dialog.hpp"
#include <QAbstractListModel>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QLocale>
#include <QMenu>
#include <QPushButton>
#include <QSplitter>
#include <QTextEdit>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <map>
#include <utility>

namespace fim::qt {
	namespace {
		QString identity(const QJsonObject& aRow)
		{
			return aRow.value("occurrence_id").toString();
		}
		QString values(const QJsonArray& aArray)
		{
			QStringList out;
			for (const auto& v : aArray) {
				out << v.toString();
			}
			return out.join(", ");
		}
		QString state_text(const QJsonValue& aV)
		{
			if (aV.isNull() || aV.isUndefined()) {
				return "unknown";
			}
			if (aV.isArray()) {
				return aV.toArray().isEmpty() ? "none" : values(aV.toArray());
			}
			return aV.isString() ? aV.toString() : QString::number(aV.toInteger());
		}
		/// What a match policy promises about a board, in the words the Match menu uses.
		QString match_text(const QString& aClass)
		{
			static const std::map<QString, QString> names{
				{ "exact_legal", "Same position" },
				{ "fen_identity", "Same position and move counters" },
				{ "placement", "Same pieces only" },
				{ "related", "Declared tag" },
			};
			const auto found = names.find(aClass);
			return found == names.end() ? QStringLiteral("To review") : found->second;
		}
		/// What went wrong and what to do about it. The code stays in view for anything reported elsewhere.
		QString error_text(const std::string& aError)
		{
			static const std::map<std::string, QString> advice{
				{ "invalid_position", "That is not a complete FEN. Paste all six fields, or choose Same pieces only to search by the board alone" },
				{ "related_requires_declared_tag", "Enter a tag to search for" },
				{ "invalid_uuid", "That is not a run ID. Select a moment, then choose Review selected to fill it in" },
				{ "unknown_run", "No recorded run has that ID. Select a moment, then choose Review selected to fill it in" },
				{ "stale_cursor", "The index changed since this page was read. Choose Refresh to start again from the first page" },
			};
			const auto found = advice.find(aError);
			return found == advice.end() ? q(aError) + "." : found->second + " (" + q(aError) + ").";
		}
		class occurrence_model final : public QAbstractListModel
		{
		public:
			explicit occurrence_model(QObject* aParent)
				: QAbstractListModel(aParent)
			{ }
			QJsonArray Rows;
			int        rowCount(const QModelIndex& aP = { }) const override
			{
				return aP.isValid() ? 0 : static_cast<int>(Rows.size());
			}
			QJsonObject at(int aI) const
			{
				return aI >= 0 && aI < Rows.size() ? Rows[aI].toObject() : QJsonObject{ };
			}
			QVariant data(const QModelIndex& aI, int aRole) const override
			{
				if (!aI.isValid() || aI.row() >= Rows.size()) {
					return { };
				}
				const auto r = at(aI.row());
				if (aRole == Qt::UserRole) {
					return identity(r);
				}
				const auto  when   = q(timecode(r.value("anchor_ms").toInteger()));
				const auto  title  = r.value("title").toString();
				QStringList detail = { match_text(r.value("match_class").toString()) };
				if (const auto branch = r.value("branch_purpose").toString(); !branch.isEmpty() && branch != "unknown") {
					detail << branch;
				}
				if (const auto unknown = r.value("unknown_fields").toArray().size(); unknown > 0) {
					detail << (unknown == 1 ? QStringLiteral("1 detail unknown") : QString::number(unknown) + " details unknown");
				}
				switch (aRole) {
				case Qt::DisplayRole:
					return title;
				case kDetailRole:
					return detail.join(", ");
				case kTrailingRole:
					return when;
				case Qt::AccessibleTextRole:
					return QStringList{ title, when, detail.join(", ") }.join(", ");
				case Qt::ToolTipRole:
					return Qt::convertFromPlainText(QStringList{ title, when, detail.join(", "), r.value("reason").toString(r.value("review_reason").toString()) }.join('\n'));
				default:
					return { };
				}
			}
			void apply(QJsonArray aNext)
			{
				// Bounded incremental reconciliation keeps persistent indexes attached to occurrences.
				for (qsizetype i = 0; i < aNext.size(); ++i) {
					qsizetype from = i;
					while (from < Rows.size() && identity(Rows[from].toObject()) != identity(aNext[i].toObject())) {
						++from;
					}
					if (from == Rows.size()) {
						beginInsertRows({ }, static_cast<int>(i), static_cast<int>(i));
						Rows.insert(i, aNext[i]);
						endInsertRows();
					} else if (from != i) {
						beginMoveRows({ }, static_cast<int>(from), static_cast<int>(from), { },
									  static_cast<int>(i));
						const auto row = Rows.takeAt(from);
						Rows.insert(i, row);
						endMoveRows();
					}
					if (Rows[i] != aNext[i]) {
						Rows[i] = aNext[i];
						emit dataChanged(index(static_cast<int>(i)), index(static_cast<int>(i)));
					}
				}
				if (Rows.size() > aNext.size()) {
					beginRemoveRows({ }, static_cast<int>(aNext.size()), static_cast<int>(Rows.size() - 1));
					while (Rows.size() > aNext.size()) {
						Rows.removeLast();
					}
					endRemoveRows();
				}
			}
		};
	} // namespace
	struct chess_study::impl
	{
		chess_study*                                Window;
		host&                                       Host;
		chess_service                               Service;
		occurrence_model*                           Model;
		QLineEdit *                                 Query, *ScopeUrl, *Run;
		QComboBox *                                 Mode, *Scope;
		QListView*                                  Results;
		QTextEdit*                                  Details;
		QLabel *                                    Status, *Coverage, *Hint;
		QWidget*                                    Tools;
		quiet_button *                              Find, *Review, *Refresh, *Previous, *Next, *Open, *Correct, *Cancel, *Move;
		std::vector<quiet_button*>                  Commands;
		std::vector<std::string>                    PageArgs;
		std::vector<QString>                        Cursors{ QString{ } };
		QString                                     NextCursor, WantedId, WantedObservation;
		std::string                                 RequestedCommand;
		bool                                        Reviewing{ }, Busy{ }, CurrentReview{ };
		shelf_id                                    ShownShelf{ all_shelves };
		bool                                        Outdated{ }; ///< The rows are from before a change of shelf.
		static constexpr std::array<const char*, 6> fields{
			"placement", "side_to_move", "castling", "en_passant", "halfmove_clock", "fullmove_number"
		};

		impl(chess_study* aW, host& aH)
			: Window(aW)
			, Host(aH)
			, Service(aH.data_directory())
		{
			Window->setWindowTitle("Chess study (experimental)");
			Window->setObjectName("chessStudy");
			Window->resize(1000, 720);
			// Below this the list shows a single moment once the review tools are open.
			Window->setMinimumSize(760, 580);
			auto* outer = new QVBoxLayout(Window);
			outer->setContentsMargins(0, 0, 0, 0);
			outer->setSpacing(0);

			// The one task most visits are for: a position in, the moments that show it out.
			auto* strip = new masthead(Window);
			outer->addWidget(strip);
			auto* ask = new QHBoxLayout(strip);
			ask->setContentsMargins(kPaneMargin, 12, kPaneMargin, 12);
			ask->setSpacing(10);
			auto* layout = new QVBoxLayout;
			layout->setContentsMargins(kPaneMargin, 12, kPaneMargin, 12);
			layout->setSpacing(10);
			outer->addLayout(layout, 1);
			Query = line("chessPosition", "FEN, placement, or declared related tag", 512);
			Query->setPlaceholderText("Paste a FEN from your game");
			Query->setClearButtonEnabled(true);
			Query->setMinimumHeight(36);
			Mode = new quiet_combo(Window);
			Mode->setObjectName("chessMode");
			Mode->setAccessibleName("Chess match policy");
			const auto offer = [this](const char* aName, const char* aValue, const char* aHelp) {
				Mode->addItem(aName, aValue);
				Mode->setItemData(Mode->count() - 1, aHelp, Qt::ToolTipRole);
			};
			offer("Same position", "exact", "Same pieces, side to move, castling rights and en passant square");
			offer("Same position and move counters", "fen-identity", "All six FEN fields match");
			offer("Same pieces only", "placement", "Ignores whose move it is, castling and en passant. Accepts the first FEN field alone.");
			offer("Declared tag", "related", "Finds positions that carry this tag. It says nothing about the board.");
			Mode->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
			Mode->setMinimumContentsLength(16);
			enable_row_accessibility(Mode->view());
			ask->addWidget(Query, 1);
			Mode->setMinimumHeight(36);
			ask->addWidget(Mode);
			Find = button("Find position", "chessFind", ask, [this] { search(); });
			Find->set_emphasized(true);
			Find->setMinimumHeight(36);

			auto* scopeRow = new QHBoxLayout;
			Scope          = new quiet_combo(Window);
			Scope->setObjectName("chessScope");
			Scope->setAccessibleName("Retained chess source scope");
			Scope->addItem("All indexed videos", "");
			Scope->setSizeAdjustPolicy(QComboBox::AdjustToContents);
			Scope->setMaximumWidth(280);
			Scope->addItem("One video", "video");
			Scope->addItem("One playlist", "playlist");
			Scope->addItem("One channel", "channel");
			enable_row_accessibility(Scope->view());
			ScopeUrl = line("chessScopeUrl", "Retained source URL", 2048);
			ScopeUrl->setPlaceholderText("Its YouTube address. Searches stay on this computer.");
			auto* tools = new quiet_button("Review tools", Window);
			tools->setObjectName("chessTools");
			tools->setCheckable(true);
			tools->setToolTip("Check, correct or import recorded positions");
			scopeRow->addWidget(Scope);
			scopeRow->addWidget(ScopeUrl, 1);
			scopeRow->addStretch();
			scopeRow->addWidget(tools);
			layout->addLayout(scopeRow);
			ScopeUrl->hide();
			QObject::connect(Scope, &QComboBox::currentIndexChanged, Window, [this] {
				const auto kind = Scope->currentData().toString();
				ScopeUrl->setVisible(!kind.isEmpty() && kind != "shelf");
				if (ScopeUrl->isVisible()) {
					ScopeUrl->setFocus();
				}
			});

			// Everything that maintains the recorded positions, out of the way until it is wanted.
			Tools            = new QWidget(Window);
			auto* toolLayout = new QVBoxLayout(Tools);
			toolLayout->setContentsMargins(0, 0, 0, 0);
			auto* runRow = new QHBoxLayout;
			Run          = line("chessRun", "Retained extraction or import run UUID", 36);
			Run->setPlaceholderText("Run ID. Review selected fills it in.");
			auto* runLabel = new QLabel("&Run", Tools);
			runLabel->setBuddy(Run);
			runRow->addWidget(runLabel);
			runRow->addWidget(Run, 1);
			Review          = button("Review selected", "chessReview", runRow, [this] { review_run(true); });
			auto* reviewAll = button("Review run", "chessReviewRun", runRow, [this] { review_run(false); });
			auto* resume    = button("Republish run", "chessResume", runRow,
									 [this] { request({ "resume", "--run", Run->text().toStdString() }); });
			toolLayout->addLayout(runRow);
			auto* intakeRow = new QHBoxLayout;
			Correct         = button("Correct selected…", "chessCorrect", intakeRow, [this] { correction(); });
			auto* import    = button("Import observations…", "chessImport", intakeRow, [this] {
				auto path = QFileDialog::getOpenFileName(Window, "Import retained observations", { },
														 "JSON (*.json)");
				if (!path.isEmpty()) {
					request({ "import-observations", path.toStdString() });
				}
			});
			auto* intake    = button("Add from YouTube…", "chessIntake", intakeRow, [this] {
				auto* dialog = new you_tube_dialog(Host, Host.settings().Values.CaptionLanguage, Window);
				dialog->setAttribute(Qt::WA_DeleteOnClose);
				dialog->show();
			});
			intakeRow->addStretch();
			toolLayout->addLayout(intakeRow);
			layout->addWidget(Tools);
			Tools->hide();
			QObject::connect(tools, &QPushButton::toggled, Tools, &QWidget::setVisible);

			auto* split = new QSplitter(Window);
			Results     = new QListView(split);
			Results->setObjectName("chessResults");
			Results->setAccessibleName("Observed chess positions and repeated timestamps");
			Model = new occurrence_model(Results);
			Results->setModel(Model);
			Results->setItemDelegate(new detail_delegate(Results));
			style_flush(Results);
			Results->setEditTriggers(QAbstractItemView::NoEditTriggers);
			Results->setSelectionMode(QAbstractItemView::SingleSelection);
			Results->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
			Results->setResizeMode(QListView::Adjust);
			enable_row_accessibility(Results);
			Hint          = make_empty_hint(Results, "Moments that show your position appear here.");
			auto* right   = new QWidget(split);
			auto* reading = new QVBoxLayout(right);
			reading->setContentsMargins(kPaneGap, 0, 0, 0);
			Details = new QTextEdit(right);
			style_paper(Details);
			Details->setObjectName("chessDetails");
			Details->setAccessibleName("Position evidence, unknown fields, branch and caption context");
			Details->setReadOnly(true);
			Details->document()->setDocumentMargin(14);
			Details->setPlaceholderText("Choose a moment to see how well it matches, what was said around it and the recorded evidence.");
			reading->addWidget(Details, 1);
			split->setSizes({ 440, 520 });
			split->setChildrenCollapsible(false);
			layout->addWidget(split, 1);

			auto* actions = new QHBoxLayout;
			Open          = button("Play", "chessOpen", actions, [this] {
				const auto r = selected();
				Host.open_source(r.value("playback_uri").toString().toStdString(),
								 r.value("anchor_ms").toInteger());
			});
			Refresh       = button("Refresh", "chessRefresh", actions, [this] { request_page(); });
			Move          = new quiet_button("Move to", Window);
			Move->setObjectName("chessMove");
			Move->setAccessibleName("Move this video to another shelf");
			Move->setAutoDefault(false);
			actions->addWidget(Move);
			auto* shelves = new QMenu(Move);
			Move->setMenu(shelves);
			QObject::connect(shelves, &QMenu::aboutToShow, Window, [this, shelves] {
				fill_move_menu(*shelves, Host, Window, { address(selected()) }, Scope->currentData() == "shelf" ? ShownShelf : all_shelves, [this](shelf_id) { Outdated = true; });
			});
			actions->addStretch();
			Previous = button("Previous page", "chessPrevious", actions, [this] {
				Cursors.pop_back();
				request_page();
			});
			Next     = button("Next page", "chessNext", actions, [this] {
				Cursors.push_back(NextCursor);
				request_page();
			});
			layout->addLayout(actions);

			Coverage = new QLabel("Most positions are read from video automatically, and recognition can be wrong, so check the video before you rely on a match. "
								  "A match shows the board appeared. It does not mean the video teaches that position.",
								  Window);
			Coverage->setObjectName("chessCoverage");
			Coverage->setWordWrap(true);
			Coverage->setTextFormat(Qt::PlainText);
			style_muted(Coverage);
			layout->addWidget(Coverage);
			auto* statusRow = new QHBoxLayout;
			Status          = new QLabel("Paste a position, then choose Find position.", Window);
			Status->setObjectName("chessStatus");
			Status->setTextFormat(Qt::PlainText);
			Status->setWordWrap(true);
			statusRow->addWidget(Status, 1);
			Cancel = button("Cancel", "chessCancel", statusRow, [this] {
				Service.cancel();
				CurrentReview = false;
				set_busy(false);
				Status->setText("Cancelled. Your indexed positions are unchanged. Refresh before correcting one.");
				Correct->setEnabled(false);
			});
			layout->addLayout(statusRow);
			Commands = { Find, Review, reviewAll, Refresh, import, resume, intake };
			QObject::connect(Query, &QLineEdit::returnPressed, Window, [this] {
				if (!Busy) {
					search();
				}
			});
			QObject::connect(Results->selectionModel(), &QItemSelectionModel::currentChanged, Window,
							 [this] { show_selected(); });
			QObject::connect(Results, &QListView::activated, Window, [this] {
				if (!Busy) {
					Open->click();
				}
			});
			QObject::connect(&Service, &chess_service::completed, Window,
							 [this](const auto& aC) { complete(aC); });
			QObject::connect(&Host, &host::operation_changed, Window,
							 [this](const auto& aP) { Status->setText(q(aP.Message)); });
			QObject::connect(&Host, &host::shelves_changed, Window, [this](const shelves_projection& aP) { show_shelves(aP); });
			show_shelves(Host.shelves());
			set_busy(false);
			Query->setFocus();
		}
		/// The video a row was read from, as an import names it.
		static std::string address(const QJsonObject& aRow)
		{
			const auto online = aRow.value("canonical_url").toString();
			return (online.isEmpty() ? aRow.value("playback_uri").toString() : online).toStdString();
		}
		/// Offers the current shelf ahead of everything, and follows it when the main window moves to another.
		void show_shelves(const shelves_projection& aP)
		{
			const auto* shelf = aP.Shelves.size() > 1 ? aP.current() : nullptr;
			const auto  shown = shelf ? shelf->Id : all_shelves;
			auto        index = Scope->findData("shelf");
			const bool  moved = shown != ShownShelf;
			ShownShelf        = shown;
			if (!shelf && index >= 0) {
				Scope->removeItem(index);
			} else if (shelf && index < 0) {
				const bool everywhere = Scope->currentData().toString().isEmpty();
				index                 = 0;
				Scope->insertItem(index, QString{ }, "shelf");
				if (everywhere) {
					Scope->setCurrentIndex(0);
				}
			}
			if (shelf) {
				Scope->setItemText(index, "Shelf: " + q(shelf->Name));
			}
			Scope->setItemText(Scope->findData(""), aP.Shelves.size() > 1 ? "All shelves" : "All indexed videos");
			Move->setVisible(aP.Shelves.size() > 1);
			Outdated = Outdated || moved;
			renew();
		}
		/// Repeats the last search once its rows no longer belong to the shelf named above them. What is typed since stays typed.
		void renew()
		{
			if (Busy || !std::exchange(Outdated, false) || Reviewing || PageArgs.empty()) {
				return;
			}
			if (const auto shelf = std::ranges::find(PageArgs, "--shelf"); shelf != PageArgs.end()) {
				PageArgs.erase(shelf, shelf + 2);
			}
			add_shelf();
			Cursors = { QString{ } };
			request_page();
		}
		void add_shelf()
		{
			if (const auto* shelf = Host.shelves().current(); shelf && Scope->currentData() == "shelf") {
				PageArgs.emplace_back("--shelf");
				PageArgs.push_back(shelf->Name);
			}
		}
		QLineEdit* line(const char* aName, const char* aAccessible, int aCap)
		{
			auto* v = new quiet_field(Window);
			v->setObjectName(aName);
			v->setAccessibleName(aAccessible);
			v->setMaxLength(aCap);
			return v;
		}
		template <class F>
		quiet_button* button(const char* aText, const char* aName, QHBoxLayout* aLayout, F aAction)
		{
			auto* v = new quiet_button(aText, Window);
			v->setObjectName(aName);
			v->setAccessibleName(aText);
			// Return in a field searches; no other button may claim it.
			v->setAutoDefault(false);
			aLayout->addWidget(v);
			QObject::connect(v, &QPushButton::clicked, Window, aAction);
			return v;
		}
		QJsonObject selected() const
		{
			return Model->at(Results->currentIndex().row());
		}
		void remember()
		{
			auto r = selected();
			if (!r.isEmpty()) {
				WantedId          = identity(r);
				WantedObservation = r.value("representative_observation_id").toString();
			}
		}
		void set_busy(bool aValue)
		{
			Busy = aValue;
			for (auto* b : Commands) {
				b->setEnabled(!aValue);
			}
			Cancel->setEnabled(aValue);
			Cancel->setVisible(aValue);
			Previous->setEnabled(!aValue && Cursors.size() > 1);
			Next->setEnabled(!aValue && !NextCursor.isEmpty());
			Previous->setVisible(Cursors.size() > 1 || !NextCursor.isEmpty());
			Next->setVisible(Previous->isVisibleTo(Window));
			const bool playable = !selected().value("playback_uri").toString().isEmpty();
			Open->setEnabled(!aValue && playable);
			Open->setText(playable ? "Play from " + q(timecode(selected().value("anchor_ms").toInteger())) : QStringLiteral("Play"));
			const bool compact = selected().value("evidence_storage").toString() == "positions";
			Review->setEnabled(!aValue && !compact);
			Review->setToolTip(compact ? "Frame data was not kept for this position." : "Load the selected position with its evidence, ready to correct");
			Correct->setEnabled(!aValue && Reviewing && CurrentReview && selected().contains("base_revision"));
			Correct->setToolTip(Correct->isEnabled() ? "Record the right value for a field the recognizer got wrong" : "Choose Review selected first");
			Refresh->setEnabled(!aValue && !PageArgs.empty());
			Move->setEnabled(!aValue && !address(selected()).empty());
		}
		void request(std::vector<std::string> aArgs, bool aKeepIdentity = false)
		{
			if (Busy) {
				return;
			}
			if (!aKeepIdentity) {
				remember();
			}
			RequestedCommand = aArgs.empty() ? std::string{ } : aArgs.front();
			set_busy(true);
			Status->setText("Looking through your indexed videos…");
			Service.request(std::move(aArgs));
		}
		void request_page(bool aKeepIdentity = false)
		{
			if (PageArgs.empty()) {
				return;
			}
			auto args = PageArgs;
			if (!Cursors.back().isEmpty()) {
				args.emplace_back("--cursor");
				args.push_back(Cursors.back().toStdString());
			}
			request(std::move(args), aKeepIdentity);
		}
		void search()
		{
			if (Query->text().trimmed().isEmpty()) {
				Status->setText(Mode->currentData() == "related" ? "Enter a tag first." : "Paste a position first.");
				Query->setFocus();
				return;
			}
			Reviewing = false;
			Cursors   = { QString{ } };
			PageArgs  = { "query", "--mode", Mode->currentData().toString().toStdString(), "--limit",
						  "50" };
			if (Mode->currentData() == "related") {
				PageArgs.emplace_back("--tag");
				PageArgs.push_back(Query->text().toStdString());
			} else if (Mode->currentData() == "placement" && !Query->text().contains(' ')) {
				PageArgs.emplace_back("--position-value");
				PageArgs.push_back(QJsonDocument(QJsonObject{ { "placement", Query->text() } })
									   .toJson(QJsonDocument::Compact)
									   .toStdString());
			} else {
				PageArgs.emplace_back("--fen");
				PageArgs.push_back(Query->text().toStdString());
			}
			if (Scope->currentData() == "shelf") {
				add_shelf();
			} else if (!Scope->currentData().toString().isEmpty()) {
				PageArgs.push_back("--scope-" + Scope->currentData().toString().toStdString());
				PageArgs.push_back(ScopeUrl->text().toStdString());
			}
			request_page();
		}
		void review_run(bool aUseSelection)
		{
			const auto r = aUseSelection ? selected() : QJsonObject{ };
			if (!r.isEmpty()) {
				Run->setText(r.value("run_id").toString());
			}
			Reviewing = true;
			Cursors   = { QString{ } };
			PageArgs  = { "review", "--run", Run->text().toStdString(), "--limit", "50" };
			// Selecting a hit reviews its representative even beyond the first run page.
			if (!r.isEmpty()) {
				PageArgs.emplace_back("--observation");
				PageArgs.push_back(r.value("representative_observation_id").toString().toStdString());
			}
			request_page();
		}
		/// Why the list is empty, with the next thing worth trying.
		[[nodiscard]] QString no_rows_text() const
		{
			if (Reviewing) {
				return "This run has no observations.";
			}
			const auto mode = Mode->currentData().toString();
			if (mode == "related") {
				return "No indexed position carries this tag.";
			}
			const auto wider = Scope->currentData() == "shelf" ? QStringLiteral("\n\nOther shelves were not searched. Choose All shelves to include them.") : QString{ };
			return (mode == "placement" ? "No indexed video shows this board." : "No indexed video shows this position.\n\nSame pieces only finds more, because it ignores whose move it is.") + wider;
		}
		void complete(const chess_completion& aC)
		{
			set_busy(false);
			if (Outdated && RequestedCommand == "query") {
				renew();
				return;
			}
			if (!aC.Error.empty()) {
				CurrentReview = false;
				// Only a request that writes can leave anyone wondering what it left behind.
				const bool reading = RequestedCommand == "query" || RequestedCommand == "review";
				Status->setText(error_text(aC.Error) + (reading ? "" : " Your indexed positions are unchanged."));
				if (aC.Error == "stale_cursor") {
					Cursors = { QString{ } };
					NextCursor.clear();
				}
				Correct->setEnabled(false);
				Next->setEnabled(false);
				return;
			}
			auto o = QJsonDocument::fromJson(QByteArray::fromStdString(aC.Json)).object();
			if (o.value("schema") == "findinmedia.chess-import.v1") {
				Run->setText(o.value("run_id").toString());
				Cursors = { QString{ } };
				if (RequestedCommand == "import-observations" || (RequestedCommand == "resume" && selected().value("run_id").toString() != Run->text())) {
					Reviewing = true;
					WantedId.clear();
					WantedObservation.clear();
					PageArgs = { "review", "--run", Run->text().toStdString(), "--limit", "50" };
				}
				// Publication can merge or split dwells; preserve the observation under review.
				if (Reviewing && !WantedObservation.isEmpty() && selected().value("run_id").toString() == Run->text()) {
					PageArgs = { "review",
								 "--run",
								 Run->text().toStdString(),
								 "--observation",
								 WantedObservation.toStdString(),
								 "--limit",
								 "50" };
					for (const auto& v : o.value("lineage").toObject().value("mapping").toArray()) {
						const auto mapping = v.toObject();
						if (mapping.value("old").toString() == WantedId && !mapping.value("new").toArray().isEmpty()) {
							WantedId = mapping.value("new").toArray().first().toString();
						}
					}
				}
				if (PageArgs.empty()) {
					Reviewing = true;
					PageArgs  = { "review", "--run", Run->text().toStdString(), "--limit", "50" };
				}
				request_page(true);
				return;
			}
			const auto rows = o.value(Reviewing ? "records" : "hits").toArray();
			if (rows.size() > 50) {
				Status->setText("The index returned more than one page can hold, so nothing was shown. Try again.");
				return;
			}
			Model->apply(rows);
			CurrentReview = Reviewing;
			NextCursor    = o.value("next_cursor").toString();
			int chosen    = -1;
			for (int i = 0; i < Model->rowCount(); ++i) {
				const auto r = Model->at(i);
				if (identity(r) == WantedId || (!WantedObservation.isEmpty() && r.value("representative_observation_id").toString() == WantedObservation)) {
					chosen = i;
					break;
				}
			}
			Results->setCurrentIndex(Model->index(chosen < 0 && Model->rowCount() ? 0 : chosen));
			QString note = Reviewing ? "This shows every recorded observation, including boards too uncertain for a search to return."
									 : "Recognition can be wrong, and a match does not mean the video teaches this position, so check the video. Only indexed videos are searched. A channel or playlist may be partly indexed.";
			if (o.value("review_includes_unpublished").toBool()) {
				note += "\nSome changes here are not published yet. Searches still use the last published version.";
			}
			for (const auto& v : o.value("coverage").toArray()) {
				const auto covered = v.toObject();
				const auto count   = [&covered](const char* aName) { return QLocale().toString(covered.value(aName).toInteger()); };
				note += "\nIndexed here: " + count("observations") + " observations, " + count("unsupported_occurrences") + " boards that could not be read, " + QLocale().toString(covered.value("unprocessed_windows").toArray().size()) + " stretches with nothing recorded.";
				if (covered.value("stale").toBool()) {
					note += " Newer results are waiting to be published.";
				}
				if (covered.contains("extraction")) {
					note += " Only part of the video was read, and recognition is unverified.";
				}
			}
			if (o.value("scope_status") == "missing_indexed_coverage") {
				note += PageArgs.end() != std::ranges::find(PageArgs, "--shelf") ? "\nNo video on this shelf has indexed positions." : "\nNo indexed coverage for this source.";
			}
			Coverage->setText(note);
			Hint->setText(no_rows_text());
			const auto shown   = rows.size() == 1 ? QStringLiteral("1 moment") : QString::number(rows.size()) + " moments";
			const auto message = o.value("message").toString();
			Status->setText(shown + (NextCursor.isEmpty() && Cursors.size() == 1 ? " found." : " on this page.") + (message.isEmpty() ? QString{ } : " " + message) + (Reviewing ? " Corrections: " + QString::number(o.value("correction_count").toInteger()) : ""));
			set_busy(false);
			show_selected();
		}
		void show_selected()
		{
			const auto r = selected();
			if (r.isEmpty()) {
				Details->clear();
				set_busy(Busy);
				return;
			}
			// What it means first, then what was said around it, then the record as it is stored.
			QString text = match_text(r.value("match_class").toString()) + " at " + q(timecode(r.value("anchor_ms").toInteger())) + "\n" + r.value("title").toString() + "\n";
			if (const auto index = Mode->findText(match_text(r.value("match_class").toString())); index >= 0) {
				text += Mode->itemData(index, Qt::ToolTipRole).toString() + "\n";
			}
			if (r.value("evidence_storage").toString() == "positions") {
				text += "\nPositions only. Frames were not kept for this video. To review frames and make corrections, index it in a new library with detailed frame evidence turned on.\n";
			}
			if (const auto cues = r.value("context").toArray(); !cues.isEmpty()) {
				text += "\nCaptions nearby (not checked against the board)\n";
				for (const auto& v : cues) {
					const auto cue = v.toObject();
					text += q(timecode(cue.value("start_ms").toInteger())) + "–" + q(timecode(cue.value("end_ms").toInteger())) + " " + cue.value("text").toString() + "\n";
				}
			}
			text += "\nRecorded evidence\n";
			if (const auto policy = r.value("match_class").toString(); !policy.isEmpty()) {
				text += "Match: " + policy + "\nReason: " + r.value("reason").toString() + "\n";
			}
			const auto p = r.value("position").toObject(), state = p.value("state").toObject();
			for (const auto* f : fields) {
				const auto ev = p.value("evidence").toObject().value(f).toObject();
				text += q(f) + ": " + state_text(state.value(f)) + " [" + ev.value("status").toString() + "; " + ev.value("origin").toString() + "; " + values(ev.value("references").toArray()) + "]\n";
			}
			text += "Orientation: " + p.value("orientation").toString() + "\nUnknown fields: " + values(r.value("unknown_fields").toArray()) + "\nConflicts: " + values(r.value("conflicting_fields").toArray()) + "\nEvidence: " + r.value("confidence_status").toString() + "\nReview reason: " + r.value("review_reason").toString() + "\nBranch: " + r.value("branch_purpose").toString() + " (" + r.value("branch_status").toString() + ") / " + r.value("branch_boundary").toString() + "\nContinuity: " + r.value("continuity").toString() + "\nSource time: " + q(timecode(r.value("anchor_ms").toInteger())) + " ± " + QString::number(r.value("uncertainty_ms").toInteger()) + " ms\nContext: " + r.value("context_status").toString() + "\nInstruction: " + r.value("instruction_status").toString() + "\nSource: " + r.value("canonical_url").toString() + "\n";
			Details->setPlainText(text);
			set_busy(Busy);
		}
		void correction();
	};

	void chess_study::impl::correction()
	{
		const auto row = selected();
		if (row.isEmpty() || !row.contains("base_revision")) {
			return;
		}
		QDialog editor(Window);
		editor.setObjectName("chessCorrection");
		editor.setWindowTitle("Correct retained observation");
		auto* layout = new QVBoxLayout(&editor);
		auto* notice = new QLabel("Enter only values supported by your review. Use ? for unknown; an empty "
								  "castling value means known none. Raw observations are preserved.",
								  &editor);
		notice->setWordWrap(true);
		layout->addWidget(notice);
		auto* form = new QFormLayout;
		form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
		auto                      original = row.value("position").toObject();
		const auto                oldState = original.value("state").toObject();
		std::array<QLineEdit*, 6> edits{ };
		for (std::size_t i = 0; i < fields.size(); ++i) {
			auto* edit = new quiet_field(&editor);
			edits[i]   = edit;
			edit->setObjectName(q(fields[i]));
			edit->setAccessibleName(q(fields[i]));
			edit->setMaxLength(256);
			const auto value = oldState.value(fields[i]);
			edit->setText(value.isNull()        ? "?"
							  : value.isArray() ? values(value.toArray()).remove(", ")
												: state_text(value));
			if (value.isArray() && value.toArray().isEmpty()) {
				edit->clear();
			}
			form->addRow(q(fields[i]), edit);
		}
		auto* orientation = new quiet_combo(&editor);
		orientation->setObjectName("correctionOrientation");
		orientation->setAccessibleName("Reviewed orientation");
		orientation->addItems({ "unknown", "white_bottom", "black_bottom", "conflicted" });
		orientation->setCurrentText(original.value("orientation").toString());
		enable_row_accessibility(orientation->view());
		form->addRow("Orientation", orientation);
		auto *reason = new quiet_field(&editor), *reviewer = new quiet_field(&editor),
			 *evidence = new quiet_field(&editor);
		reason->setObjectName("correctionReason");
		reviewer->setObjectName("correctionReviewer");
		evidence->setObjectName("correctionEvidence");
		reason->setMaxLength(2048);
		reviewer->setMaxLength(256);
		evidence->setMaxLength(128);
		form->addRow("Reason", reason);
		form->addRow("Reviewer", reviewer);
		form->addRow("Evidence reference", evidence);
		layout->addLayout(form);
		auto* errorLabel = new QLabel(&editor);
		errorLabel->setTextFormat(Qt::PlainText);
		errorLabel->setWordWrap(true);
		layout->addWidget(errorLabel);
		auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &editor);
		layout->addWidget(buttons);
		QObject::connect(buttons, &QDialogButtonBox::rejected, &editor, &QDialog::reject);
		QJsonObject corrected;
		QObject::connect(buttons, &QDialogButtonBox::accepted, &editor, [&] {
			try {
				if (reason->text().trimmed().isEmpty() || reviewer->text().trimmed().isEmpty() || evidence->text().trimmed().isEmpty()) {
					throw error("Reason, reviewer and evidence reference are required");
				}
				auto state = oldState, ev = original.value("evidence").toObject();
				for (std::size_t i = 0; i < fields.size(); ++i) {
					const auto value = edits[i]->text().trimmed();
					QJsonValue updated;
					if (value == "?") {
						updated = QJsonValue::Null;
					} else if (i == 2) {
						QJsonArray rights;
						for (auto c : value) {
							rights.push_back(QString(c));
						}
						updated = rights;
					} else if (i >= 4) {
						bool ok{ };
						auto n = value.toLongLong(&ok);
						if (!ok || n < 0 || n > 2147483646) {
							throw error("Invalid move counter; use ? for unknown");
						}
						updated = n;
					} else {
						updated = value;
					}
					if (updated != oldState.value(fields[i])) {
						state.insert(fields[i], updated);
						ev.insert(fields[i],
								  QJsonObject{ { "status", updated.isNull() ? "unknown" : "verified" },
											   { "origin", updated.isNull() ? "" : "manual" },
											   { "references", updated.isNull() ? QJsonArray{ } : QJsonArray{ evidence->text() } } });
					}
				}
				corrected = original;
				corrected.insert("state", state);
				corrected.insert("evidence", ev);
				corrected.insert("orientation", orientation->currentText());
				if (state.value("placement") != oldState.value("placement")) {
					QJsonArray squares;
					if (state.value("placement").isNull()) {
						for (int i = 0; i < 64; ++i) {
							squares.push_back(QJsonValue::Null);
						}
					} else {
						for (char c :
							 chess::parse_placement(state.value("placement").toString().toStdString())) {
							squares.push_back(QString(c));
						}
					}
					corrected.insert("squares", squares);
					corrected.insert("square_conflict", false);
				}
				if (corrected == original) {
					throw error("Change a supported field before saving");
				}
				editor.accept();
			} catch (const std::exception& e) {
				errorLabel->setText(q(e.what()));
			}
		});
		if (editor.exec() != QDialog::Accepted) {
			return;
		}
		// Hydrated classifier candidates are display evidence. The host preserves their
		// immutable references when applying the compact edited position.
		QJsonObject editedPosition;
		for (const auto* field : { "state", "evidence", "squares", "orientation", "animated",
								   "square_conflict", "calibration_accepted" }) {
			editedPosition.insert(field, corrected.value(field));
		}
		QJsonObject event{ { "schema", "findinmedia.chess-correction.v1" },
						   { "run_id", row.value("run_id") },
						   { "target_kind", "observation" },
						   { "target_id", row.value("representative_observation_id") },
						   { "base_revision", row.value("base_revision") },
						   { "changes", QJsonObject{ { "position", editedPosition } } },
						   { "reason", reason->text() },
						   { "reviewer", reviewer->text() },
						   { "evidence_ref", evidence->text() } };
		request(
			{ "correct", "--value", QJsonDocument(event).toJson(QJsonDocument::Compact).toStdString() });
	}
	chess_study::chess_study(host& aHost, QWidget* aParent)
		: QDialog(aParent)
		, Impl(std::make_unique<impl>(this, aHost))
	{ }
	chess_study::~chess_study() = default;
} // namespace fim::qt
