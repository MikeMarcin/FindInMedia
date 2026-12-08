#include "fim/window.hpp"
#include "fim/accessibility.hpp"
#include "fim/chess_study.hpp"
#include "fim/models.hpp"
#include "fim/settings_window.hpp"
#include "fim/youtube_dialog.hpp"

#include <QAccessible>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyledItemDelegate>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>

namespace fim::qt {
namespace {
class HitDelegate final : public QStyledItemDelegate {
  public:
    explicit HitDelegate(QObject *parent) : QStyledItemDelegate(parent) {}
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const override {
        return {360, option.fontMetrics.height() * 5 + 24};
    }
    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override {
        auto opt = option;
        initStyleOption(&opt, index);
        opt.text.clear();
        const auto *style = opt.widget ? opt.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);
        const auto *model = dynamic_cast<const ResultModel *>(index.model());
        const auto *hit = model ? model->at(index.row()) : nullptr;
        if (!hit)
            return;
        painter->save();
        painter->setClipRect(opt.rect);
        painter->setPen(opt.palette.color(
            opt.state & QStyle::State_Selected ? QPalette::HighlightedText : QPalette::Text));
        auto heading_font = opt.font;
        heading_font.setBold(true);
        painter->setFont(heading_font);
        auto content = opt.rect.adjusted(12, 8, -12, -8);
        const auto badge =
            hit->match_class == MatchClass::exact
                ? QString{}
                : "  [" + q(match_class_name(hit->match_class)) + ": " + q(hit->matched_term) + "]";
        const auto heading = q(timecode(hit->start_ms)) + badge + "   " + q(hit->title);
        painter->drawText(
            content.adjusted(0, 0, 0, -content.height() + opt.fontMetrics.height() + 3),
            Qt::AlignLeft | Qt::AlignVCenter,
            QFontMetrics(heading_font).elidedText(heading, Qt::ElideRight, content.width()));
        painter->setFont(opt.font);
        const auto full = q(hit->text);
        const auto before = q(std::string_view(hit->text).substr(
            0, static_cast<std::size_t>(std::max(0, hit->match_begin))));
        const auto start = std::max<qsizetype>(0, before.size() - 160);
        auto excerpt = full.mid(start, 700);
        if (start > 0)
            excerpt.prepend("… ");
        if (start + 700 < full.size())
            excerpt.append(" …");
        painter->drawText(content.adjusted(0, opt.fontMetrics.height() + 9, 0, 0),
                          Qt::AlignTop | Qt::TextWordWrap, excerpt);
        painter->restore();
    }
};
QLabel *label(QString text, QWidget *parent, bool heading = false) {
    auto *result = new QLabel(std::move(text), parent);
    result->setTextFormat(Qt::PlainText);
    if (heading) {
        auto font = result->font();
        font.setBold(true);
        result->setFont(font);
    }
    return result;
}
} // namespace
struct Window::Impl {
    Window *window;
    Host &host;
    MediaModel *media_model;
    ResultModel *result_model;
    CueModel *cue_model;
    QListView *library;
    QListView *results;
    QTableView *transcript;
    QLineEdit *query;
    QComboBox *mode;
    QCheckBox *caption_variants;
    QLabel *variant_reason;
    QComboBox *source_scopes;
    QPushButton *previous_collections;
    QPushButton *next_collections;
    std::string source_scope;
    QTimer *debounce;
    QLabel *scope_label;
    QLabel *result_label;
    QLabel *library_label;
    QLabel *context_title;
    QLabel *context_meta;
    QLabel *status;
    QStackedWidget *result_stack;
    QLabel *empty;
    QPushButton *open;
    QPushButton *export_button;
    QPushButton *earlier;
    QPushButton *later;
    QPushButton *previous_library;
    QPushButton *next_library;
    QProgressBar *progress;
    QPushButton *cancel;
    QAction *import_action;
    QAction *youtube_action;
    QAction *export_action;
    ContextProjection context;
    MediaId scope{};
    std::size_t library_offset{};
    std::int64_t library_total{};
    bool applying{};
    bool operation_error{};
    Settings preferences;
    bool preferences_ready{};
    QPointer<SettingsWindow> settings_window;
    QPointer<ChessStudy> chess_window;

    Impl(Window *w, Host &h) : window(w), host(h) {
        window->setWindowTitle("FindInMedia");
        window->resize(1240, 800);
        window->setMinimumSize(800, 540);
        media_model = new MediaModel(window);
        result_model = new ResultModel(window);
        cue_model = new CueModel(window);
        auto *root = new QWidget(window);
        auto *root_layout = new QVBoxLayout(root);
        root_layout->setContentsMargins(16, 12, 16, 12);
        auto *title = label("Find the moment.", root, true);
        auto title_font = title->font();
        title_font.setPointSizeF(title_font.pointSizeF() + 6);
        title->setFont(title_font);
        root_layout->addWidget(title);
        root_layout->addWidget(label("Search the words spoken in your media.", root));
        auto *search_row = new QHBoxLayout;
        query = new QLineEdit(root);
        query->setObjectName("search");
        query->setAccessibleName("Search spoken words");
        query->setPlaceholderText("A word, an idea, a phrase…");
        query->setClearButtonEnabled(true);
        query->setMaxLength(512);
        query->setMinimumHeight(38);
        mode = new QComboBox(root);
        mode->setObjectName("searchMode");
        mode->setAccessibleName("Search matching mode");
        mode->addItems({"All words", "Exact phrase", "Any word"});
        enable_row_accessibility(mode->view());
        auto *search = new QPushButton("Search", root);
        search->setAccessibleName("Run search");
        search_row->addWidget(query, 1);
        search_row->addWidget(mode);
        search_row->addWidget(search);
        root_layout->addLayout(search_row);
        auto *variant_row = new QHBoxLayout;
        caption_variants = new QCheckBox("&Include caption variants", root);
        caption_variants->setObjectName("captionVariants");
        caption_variants->setAccessibleName("Include caption variants");
        variant_reason = label("", root);
        variant_reason->setObjectName("captionVariantsReason");
        variant_row->addWidget(caption_variants);
        variant_row->addWidget(variant_reason, 1);
        root_layout->addLayout(variant_row);
        update_variant_eligibility();
        auto *splitter = new QSplitter(Qt::Horizontal, root);
        root_layout->addWidget(splitter, 1);
        auto *left = new QWidget(splitter);
        auto *left_layout = new QVBoxLayout(left);
        left_layout->setContentsMargins(0, 6, 10, 0);
        library_label = label("Library", left, true);
        left_layout->addWidget(library_label);
        auto *all = new QPushButton("All media", left);
        all->setObjectName("allMedia");
        left_layout->addWidget(all);
        source_scopes = new QComboBox(left);
        source_scopes->setObjectName("sourceScopes");
        source_scopes->setAccessibleName("Retained YouTube source scope");
        source_scopes->addItem("All sources", QString{});
        enable_row_accessibility(source_scopes->view());
        left_layout->addWidget(source_scopes);
        auto *collection_pages = new QHBoxLayout;
        previous_collections = new QPushButton("Previous sources", left);
        next_collections = new QPushButton("More sources", left);
        collection_pages->addWidget(previous_collections);
        collection_pages->addWidget(next_collections);
        left_layout->addLayout(collection_pages);
        previous_collections->setEnabled(false);
        next_collections->setEnabled(false);
        QObject::connect(
            source_scopes, qOverload<int>(&QComboBox::currentIndexChanged), window, [this] {
                source_scope = source_scopes->currentData().toString().toStdString();
                scope = 0;
                scope_label->setText(source_scope.empty() ? "All media"
                                                          : "In " + source_scopes->currentText());
                library->clearSelection();
                run_search();
            });
        QObject::connect(
            &host, &Host::collections_changed, window, [this](const CollectionsProjection &p) {
                if (!p.error.empty()) {
                    show_status(p.error);
                    return;
                }
                const auto chosen = q(source_scope);
                const auto previous = source_scopes->currentText();
                QSignalBlocker block(source_scopes);
                source_scopes->clear();
                source_scopes->addItem("All sources", QString{});
                for (const auto &c : p.collections)
                    source_scopes->addItem(q(c.title) + " · " + q(c.kind) + " · " +
                                               QString::number(c.imported) + " imported",
                                           q(c.id));
                auto index = source_scopes->findData(chosen);
                if (index < 0 && !chosen.isEmpty()) {
                    source_scopes->addItem(previous, chosen);
                    index = source_scopes->count() - 1;
                }
                source_scopes->setCurrentIndex(std::max(0, index));
                previous_collections->setEnabled(p.offset > 0);
                next_collections->setEnabled(p.collections.size() == 50);
                previous_collections->setProperty(
                    "offset", static_cast<qulonglong>(p.offset >= 50 ? p.offset - 50 : 0));
                next_collections->setProperty("offset", static_cast<qulonglong>(p.offset + 50));
            });
        QObject::connect(previous_collections, &QPushButton::clicked, window, [this] {
            host.load_collections(previous_collections->property("offset").toULongLong());
        });
        QObject::connect(next_collections, &QPushButton::clicked, window, [this] {
            host.load_collections(next_collections->property("offset").toULongLong());
        });
        library = new QListView(left);
        library->setObjectName("library");
        library->setAccessibleName("Media library");
        library->setModel(media_model);
        enable_row_accessibility(library);
        library->setEditTriggers(QAbstractItemView::NoEditTriggers);
        library->setSpacing(3);
        left_layout->addWidget(library, 1);
        auto *page_row = new QHBoxLayout;
        previous_library = new QPushButton("Previous", left);
        next_library = new QPushButton("Next", left);
        page_row->addWidget(previous_library);
        page_row->addWidget(next_library);
        left_layout->addLayout(page_row);
        auto *add = new QPushButton("Import…", left);
        add->setObjectName("importFiles");
        left_layout->addWidget(add);
        auto *center = new QWidget(splitter);
        auto *center_layout = new QVBoxLayout(center);
        center_layout->setContentsMargins(8, 6, 8, 0);
        scope_label = label("All media", center);
        scope_label->setWordWrap(true);
        center_layout->addWidget(scope_label);
        result_label = label("Search results", center, true);
        center_layout->addWidget(result_label);
        result_stack = new QStackedWidget(center);
        empty = label("Import a caption file or captioned video to start.\n\nVTT and SRT "
                      "transcripts stay in your local library.",
                      center);
        empty->setAlignment(Qt::AlignCenter);
        empty->setWordWrap(true);
        result_stack->addWidget(empty);
        results = new QListView(center);
        results->setObjectName("results");
        results->setAccessibleName("Timestamped search results");
        results->setModel(result_model);
        enable_row_accessibility(results);
        results->setItemDelegate(new HitDelegate(results));
        results->setEditTriggers(QAbstractItemView::NoEditTriggers);
        results->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        results->setAlternatingRowColors(true);
        result_stack->addWidget(results);
        center_layout->addWidget(result_stack, 1);
        auto *right = new QWidget(splitter);
        auto *right_layout = new QVBoxLayout(right);
        right_layout->setContentsMargins(10, 6, 0, 0);
        context_title = label("Transcript", right, true);
        context_title->setWordWrap(true);
        right_layout->addWidget(context_title);
        context_meta = label("Select a result to read its context.", right);
        context_meta->setWordWrap(true);
        right_layout->addWidget(context_meta);
        auto *actions = new QHBoxLayout;
        open = new QPushButton("Open at time", right);
        open->setObjectName("openAtTime");
        export_button = new QPushButton("Export…", right);
        export_button->setObjectName("exportTranscript");
        actions->addWidget(open);
        actions->addWidget(export_button);
        right_layout->addLayout(actions);
        transcript = new QTableView(right);
        transcript->setObjectName("transcript");
        transcript->setAccessibleName("Transcript captions and timestamps");
        transcript->setModel(cue_model);
        enable_row_accessibility(transcript);
        transcript->setEditTriggers(QAbstractItemView::NoEditTriggers);
        transcript->setSelectionBehavior(QAbstractItemView::SelectRows);
        transcript->setSelectionMode(QAbstractItemView::SingleSelection);
        transcript->horizontalHeader()->hide();
        transcript->verticalHeader()->hide();
        transcript->horizontalHeader()->setStretchLastSection(true);
        transcript->setColumnWidth(0, 90);
        transcript->setWordWrap(true);
        right_layout->addWidget(transcript, 1);
        auto *context_pages = new QHBoxLayout;
        earlier = new QPushButton("Earlier", right);
        later = new QPushButton("Later", right);
        earlier->setAccessibleName("Earlier transcript captions");
        later->setAccessibleName("Later transcript captions");
        context_pages->addWidget(earlier);
        context_pages->addWidget(later);
        right_layout->addLayout(context_pages);
        splitter->setSizes({220, 520, 430});
        splitter->setCollapsible(0, false);
        splitter->setCollapsible(1, false);
        window->setCentralWidget(root);

        status = label("Opening library…", window);
        status->setObjectName("status");
        status->setAccessibleName("Application status");
        window->statusBar()->addWidget(status, 1);
        progress = new QProgressBar(window);
        progress->setRange(0, 0);
        progress->setMaximumWidth(90);
        cancel = new QPushButton("Cancel", window);
        cancel->setObjectName("cancelOperation");
        window->statusBar()->addPermanentWidget(progress);
        window->statusBar()->addPermanentWidget(cancel);
        progress->hide();
        cancel->hide();
        auto *file = window->menuBar()->addMenu("&File");
        auto *chess = file->addAction("Chess &study…");
        chess->setObjectName("chessStudyAction");
        chess->setShortcut(QKeySequence("Ctrl+Shift+K"));
        QObject::connect(chess, &QAction::triggered, window, [this] {
            if (!chess_window) {
                chess_window = new ChessStudy(host, window);
                chess_window->setAttribute(Qt::WA_DeleteOnClose);
            }
            chess_window->show();
            chess_window->raise();
            chess_window->activateWindow();
        });
        import_action = file->addAction("&Import captions or media…");
        import_action->setShortcut(QKeySequence::Open);
        youtube_action = file->addAction("Import &YouTube…");
        youtube_action->setObjectName("youtubeImportAction");
        auto *resume_youtube = file->addAction("Resume YouTube import…");
        QObject::connect(resume_youtube, &QAction::triggered, window, [this] {
            bool ok{};
            auto id = QInputDialog::getText(window, "Resume YouTube import", "Batch ID",
                                            QLineEdit::Normal, {}, &ok);
            if (ok && !id.isEmpty())
                host.resume_youtube(id.toStdString());
        });
        export_action = file->addAction("&Export selected transcript…");
        export_action->setObjectName("exportAction");
        export_action->setShortcut(QKeySequence("Ctrl+Shift+E"));
        file->addSeparator();
        auto *location = file->addAction("Library location…");
        file->addSeparator();
        file->addAction("Quit", QKeySequence::Quit, window, &QWidget::close);
        auto *edit = window->menuBar()->addMenu("&Edit");
        auto *focus = edit->addAction("Find spoken words");
        focus->setShortcuts({QKeySequence::Find, QKeySequence("Ctrl+K")});
        auto *copy = edit->addAction("Copy selected passage", QKeySequence::Copy);
        auto *play = edit->addAction("Open selected moment", QKeySequence("Ctrl+Return"));
        edit->addSeparator();
        auto *settings = edit->addAction("&Settings…");
        settings->setObjectName("settingsAction");
        settings->setMenuRole(QAction::PreferencesRole);
        settings->setShortcut(QKeySequence("Ctrl+,"));
        auto *help = window->menuBar()->addMenu("&Help");
        auto *about = help->addAction("About FindInMedia");
        debounce = new QTimer(window);
        debounce->setSingleShot(true);
        debounce->setInterval(220);
        QObject::connect(query, &QLineEdit::textChanged, window, [this] {
            update_variant_eligibility();
            if (preferences.search_as_you_type)
                debounce->start();
            else if (query->text().isEmpty())
                run_search();
        });
        QObject::connect(query, &QLineEdit::returnPressed, window, [this] { run_search(); });
        QObject::connect(search, &QPushButton::clicked, window, [this] { run_search(); });
        QObject::connect(debounce, &QTimer::timeout, window, [this] { run_search(); });
        QObject::connect(mode, &QComboBox::currentIndexChanged, window, [this] { run_search(); });
        QObject::connect(caption_variants, &QCheckBox::toggled, window, [this] { run_search(); });
        QObject::connect(focus, &QAction::triggered, window, [this] {
            query->setFocus();
            query->selectAll();
        });
        QObject::connect(settings, &QAction::triggered, window, [this] {
            if (!settings_window) {
                settings_window = new SettingsWindow(host, window);
                QObject::connect(settings_window.data(), &QDialog::finished, window,
                                 [this, dialog = settings_window] {
                                     if (settings_window == dialog)
                                         settings_window.clear();
                                 });
            }
            settings_window->show();
            settings_window->raise();
            settings_window->activateWindow();
        });
        QObject::connect(import_action, &QAction::triggered, window, [this] { import_files(); });
        QObject::connect(add, &QPushButton::clicked, window, [this] { import_files(); });
        QObject::connect(youtube_action, &QAction::triggered, window, [this] { import_youtube(); });
        QObject::connect(export_action, &QAction::triggered, window,
                         [this] { export_transcript(); });
        QObject::connect(export_button, &QPushButton::clicked, window,
                         [this] { export_transcript(); });
        QObject::connect(open, &QPushButton::clicked, window, [this] { open_selected(); });
        QObject::connect(play, &QAction::triggered, window, [this] { open_selected(); });
        QObject::connect(cancel, &QPushButton::clicked, &host, &Host::cancel_operation);
        QObject::connect(copy, &QAction::triggered, window, [this] {
            if (const auto *cue = cue_model->at(transcript->currentIndex().row()))
                QApplication::clipboard()->setText(q(timecode(cue->start_ms)) + " " + q(cue->text));
            else if (const auto *hit = result_model->at(results->currentIndex().row()))
                QApplication::clipboard()->setText(q(timecode(hit->start_ms)) + " " + q(hit->text));
        });
        QObject::connect(location, &QAction::triggered, window, [this] {
            QMessageBox::information(window, "Local library",
                                     q(host.data_directory()) +
                                         "\n\nCaptions and the search index are stored here. The "
                                         "Rust library is preserved separately.");
        });
        QObject::connect(about, &QAction::triggered, window, [this] {
            QMessageBox::about(
                window, "FindInMedia",
                "FindInMedia 0.1\n\nLocal, timestamped search for spoken media.\nC++ and Qt.");
        });
        QObject::connect(all, &QPushButton::clicked, window, [this] {
            scope = 0;
            source_scope.clear();
            source_scopes->setCurrentIndex(0);
            scope_label->setText("All media");
            library->clearSelection();
            run_search();
        });
        QObject::connect(library->selectionModel(), &QItemSelectionModel::currentChanged, window,
                         [this](const QModelIndex &index) {
                             if (applying)
                                 return;
                             if (const auto *media = media_model->at(index.row())) {
                                 scope = media->id;
                                 source_scope.clear();
                                 {
                                     QSignalBlocker block(source_scopes);
                                     source_scopes->setCurrentIndex(0);
                                 }
                                 scope_label->setText("In " + q(media->title));
                                 if (query->text().isEmpty())
                                     host.show_context(media->id);
                                 else
                                     run_search();
                             }
                         });
        QObject::connect(results->selectionModel(), &QItemSelectionModel::currentChanged, window,
                         [this](const QModelIndex &index) {
                             if (!applying)
                                 if (const auto *hit = result_model->at(index.row()))
                                     host.show_context(hit->key.media_id, hit->key.cue_ordinal);
                         });
        QObject::connect(results, &QListView::doubleClicked, window,
                         [this](const QModelIndex &index) {
                             if (const auto *hit = result_model->at(index.row()))
                                 host.open_media(hit->key.media_id, hit->start_ms);
                         });
        QObject::connect(transcript, &QTableView::doubleClicked, window,
                         [this] { open_selected(); });
        QObject::connect(previous_library, &QPushButton::clicked, window, [this] {
            host.load_library(library_offset >= 100 ? library_offset - 100 : 0);
        });
        QObject::connect(next_library, &QPushButton::clicked, window,
                         [this] { host.load_library(library_offset + 100); });
        QObject::connect(earlier, &QPushButton::clicked, window, [this] {
            if (!context.cues.empty())
                host.show_context(context.media.id, std::max(0, context.cues.front().ordinal - 95));
        });
        QObject::connect(later, &QPushButton::clicked, window, [this] {
            if (!context.cues.empty())
                host.show_context(context.media.id, context.cues.back().ordinal + 1);
        });
        bind_projections();
        apply_settings(host.settings());
        open->setEnabled(false);
        export_button->setEnabled(false);
        export_action->setEnabled(false);
        earlier->setEnabled(false);
        later->setEnabled(false);
        previous_library->setEnabled(false);
        next_library->setEnabled(false);
        query->setFocus();
        host.load_library();
        host.load_collections();
    }
    void bind_projections() {
        QObject::connect(&host, &Host::settings_changed, window,
                         [this](const SettingsProjection &p) { apply_settings(p); });
        QObject::connect(&host, &Host::library_changed, window, [this](const LibraryProjection &p) {
            applying = true;
            media_model->apply(p.media);
            applying = false;
            library_offset = p.offset;
            library_total = p.total;
            library_label->setText("Library · " + QString::number(p.total));
            previous_library->setEnabled(p.offset > 0);
            next_library->setEnabled(static_cast<std::int64_t>(p.offset + p.media.size()) <
                                     p.total);
            if (!p.error.empty())
                show_status(p.error);
            else if (status->text() == "Opening library…")
                show_status("Library ready");
            if (query->text().isEmpty()) {
                empty->setText(
                    p.total
                        ? "Search for a word or phrase.\n\nChoose media in the library to read its "
                          "transcript."
                        : "Your library starts with a transcript.\n\nImport VTT or SRT captions, a "
                          "media file with a sidecar,\nor a captioned YouTube video.");
            }
        });
        QObject::connect(&host, &Host::search_changed, window, [this](const SearchProjection &p) {
            if (p.busy) {
                result_label->setText("Searching…");
                return;
            }
            applying = true;
            result_model->apply(p.hits);
            applying = false;
            const auto count_label =
                QString::number(p.hits.size()) +
                (p.has_more ? "+ matches" : (p.hits.size() == 1 ? " match" : " matches"));
            result_label->setText(p.query.empty()
                                      ? "Search results"
                                      : count_label + (p.has_more ? " · refine to see more" : ""));
            result_stack->setCurrentIndex(p.hits.empty() ? 0 : 1);
            if (!p.error.empty()) {
                empty->setText(q(p.error));
                show_status(p.error);
            } else if (!p.query.empty() && p.hits.empty())
                empty->setText("No matches for “" + q(p.query) +
                               "”.\n\nTry fewer words or choose Any word.");
            else if (p.query.empty())
                empty->setText(library_total ? "Search for a word or phrase.\n\nChoose media in "
                                               "the library to read its transcript."
                                             : "Import captions to start searching.");
            if (!operation_error && p.error.empty() && !p.query.empty())
                show_status(count_label.toStdString() + " for “" + p.query + "”");
            if (!p.hits.empty()) {
                if (!results->currentIndex().isValid())
                    results->setCurrentIndex(result_model->index(0));
                else if (const auto *hit = result_model->at(results->currentIndex().row()))
                    host.show_context(hit->key.media_id, hit->key.cue_ordinal);
            }
        });
        QObject::connect(&host, &Host::context_changed, window, [this](const ContextProjection &p) {
            context = p;
            cue_model->apply(p.cues);
            context_title->setText(p.media.id ? q(p.media.title) : "Transcript");
            context_meta->setText(
                p.media.id
                    ? QString::number(p.media.cue_count) + " captions · " +
                          q(timecode(p.media.duration_ms))
                    : (p.error.empty() ? "Select a result to read its context." : q(p.error)));
            open->setEnabled(p.media.id && !p.media.playback_uri.empty());
            open->setToolTip(
                p.media.playback_uri.empty()
                    ? "Import matching media with a VTT/SRT sidecar to enable playback."
                    : "Open at the selected caption's timestamp");
            export_button->setEnabled(p.media.id != 0);
            export_action->setEnabled(p.media.id != 0);
            earlier->setEnabled(!p.cues.empty() && p.cues.front().ordinal > 0);
            later->setEnabled(!p.cues.empty() && p.cues.back().ordinal + 1 < p.media.cue_count);
            transcript->resizeRowsToContents();
            for (int row = 0; row < cue_model->rowCount(); ++row)
                if (cue_model->at(row)->ordinal == p.selected_ordinal) {
                    transcript->selectRow(row);
                    transcript->scrollTo(cue_model->index(row, 0),
                                         QAbstractItemView::PositionAtCenter);
                    break;
                }
        });
        QObject::connect(&host, &Host::operation_changed, window,
                         [this](const OperationProjection &p) {
                             progress->setVisible(p.busy);
                             cancel->setVisible(p.busy);
                             import_action->setEnabled(!p.busy);
                             youtube_action->setEnabled(!p.busy);
                             export_button->setEnabled(!p.busy && context.media.id);
                             export_action->setEnabled(!p.busy && context.media.id);
                             operation_error = p.error;
                             show_status(p.message);
                         });
    }
    void apply_settings(const SettingsProjection &p) {
        if (!p.ready || p.busy)
            return;
        if (!preferences_ready || preferences != p.values) {
            const bool matching_changed =
                !preferences_ready || preferences.search_mode != p.values.search_mode;
            const bool limit_changed = preferences.result_limit != p.values.result_limit;
            preferences = p.values;
            preferences_ready = true;
            if (matching_changed) {
                const QSignalBlocker blocker(mode);
                mode->setCurrentIndex(static_cast<int>(preferences.search_mode));
            }
            if (!preferences.search_as_you_type)
                debounce->stop();
            if (!query->text().isEmpty() && (matching_changed || limit_changed))
                run_search();
        }
        if (!p.error.empty()) {
            operation_error = true;
            show_status("Settings: " + p.error);
        }
    }
    void show_status(const std::string &message) {
        auto full = q(message);
        auto single = full;
        single.replace('\n', " · ");
        if (status->toolTip() == full)
            return;
        status->setText(single.left(350));
        status->setToolTip(full);
        QAccessibleAnnouncementEvent announcement(status, single.left(350));
        QAccessible::updateAccessibility(&announcement);
    }
    void update_variant_eligibility() {
        const auto eligible = caption_variants_eligible(
            query->text().toStdString(), static_cast<SearchMode>(mode->currentIndex()));
        const QSignalBlocker block(caption_variants);
        if (!eligible)
            caption_variants->setChecked(false);
        caption_variants->setEnabled(eligible);
        const auto reason =
            eligible ? "Adds unfinished words and bounded caption spellings."
                     : "Requires one ASCII word of 3–12 characters, outside Exact phrase.";
        variant_reason->setText(reason);
        caption_variants->setAccessibleDescription(reason);
        caption_variants->setToolTip(reason);
    }
    void run_search() {
        debounce->stop();
        update_variant_eligibility();
        operation_error = false;
        host.search(query->text().toStdString(), static_cast<SearchMode>(mode->currentIndex()),
                    scope, source_scope, caption_variants->isChecked());
    }
    void import_files() {
        const auto files =
            QFileDialog::getOpenFileNames(window, "Import captions or media", {},
                                          "Captions and media (*.vtt *.srt *.mp4 *.mkv *.webm "
                                          "*.mp3 *.wav *.m4a *.mov);;All files (*)");
        std::vector<std::string> paths;
        for (const auto &file : files)
            paths.push_back(file.toStdString());
        host.import_files(std::move(paths));
    }
    void import_youtube() {
        YouTubeDialog dialog(host, preferences.caption_language, window);
        dialog.exec();
    }
    void export_transcript() {
        if (!context.media.id)
            return;
        const QStringList filters{"Markdown (*.md)", "Plain text (*.txt)", "WebVTT (*.vtt)",
                                  "SubRip (*.srt)"};
        const QStringList formats{"md", "txt", "vtt", "srt"};
        QString selected = filters.at(formats.indexOf(q(preferences.export_format)));
        const auto output = QFileDialog::getSaveFileName(
            window, "Export transcript", "transcript." + q(preferences.export_format),
            filters.join(";;"), &selected);
        if (output.isEmpty())
            return;
        const auto format = formats.at(std::max<qsizetype>(0, filters.indexOf(selected)));
        host.export_media(context.media.id, output.toStdString(), format.toStdString());
    }
    void open_selected() {
        if (const auto *cue = cue_model->at(transcript->currentIndex().row()))
            host.open_media(context.media.id, cue->start_ms);
        else if (const auto *hit = result_model->at(results->currentIndex().row()))
            host.open_media(hit->key.media_id, hit->start_ms);
    }
};
Window::Window(Host &host, QWidget *parent)
    : QMainWindow(parent), impl_(std::make_unique<Impl>(this, host)) {}
Window::~Window() = default;
} // namespace fim::qt
