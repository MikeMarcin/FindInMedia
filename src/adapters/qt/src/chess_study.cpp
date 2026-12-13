#include "fim/chess_study.hpp"
#include "fim/accessibility.hpp"
#include "fim/chess.hpp"
#include "fim/chess_service.hpp"
#include "fim/models.hpp"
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
#include <QPushButton>
#include <QSplitter>
#include <QTextEdit>
#include <QVBoxLayout>
#include <array>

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
				if (aRole != Qt::DisplayRole && aRole != Qt::AccessibleTextRole && aRole != Qt::ToolTipRole) {
					return { };
				}
				return q(timecode(r.value("anchor_ms").toInteger())) + " · " + r.value("title").toString() + "\n" + r.value("match_class").toString("Review observation") + " · " + r.value("branch_purpose").toString("unknown") + "\n" + r.value("reason").toString(r.value("review_reason").toString());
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
		QLabel *                                    Status, *Coverage;
		QPushButton *                               Find, *Review, *Refresh, *Previous, *Next, *Open, *Correct, *Cancel;
		std::vector<QPushButton*>                   Commands;
		std::vector<std::string>                    PageArgs;
		std::vector<QString>                        Cursors{ QString{ } };
		QString                                     NextCursor, WantedId, WantedObservation;
		std::string                                 RequestedCommand;
		bool                                        Reviewing{ }, Busy{ }, CurrentReview{ };
		static constexpr std::array<const char*, 6> fields{
			"placement", "side_to_move", "castling", "en_passant", "halfmove_clock", "fullmove_number"
		};

		impl(chess_study* aW, host& aH)
			: Window(aW)
			, Host(aH)
			, Service(aH.data_directory())
		{
			Window->setWindowTitle("Chess study · experimental");
			Window->setObjectName("chessStudy");
			Window->resize(1100, 780);
			auto* layout = new QVBoxLayout(Window);
			auto* notice = new QLabel("Query retained observed boards. Automatic recognition is unqualified. "
									  "A match identifies an observed board; instructional context needs review.",
									  Window);
			notice->setWordWrap(true);
			layout->addWidget(notice);
			auto* form = new QFormLayout;
			form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
			Query = line("chessPosition", "FEN, placement, or declared related tag", 512);
			Query->setPlaceholderText("Paste a position from your existing game workflow");
			form->addRow("&Position / tag", Query);
			Mode = new QComboBox(Window);
			Mode->setObjectName("chessMode");
			Mode->setAccessibleName("Chess match policy");
			Mode->addItem("Exact legal state", "exact");
			Mode->addItem("Six-field FEN identity", "fen-identity");
			Mode->addItem("Placement (hidden state ignored)", "placement");
			Mode->addItem("Related (declared tag only)", "related");
			enable_row_accessibility(Mode->view());
			form->addRow("&Match", Mode);
			auto* scopeRow = new QHBoxLayout;
			Scope          = new QComboBox(Window);
			Scope->setObjectName("chessScope");
			Scope->setAccessibleName("Retained chess source scope");
			Scope->addItem("All retained", "");
			for (const auto* kind : { "video", "playlist", "channel" }) {
				Scope->addItem(q(kind), q(kind));
			}
			enable_row_accessibility(Scope->view());
			ScopeUrl = line("chessScopeUrl", "Retained source URL", 2048);
			ScopeUrl->setPlaceholderText("Video, playlist or channel URL; queries stay offline");
			scopeRow->addWidget(Scope);
			scopeRow->addWidget(ScopeUrl, 1);
			form->addRow("Scope", scopeRow);
			ScopeUrl->setEnabled(false);
			QObject::connect(Scope, &QComboBox::currentIndexChanged, Window,
							 [this] { ScopeUrl->setEnabled(Scope->currentIndex() != 0); });
			Run = line("chessRun", "Retained extraction or import run UUID", 36);
			form->addRow("&Review run", Run);
			layout->addLayout(form);
			auto* actions   = new QHBoxLayout;
			Find            = button("Find position", "chessFind", actions, [this] { search(); });
			Review          = button("Review selected", "chessReview", actions, [this] { review_run(true); });
			auto* reviewAll = button("Review run", "chessReviewRun", actions, [this] { review_run(false); });
			Refresh         = button("Refresh page", "chessRefresh", actions, [this] { request_page(); });
			layout->addLayout(actions);
			auto* tools  = new QHBoxLayout;
			auto* import = button("Import observations…", "chessImport", tools, [this] {
				auto path = QFileDialog::getOpenFileName(Window, "Import retained observations", { },
														 "JSON (*.json)");
				if (!path.isEmpty()) {
					request({ "import-observations", path.toStdString() });
				}
			});
			auto* resume = button("Republish run", "chessResume", tools,
								  [this] { request({ "resume", "--run", Run->text().toStdString() }); });
			auto* intake = button("Source intake…", "chessIntake", tools, [this] {
				auto* dialog = new you_tube_dialog(Host, Host.settings().Values.CaptionLanguage, Window);
				dialog->setAttribute(Qt::WA_DeleteOnClose);
				dialog->show();
			});
			Cancel       = button("Cancel", "chessCancel", tools, [this] {
				Service.cancel();
				CurrentReview = false;
				set_busy(false);
				Status->setText(
					"Cancelled. Published data remains queryable; refresh before correcting.");
				Correct->setEnabled(false);
			});
			Commands     = { Find, Review, reviewAll, Refresh, import, resume, intake };
			layout->addLayout(tools);
			Coverage = new QLabel(
				"Only selected indexed footage is covered. Discovery does not index a whole source.",
				Window);
			Coverage->setObjectName("chessCoverage");
			Coverage->setWordWrap(true);
			Coverage->setTextFormat(Qt::PlainText);
			layout->addWidget(Coverage);
			auto* split = new QSplitter(Window);
			Results     = new QListView(split);
			Results->setObjectName("chessResults");
			Results->setAccessibleName("Observed chess positions and repeated timestamps");
			Model = new occurrence_model(Results);
			Results->setModel(Model);
			Results->setEditTriggers(QAbstractItemView::NoEditTriggers);
			Results->setSelectionMode(QAbstractItemView::SingleSelection);
			Results->setAlternatingRowColors(true);
			enable_row_accessibility(Results);
			Details = new QTextEdit(split);
			Details->setObjectName("chessDetails");
			Details->setAccessibleName("Position evidence, unknown fields, branch and caption context");
			Details->setReadOnly(true);
			split->setSizes({ 470, 570 });
			layout->addWidget(split, 1);
			auto* pages = new QHBoxLayout;
			Previous    = button("Previous page", "chessPrevious", pages, [this] {
				Cursors.pop_back();
				request_page();
			});
			Next        = button("Next page", "chessNext", pages, [this] {
				Cursors.push_back(NextCursor);
				request_page();
			});
			Open        = button("Open at time", "chessOpen", pages, [this] {
				const auto r = selected();
				Host.open_source(r.value("playback_uri").toString().toStdString(),
								 r.value("anchor_ms").toInteger());
			});
			Correct     = button("Correct selected…", "chessCorrect", pages, [this] { correction(); });
			layout->addLayout(pages);
			Status = new QLabel("Enter a position or review a retained run.", Window);
			Status->setObjectName("chessStatus");
			Status->setTextFormat(Qt::PlainText);
			Status->setWordWrap(true);
			layout->addWidget(Status);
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
			set_busy(false);
			Query->setFocus();
		}
		QLineEdit* line(const char* aName, const char* aAccessible, int aCap)
		{
			auto* v = new QLineEdit(Window);
			v->setObjectName(aName);
			v->setAccessibleName(aAccessible);
			v->setMaxLength(aCap);
			return v;
		}
		template <class F>
		QPushButton* button(const char* aText, const char* aName, QHBoxLayout* aLayout, F aAction)
		{
			auto* v = new QPushButton(aText, Window);
			v->setObjectName(aName);
			v->setAccessibleName(aText);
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
			Previous->setEnabled(!aValue && Cursors.size() > 1);
			Next->setEnabled(!aValue && !NextCursor.isEmpty());
			Open->setEnabled(!aValue && !selected().isEmpty() && !selected().value("playback_uri").toString().isEmpty());
			const bool compact = selected().value("evidence_storage").toString() == "positions";
			Review->setEnabled(!aValue && !compact);
			Review->setToolTip(compact ? "Frame data was not retained for this position." : "");
			Correct->setEnabled(!aValue && Reviewing && CurrentReview && selected().contains("base_revision"));
			Refresh->setEnabled(!aValue && !PageArgs.empty());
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
			Status->setText("Working…");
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
			if (!Scope->currentData().toString().isEmpty()) {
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
		void complete(const chess_completion& aC)
		{
			set_busy(false);
			if (!aC.Error.empty()) {
				CurrentReview = false;
				Status->setText(q(aC.Error) + ". Published data is preserved. Refresh from the first "
											  "page if the cursor is stale.");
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
				Status->setText("Rejected an oversized result page.");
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
			QString warning = Reviewing ? "Review includes retained observations; unsupported boards "
										  "may be absent from queries."
										: "Selected indexed footage only; retained membership does not "
										  "imply whole-source coverage.";
			if (o.value("review_includes_unpublished").toBool()) {
				warning += "\nReview contains unpublished changes. Queries use the last published generation.";
			}
			for (const auto& v : o.value("coverage").toArray()) {
				const auto covered = v.toObject();
				warning += "\nSelected footage: " + QString::number(covered.value("observations").toInteger()) + " retained observations; " + QString::number(covered.value("unsupported_occurrences").toInteger()) + " unsupported occurrences; " + QString::number(covered.value("unprocessed_windows").toArray().size()) + " windows without retained observations";
				if (covered.value("stale").toBool()) {
					warning += "; staging differs from published generation";
				}
				if (covered.contains("extraction")) {
					warning += "; extraction coverage is partial and recognition unqualified";
				}
			}
			if (o.value("scope_status") == "missing_indexed_coverage") {
				warning += "\nNo indexed coverage for this scope.";
			}
			Coverage->setText(warning);
			Status->setText(
				QString::number(rows.size()) + " rows on this page. " + o.value("message").toString() + (Reviewing ? " Corrections: " + QString::number(o.value("correction_count").toInteger()) : ""));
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
			QString text = r.value("match_class").toString("Review observation") + "\n" + r.value("reason").toString() + "\n";
			if (r.value("evidence_storage").toString() == "positions") {
				text += "Positions only. For frame review and corrections, index the source in a new library with detailed frame evidence enabled.\n";
			}
			const auto p = r.value("position").toObject(), state = p.value("state").toObject();
			for (const auto* f : fields) {
				const auto ev = p.value("evidence").toObject().value(f).toObject();
				text += q(f) + ": " + state_text(state.value(f)) + " [" + ev.value("status").toString() + "; " + ev.value("origin").toString() + "; " + values(ev.value("references").toArray()) + "]\n";
			}
			text += "Orientation: " + p.value("orientation").toString() + "\nUnknown fields: " + values(r.value("unknown_fields").toArray()) + "\nConflicts: " + values(r.value("conflicting_fields").toArray()) + "\nEvidence: " + r.value("confidence_status").toString() + "\nReview reason: " + r.value("review_reason").toString() + "\nBranch: " + r.value("branch_purpose").toString() + " (" + r.value("branch_status").toString() + ") / " + r.value("branch_boundary").toString() + "\nContinuity: " + r.value("continuity").toString() + "\nSource time: " + q(timecode(r.value("anchor_ms").toInteger())) + " ± " + QString::number(r.value("uncertainty_ms").toInteger()) + " ms\nContext: " + r.value("context_status").toString() + "\nInstruction: " + r.value("instruction_status").toString() + "\nSource: " + r.value("canonical_url").toString() + "\n";
			for (const auto& v : r.value("context").toArray()) {
				const auto cue = v.toObject();
				text += "\n" + q(timecode(cue.value("start_ms").toInteger())) + "–" + q(timecode(cue.value("end_ms").toInteger())) + " " + cue.value("text").toString();
			}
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
			auto* edit = new QLineEdit(&editor);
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
		auto* orientation = new QComboBox(&editor);
		orientation->setObjectName("correctionOrientation");
		orientation->setAccessibleName("Reviewed orientation");
		orientation->addItems({ "unknown", "white_bottom", "black_bottom", "conflicted" });
		orientation->setCurrentText(original.value("orientation").toString());
		enable_row_accessibility(orientation->view());
		form->addRow("Orientation", orientation);
		auto *reason = new QLineEdit(&editor), *reviewer = new QLineEdit(&editor),
			 *evidence = new QLineEdit(&editor);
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
