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
QString identity(const QJsonObject &row) {
    return row.value("occurrence_id").toString();
}
QString values(const QJsonArray &array) {
    QStringList out;
    for (const auto &v : array)
        out << v.toString();
    return out.join(", ");
}
QString state_text(const QJsonValue &v) {
    if (v.isNull() || v.isUndefined())
        return "unknown";
    if (v.isArray())
        return v.toArray().isEmpty() ? "none" : values(v.toArray());
    return v.isString() ? v.toString() : QString::number(v.toInteger());
}
class OccurrenceModel final : public QAbstractListModel {
  public:
    explicit OccurrenceModel(QObject *parent) : QAbstractListModel(parent) {}
    QJsonArray rows;
    int rowCount(const QModelIndex &p = {}) const override {
        return p.isValid() ? 0 : static_cast<int>(rows.size());
    }
    QJsonObject at(int i) const {
        return i >= 0 && i < rows.size() ? rows[i].toObject() : QJsonObject{};
    }
    QVariant data(const QModelIndex &i, int role) const override {
        if (!i.isValid() || i.row() >= rows.size())
            return {};
        const auto r = at(i.row());
        if (role == Qt::UserRole)
            return identity(r);
        if (role != Qt::DisplayRole && role != Qt::AccessibleTextRole && role != Qt::ToolTipRole)
            return {};
        return q(timecode(r.value("anchor_ms").toInteger())) + " · " + r.value("title").toString() +
               "\n" + r.value("match_class").toString("Review observation") + " · " +
               r.value("branch_purpose").toString("unknown") + "\n" +
               r.value("reason").toString(r.value("review_reason").toString());
    }
    void apply(QJsonArray next) {
        // Bounded incremental reconciliation keeps persistent indexes attached to occurrences.
        for (qsizetype i = 0; i < next.size(); ++i) {
            qsizetype from = i;
            while (from < rows.size() &&
                   identity(rows[from].toObject()) != identity(next[i].toObject()))
                ++from;
            if (from == rows.size()) {
                beginInsertRows({}, static_cast<int>(i), static_cast<int>(i));
                rows.insert(i, next[i]);
                endInsertRows();
            } else if (from != i) {
                beginMoveRows({}, static_cast<int>(from), static_cast<int>(from), {},
                              static_cast<int>(i));
                const auto row = rows.takeAt(from);
                rows.insert(i, row);
                endMoveRows();
            }
            if (rows[i] != next[i]) {
                rows[i] = next[i];
                emit dataChanged(index(static_cast<int>(i)), index(static_cast<int>(i)));
            }
        }
        if (rows.size() > next.size()) {
            beginRemoveRows({}, static_cast<int>(next.size()), static_cast<int>(rows.size() - 1));
            while (rows.size() > next.size())
                rows.removeLast();
            endRemoveRows();
        }
    }
};
} // namespace
struct ChessStudy::Impl {
    ChessStudy *window;
    Host &host;
    ChessService service;
    OccurrenceModel *model;
    QLineEdit *query, *scope_url, *run;
    QComboBox *mode, *scope;
    QListView *results;
    QTextEdit *details;
    QLabel *status, *coverage;
    QPushButton *find, *review, *refresh, *previous, *next, *open, *correct, *cancel;
    std::vector<QPushButton *> commands;
    std::vector<std::string> page_args;
    std::vector<QString> cursors{QString{}};
    QString next_cursor, wanted_id, wanted_observation;
    std::string requested_command;
    bool reviewing{}, busy{}, current_review{};
    static constexpr std::array<const char *, 6> fields{
        "placement", "side_to_move", "castling", "en_passant", "halfmove_clock", "fullmove_number"};

    Impl(ChessStudy *w, Host &h) : window(w), host(h), service(h.data_directory()) {
        window->setWindowTitle("Chess study · experimental");
        window->setObjectName("chessStudy");
        window->resize(1100, 780);
        auto *layout = new QVBoxLayout(window);
        auto *notice =
            new QLabel("Query retained observed boards. Automatic recognition is unqualified. "
                       "A match identifies an observed board; instructional context needs review.",
                       window);
        notice->setWordWrap(true);
        layout->addWidget(notice);
        auto *form = new QFormLayout;
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        query = line("chessPosition", "FEN, placement, or declared related tag", 512);
        query->setPlaceholderText("Paste a position from your existing game workflow");
        form->addRow("&Position / tag", query);
        mode = new QComboBox(window);
        mode->setObjectName("chessMode");
        mode->setAccessibleName("Chess match policy");
        mode->addItem("Exact legal state", "exact");
        mode->addItem("Six-field FEN identity", "fen-identity");
        mode->addItem("Placement (hidden state ignored)", "placement");
        mode->addItem("Related (declared tag only)", "related");
        enable_row_accessibility(mode->view());
        form->addRow("&Match", mode);
        auto *scope_row = new QHBoxLayout;
        scope = new QComboBox(window);
        scope->setObjectName("chessScope");
        scope->setAccessibleName("Retained chess source scope");
        scope->addItem("All retained", "");
        for (const auto *kind : {"video", "playlist", "channel"})
            scope->addItem(q(kind), q(kind));
        enable_row_accessibility(scope->view());
        scope_url = line("chessScopeUrl", "Retained source URL", 2048);
        scope_url->setPlaceholderText("Video, playlist or channel URL; queries stay offline");
        scope_row->addWidget(scope);
        scope_row->addWidget(scope_url, 1);
        form->addRow("Scope", scope_row);
        scope_url->setEnabled(false);
        QObject::connect(scope, &QComboBox::currentIndexChanged, window,
                         [this] { scope_url->setEnabled(scope->currentIndex() != 0); });
        run = line("chessRun", "Retained extraction or import run UUID", 36);
        form->addRow("&Review run", run);
        layout->addLayout(form);
        auto *actions = new QHBoxLayout;
        find = button("Find position", "chessFind", actions, [this] { search(); });
        review = button("Review selected", "chessReview", actions, [this] { review_run(true); });
        auto *review_all =
            button("Review run", "chessReviewRun", actions, [this] { review_run(false); });
        refresh = button("Refresh page", "chessRefresh", actions, [this] { request_page(); });
        layout->addLayout(actions);
        auto *tools = new QHBoxLayout;
        auto *import = button("Import observations…", "chessImport", tools, [this] {
            auto path = QFileDialog::getOpenFileName(window, "Import retained observations", {},
                                                     "JSON (*.json)");
            if (!path.isEmpty())
                request({"import-observations", path.toStdString()});
        });
        auto *resume = button("Republish run", "chessResume", tools,
                              [this] { request({"resume", "--run", run->text().toStdString()}); });
        auto *intake = button("Source intake…", "chessIntake", tools, [this] {
            auto *dialog = new YouTubeDialog(host, host.settings().values.caption_language, window);
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            dialog->show();
        });
        cancel = button("Cancel", "chessCancel", tools, [this] {
            service.cancel();
            current_review = false;
            set_busy(false);
            status->setText(
                "Cancelled. Published data remains queryable; refresh before correcting.");
            correct->setEnabled(false);
        });
        commands = {find, review, review_all, refresh, import, resume, intake};
        layout->addLayout(tools);
        coverage = new QLabel(
            "Only selected indexed footage is covered. Discovery does not index a whole source.",
            window);
        coverage->setObjectName("chessCoverage");
        coverage->setWordWrap(true);
        coverage->setTextFormat(Qt::PlainText);
        layout->addWidget(coverage);
        auto *split = new QSplitter(window);
        results = new QListView(split);
        results->setObjectName("chessResults");
        results->setAccessibleName("Observed chess positions and repeated timestamps");
        model = new OccurrenceModel(results);
        results->setModel(model);
        results->setEditTriggers(QAbstractItemView::NoEditTriggers);
        results->setSelectionMode(QAbstractItemView::SingleSelection);
        results->setAlternatingRowColors(true);
        enable_row_accessibility(results);
        details = new QTextEdit(split);
        details->setObjectName("chessDetails");
        details->setAccessibleName("Position evidence, unknown fields, branch and caption context");
        details->setReadOnly(true);
        split->setSizes({470, 570});
        layout->addWidget(split, 1);
        auto *pages = new QHBoxLayout;
        previous = button("Previous page", "chessPrevious", pages, [this] {
            cursors.pop_back();
            request_page();
        });
        next = button("Next page", "chessNext", pages, [this] {
            cursors.push_back(next_cursor);
            request_page();
        });
        open = button("Open at time", "chessOpen", pages, [this] {
            const auto r = selected();
            host.open_source(r.value("playback_uri").toString().toStdString(),
                             r.value("anchor_ms").toInteger());
        });
        correct = button("Correct selected…", "chessCorrect", pages, [this] { correction(); });
        layout->addLayout(pages);
        status = new QLabel("Enter a position or review a retained run.", window);
        status->setObjectName("chessStatus");
        status->setTextFormat(Qt::PlainText);
        status->setWordWrap(true);
        layout->addWidget(status);
        QObject::connect(query, &QLineEdit::returnPressed, window, [this] {
            if (!busy)
                search();
        });
        QObject::connect(results->selectionModel(), &QItemSelectionModel::currentChanged, window,
                         [this] { show_selected(); });
        QObject::connect(results, &QListView::activated, window, [this] {
            if (!busy)
                open->click();
        });
        QObject::connect(&service, &ChessService::completed, window,
                         [this](const auto &c) { complete(c); });
        QObject::connect(&host, &Host::operation_changed, window,
                         [this](const auto &p) { status->setText(q(p.message)); });
        set_busy(false);
        query->setFocus();
    }
    QLineEdit *line(const char *name, const char *accessible, int cap) {
        auto *v = new QLineEdit(window);
        v->setObjectName(name);
        v->setAccessibleName(accessible);
        v->setMaxLength(cap);
        return v;
    }
    template <class F>
    QPushButton *button(const char *text, const char *name, QHBoxLayout *layout, F action) {
        auto *v = new QPushButton(text, window);
        v->setObjectName(name);
        v->setAccessibleName(text);
        layout->addWidget(v);
        QObject::connect(v, &QPushButton::clicked, window, action);
        return v;
    }
    QJsonObject selected() const {
        return model->at(results->currentIndex().row());
    }
    void remember() {
        auto r = selected();
        if (!r.isEmpty()) {
            wanted_id = identity(r);
            wanted_observation = r.value("representative_observation_id").toString();
        }
    }
    void set_busy(bool value) {
        busy = value;
        for (auto *b : commands)
            b->setEnabled(!value);
        cancel->setEnabled(value);
        previous->setEnabled(!value && cursors.size() > 1);
        next->setEnabled(!value && !next_cursor.isEmpty());
        open->setEnabled(!value && !selected().isEmpty() &&
                         !selected().value("playback_uri").toString().isEmpty());
        correct->setEnabled(!value && reviewing && current_review &&
                            selected().contains("base_revision"));
        refresh->setEnabled(!value && !page_args.empty());
    }
    void request(std::vector<std::string> args, bool keep_identity = false) {
        if (busy)
            return;
        if (!keep_identity)
            remember();
        requested_command = args.empty() ? std::string{} : args.front();
        set_busy(true);
        status->setText("Working…");
        service.request(std::move(args));
    }
    void request_page(bool keep_identity = false) {
        if (page_args.empty())
            return;
        auto args = page_args;
        if (!cursors.back().isEmpty()) {
            args.push_back("--cursor");
            args.push_back(cursors.back().toStdString());
        }
        request(std::move(args), keep_identity);
    }
    void search() {
        reviewing = false;
        cursors = {QString{}};
        page_args = {"query", "--mode", mode->currentData().toString().toStdString(), "--limit",
                     "50"};
        if (mode->currentData() == "related") {
            page_args.push_back("--tag");
            page_args.push_back(query->text().toStdString());
        } else if (mode->currentData() == "placement" && !query->text().contains(' ')) {
            page_args.push_back("--position-value");
            page_args.push_back(QJsonDocument(QJsonObject{{"placement", query->text()}})
                                    .toJson(QJsonDocument::Compact)
                                    .toStdString());
        } else {
            page_args.push_back("--fen");
            page_args.push_back(query->text().toStdString());
        }
        if (!scope->currentData().toString().isEmpty()) {
            page_args.push_back("--scope-" + scope->currentData().toString().toStdString());
            page_args.push_back(scope_url->text().toStdString());
        }
        request_page();
    }
    void review_run(bool use_selection) {
        const auto r = use_selection ? selected() : QJsonObject{};
        if (!r.isEmpty())
            run->setText(r.value("run_id").toString());
        reviewing = true;
        cursors = {QString{}};
        page_args = {"review", "--run", run->text().toStdString(), "--limit", "50"};
        // Selecting a hit reviews its representative even beyond the first run page.
        if (!r.isEmpty()) {
            page_args.push_back("--observation");
            page_args.push_back(r.value("representative_observation_id").toString().toStdString());
        }
        request_page();
    }
    void complete(const ChessCompletion &c) {
        set_busy(false);
        if (!c.error.empty()) {
            current_review = false;
            status->setText(q(c.error) + ". Published data is preserved. Refresh from the first "
                                         "page if the cursor is stale.");
            if (c.error == "stale_cursor") {
                cursors = {QString{}};
                next_cursor.clear();
            }
            correct->setEnabled(false);
            next->setEnabled(false);
            return;
        }
        auto o = QJsonDocument::fromJson(QByteArray::fromStdString(c.json)).object();
        if (o.value("schema") == "findinmedia.chess-import.v1") {
            run->setText(o.value("run_id").toString());
            cursors = {QString{}};
            if (requested_command == "import-observations" ||
                (requested_command == "resume" &&
                 selected().value("run_id").toString() != run->text())) {
                reviewing = true;
                wanted_id.clear();
                wanted_observation.clear();
                page_args = {"review", "--run", run->text().toStdString(), "--limit", "50"};
            }
            // Publication can merge or split dwells; preserve the observation under review.
            if (reviewing && !wanted_observation.isEmpty() &&
                selected().value("run_id").toString() == run->text()) {
                page_args = {"review",
                             "--run",
                             run->text().toStdString(),
                             "--observation",
                             wanted_observation.toStdString(),
                             "--limit",
                             "50"};
                for (const auto &v : o.value("lineage").toObject().value("mapping").toArray()) {
                    const auto mapping = v.toObject();
                    if (mapping.value("old").toString() == wanted_id &&
                        !mapping.value("new").toArray().isEmpty())
                        wanted_id = mapping.value("new").toArray().first().toString();
                }
            }
            if (page_args.empty()) {
                reviewing = true;
                page_args = {"review", "--run", run->text().toStdString(), "--limit", "50"};
            }
            request_page(true);
            return;
        }
        const auto rows = o.value(reviewing ? "records" : "hits").toArray();
        if (rows.size() > 50) {
            status->setText("Rejected an oversized result page.");
            return;
        }
        model->apply(rows);
        current_review = reviewing;
        next_cursor = o.value("next_cursor").toString();
        int chosen = -1;
        for (int i = 0; i < model->rowCount(); ++i) {
            const auto r = model->at(i);
            if (identity(r) == wanted_id ||
                r.value("representative_observation_id").toString() == wanted_observation) {
                chosen = i;
                break;
            }
        }
        results->setCurrentIndex(model->index(chosen < 0 && model->rowCount() ? 0 : chosen));
        QString warning = reviewing ? "Review includes retained observations; unsupported boards "
                                      "may be absent from queries."
                                    : "Selected indexed footage only; retained membership does not "
                                      "imply whole-source coverage.";
        if (o.value("review_includes_unpublished").toBool())
            warning +=
                "\nReview contains unpublished changes. Queries use the last published generation.";
        for (const auto &v : o.value("coverage").toArray()) {
            const auto covered = v.toObject();
            warning += "\nSelected footage: " +
                       QString::number(covered.value("observations").toInteger()) +
                       " retained observations; " +
                       QString::number(covered.value("unsupported_occurrences").toInteger()) +
                       " unsupported occurrences; " +
                       QString::number(covered.value("unprocessed_windows").toArray().size()) +
                       " windows without retained observations";
            if (covered.value("stale").toBool())
                warning += "; staging differs from published generation";
            if (covered.contains("extraction"))
                warning += "; extraction coverage is partial and recognition unqualified";
        }
        if (o.value("scope_status") == "missing_indexed_coverage")
            warning += "\nNo indexed coverage for this scope.";
        coverage->setText(warning);
        status->setText(
            QString::number(rows.size()) + " rows on this page. " + o.value("message").toString() +
            (reviewing ? " Corrections: " + QString::number(o.value("correction_count").toInteger())
                       : ""));
        set_busy(false);
        show_selected();
    }
    void show_selected() {
        const auto r = selected();
        if (r.isEmpty()) {
            details->clear();
            set_busy(busy);
            return;
        }
        QString text = r.value("match_class").toString("Review observation") + "\n" +
                       r.value("reason").toString() + "\n";
        const auto p = r.value("position").toObject(), state = p.value("state").toObject();
        for (const auto *f : fields) {
            const auto ev = p.value("evidence").toObject().value(f).toObject();
            text += q(f) + ": " + state_text(state.value(f)) + " [" +
                    ev.value("status").toString() + "; " + ev.value("origin").toString() + "; " +
                    values(ev.value("references").toArray()) + "]\n";
        }
        text += "Orientation: " + p.value("orientation").toString() +
                "\nUnknown fields: " + values(r.value("unknown_fields").toArray()) +
                "\nConflicts: " + values(r.value("conflicting_fields").toArray()) +
                "\nEvidence: " + r.value("confidence_status").toString() +
                "\nReview reason: " + r.value("review_reason").toString() +
                "\nBranch: " + r.value("branch_purpose").toString() + " (" +
                r.value("branch_status").toString() + ") / " +
                r.value("branch_boundary").toString() +
                "\nContinuity: " + r.value("continuity").toString() +
                "\nSource time: " + q(timecode(r.value("anchor_ms").toInteger())) + " ± " +
                QString::number(r.value("uncertainty_ms").toInteger()) +
                " ms\nContext: " + r.value("context_status").toString() +
                "\nInstruction: " + r.value("instruction_status").toString() +
                "\nSource: " + r.value("canonical_url").toString() + "\n";
        for (const auto &v : r.value("context").toArray()) {
            const auto cue = v.toObject();
            text += "\n" + q(timecode(cue.value("start_ms").toInteger())) + "–" +
                    q(timecode(cue.value("end_ms").toInteger())) + " " +
                    cue.value("text").toString();
        }
        details->setPlainText(text);
        set_busy(busy);
    }
    void correction();
};

void ChessStudy::Impl::correction() {
    const auto row = selected();
    if (row.isEmpty() || !row.contains("base_revision"))
        return;
    QDialog editor(window);
    editor.setObjectName("chessCorrection");
    editor.setWindowTitle("Correct retained observation");
    auto *layout = new QVBoxLayout(&editor);
    auto *notice =
        new QLabel("Enter only values supported by your review. Use ? for unknown; an empty "
                   "castling value means known none. Raw observations are preserved.",
                   &editor);
    notice->setWordWrap(true);
    layout->addWidget(notice);
    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    auto original = row.value("position").toObject();
    const auto old_state = original.value("state").toObject();
    std::array<QLineEdit *, 6> edits{};
    for (std::size_t i = 0; i < fields.size(); ++i) {
        auto *edit = new QLineEdit(&editor);
        edits[i] = edit;
        edit->setObjectName(q(fields[i]));
        edit->setAccessibleName(q(fields[i]));
        edit->setMaxLength(256);
        const auto value = old_state.value(fields[i]);
        edit->setText(value.isNull()    ? "?"
                      : value.isArray() ? values(value.toArray()).remove(", ")
                                        : state_text(value));
        if (value.isArray() && value.toArray().isEmpty())
            edit->clear();
        form->addRow(q(fields[i]), edit);
    }
    auto *orientation = new QComboBox(&editor);
    orientation->setObjectName("correctionOrientation");
    orientation->setAccessibleName("Reviewed orientation");
    orientation->addItems({"unknown", "white_bottom", "black_bottom", "conflicted"});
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
    auto *error = new QLabel(&editor);
    error->setTextFormat(Qt::PlainText);
    error->setWordWrap(true);
    layout->addWidget(error);
    auto *buttons =
        new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &editor);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &editor, &QDialog::reject);
    QJsonObject corrected;
    QObject::connect(buttons, &QDialogButtonBox::accepted, &editor, [&] {
        try {
            if (reason->text().trimmed().isEmpty() || reviewer->text().trimmed().isEmpty() ||
                evidence->text().trimmed().isEmpty())
                throw Error("Reason, reviewer and evidence reference are required");
            auto state = old_state, ev = original.value("evidence").toObject();
            for (std::size_t i = 0; i < fields.size(); ++i) {
                const auto value = edits[i]->text().trimmed();
                QJsonValue updated;
                if (value == "?")
                    updated = QJsonValue::Null;
                else if (i == 2) {
                    QJsonArray rights;
                    for (auto c : value)
                        rights.push_back(QString(c));
                    updated = rights;
                } else if (i >= 4) {
                    bool ok{};
                    auto n = value.toLongLong(&ok);
                    if (!ok || n < 0 || n > 2147483646)
                        throw Error("Invalid move counter; use ? for unknown");
                    updated = n;
                } else
                    updated = value;
                if (updated != old_state.value(fields[i])) {
                    state.insert(fields[i], updated);
                    ev.insert(fields[i],
                              QJsonObject{{"status", updated.isNull() ? "unknown" : "verified"},
                                          {"origin", updated.isNull() ? "" : "manual"},
                                          {"references", updated.isNull()
                                                             ? QJsonArray{}
                                                             : QJsonArray{evidence->text()}}});
                }
            }
            corrected = original;
            corrected.insert("state", state);
            corrected.insert("evidence", ev);
            corrected.insert("orientation", orientation->currentText());
            if (state.value("placement") != old_state.value("placement")) {
                QJsonArray squares;
                if (state.value("placement").isNull())
                    for (int i = 0; i < 64; ++i)
                        squares.push_back(QJsonValue::Null);
                else
                    for (char c :
                         chess::parse_placement(state.value("placement").toString().toStdString()))
                        squares.push_back(QString(c));
                corrected.insert("squares", squares);
                corrected.insert("square_conflict", false);
            }
            if (corrected == original)
                throw Error("Change a supported field before saving");
            editor.accept();
        } catch (const std::exception &e) {
            error->setText(q(e.what()));
        }
    });
    if (editor.exec() != QDialog::Accepted)
        return;
    // Hydrated classifier candidates are display evidence. The host preserves their
    // immutable references when applying the compact edited position.
    QJsonObject edited_position;
    for (const auto *field : {"state", "evidence", "squares", "orientation", "animated",
                              "square_conflict", "calibration_accepted"})
        edited_position.insert(field, corrected.value(field));
    QJsonObject event{{"schema", "findinmedia.chess-correction.v1"},
                      {"run_id", row.value("run_id")},
                      {"target_kind", "observation"},
                      {"target_id", row.value("representative_observation_id")},
                      {"base_revision", row.value("base_revision")},
                      {"changes", QJsonObject{{"position", edited_position}}},
                      {"reason", reason->text()},
                      {"reviewer", reviewer->text()},
                      {"evidence_ref", evidence->text()}};
    request(
        {"correct", "--value", QJsonDocument(event).toJson(QJsonDocument::Compact).toStdString()});
}
ChessStudy::ChessStudy(Host &host, QWidget *parent)
    : QDialog(parent), impl_(std::make_unique<Impl>(this, host)) {}
ChessStudy::~ChessStudy() = default;
} // namespace fim::qt
