#include "fim/youtube_dialog.hpp"
#include "fim/accessibility.hpp"
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTreeWidget>
#include <algorithm>
namespace fim::qt {
namespace {
QString q(std::string_view s) {
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}
QLabel *label(QString text, QWidget *parent) {
    auto *result = new QLabel(std::move(text), parent);
    result->setTextFormat(Qt::PlainText);
    return result;
}
} // namespace
struct YouTubeDialog::Impl {
    YouTubeDialog &dialog;
    Host &host;
    SourcePage page;
    std::string batch_id;
    bool importing{};
    std::function<void(std::size_t)> discover_page;
    QFormLayout *form;
    QLineEdit *url, *language;
    QCheckBox *playlist, *refresh;
    QSpinBox *limit;
    QHBoxLayout *navigation;
    QPushButton *discover, *previous, *next, *browse, *import, *stop, *resume;
    QTreeWidget *entries;
    QLabel *explanation;
    QDialogButtonBox *buttons;
    Impl(YouTubeDialog &d, Host &h, std::string language_value) : dialog(d), host(h) {
        dialog.setObjectName("youtubeImport");
        dialog.setWindowTitle("Import YouTube captions");
        dialog.resize(850, 580);
        form = new QFormLayout(&dialog);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        url = new QLineEdit(&dialog);
        url->setObjectName("youtubeUrl");
        url->setPlaceholderText("YouTube video, playlist or channel URL");
        url->setMaxLength(4096);
        url->setAccessibleName("YouTube video, playlist or channel URL");
        language = new QLineEdit(q(language_value), &dialog);
        language->setObjectName("captionLanguage");
        language->setMaxLength(16);
        language->setAccessibleName("Caption language");
        playlist = new QCheckBox("Use playlist from a video URL", &dialog);
        refresh = new QCheckBox("Refresh existing captions", &dialog);
        limit = new QSpinBox(&dialog);
        limit->setObjectName("youtubeImportLimit");
        limit->setRange(1, 50);
        limit->setValue(5);
        limit->setAccessibleName("Maximum videos for this import");
        form->addRow("Source URL", url);
        form->addRow("Language", language);
        form->addRow(playlist);
        form->addRow(refresh);
        form->addRow("Import limit", limit);
        navigation = new QHBoxLayout;
        discover = new QPushButton("Discover", &dialog);
        discover->setObjectName("youtubeDiscover");
        previous = new QPushButton("Previous", &dialog);
        next = new QPushButton("Next", &dialog);
        previous->setEnabled(false);
        next->setEnabled(false);
        navigation->addWidget(discover);
        navigation->addWidget(previous);
        navigation->addWidget(next);
        browse = new QPushButton("Browse selected playlist", &dialog);
        browse->setObjectName("youtubeBrowsePlaylist");
        navigation->addWidget(browse);
        form->addRow(navigation);
        entries = new QTreeWidget(&dialog);
        entries->setObjectName("youtubeEntries");
        entries->setAccessibleName("Discovered videos and playlists");
        entries->setHeaderLabels({"Select / title", "Type", "Availability / import outcome"});
        enable_row_accessibility(entries);
        entries->setRootIsDecorated(false);
        entries->setSelectionMode(QAbstractItemView::SingleSelection);
        entries->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        form->addRow(entries);
        explanation = label("Discover a source, select videos, then import. Double-click a "
                            "playlist to browse it. Only selected captions are retained.",
                            &dialog);
        explanation->setWordWrap(true);
        form->addRow(explanation);
        buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        import = buttons->button(QDialogButtonBox::Ok);
        import->setText("Import selected");
        import->setEnabled(false);
        buttons->button(QDialogButtonBox::Cancel)->setText("Close");
        stop = new QPushButton("Cancel current job", &dialog);
        resume = new QPushButton("Resume unfinished", &dialog);
        resume->setEnabled(false);
        buttons->addButton(stop, QDialogButtonBox::ActionRole);
        buttons->addButton(resume, QDialogButtonBox::ActionRole);
        form->addRow(buttons);

        discover_page = [this](std::size_t offset) {
            import->setEnabled(false);
            host.resolve_youtube(url->text().toStdString(), offset, playlist->isChecked());
        };
        QObject::connect(discover, &QPushButton::clicked, &dialog, [this] { discover_page(0); });
        QObject::connect(previous, &QPushButton::clicked, &dialog,
                         [this] { discover_page(page.offset >= 50 ? page.offset - 50 : 0); });
        QObject::connect(next, &QPushButton::clicked, &dialog,
                         [this] { discover_page(page.offset + 50); });
        QObject::connect(url, &QLineEdit::textChanged, &dialog, [this] {
            page = {};
            entries->clear();
            import->setEnabled(false);
            host.cancel_source_discovery();
        });
        QObject::connect(playlist, &QCheckBox::toggled, &dialog, [this] {
            page = {};
            entries->clear();
            import->setEnabled(false);
            host.cancel_source_discovery();
        });
        QObject::connect(&host, &Host::source_changed, &dialog, [this](const SourceProjection &p) {
            discover->setEnabled(!p.busy && !importing);
            if (p.busy) {
                explanation->setText("Discovering YouTube source…");
                return;
            }
            if (!p.error.empty()) {
                explanation->setText(q(p.error));
                return;
            }
            page = p.page;
            entries->clear();
            previous->setEnabled(page.offset > 0);
            next->setEnabled(page.has_more);
            import->setEnabled(
                std::any_of(page.entries.begin(), page.entries.end(),
                            [](const auto &e) { return e.source.kind == SourceKind::video; }));
            for (std::size_t n = 0; n < page.entries.size(); ++n) {
                const auto &e = page.entries[n];
                auto *row = new QTreeWidgetItem(
                    entries, {q(e.title), q(source_kind_name(e.source.kind)), q(e.availability)});
                row->setData(0, Qt::UserRole, q(e.source.url));
                if (e.source.kind == SourceKind::video)
                    row->setCheckState(0, n < static_cast<std::size_t>(limit->value())
                                              ? Qt::Checked
                                              : Qt::Unchecked);
            }
            explanation->setText(page.has_more ? "More entries are available. Select videos on "
                                                 "this page, or browse a playlist."
                                               : "Select videos to import captions. Missing "
                                                 "captions and per-video failures will be shown.");
        });
        QObject::connect(
            entries, &QTreeWidget::itemActivated, &dialog, [this](QTreeWidgetItem *row, int) {
                auto target = row->data(0, Qt::UserRole).toString();
                try {
                    if (plan_youtube_source(target.toStdString()).kind != SourceKind::video) {
                        url->setText(target);
                        discover_page(0);
                    }
                } catch (const Error &e) {
                    explanation->setText(q(e.what()));
                }
            });
        QObject::connect(browse, &QPushButton::clicked, &dialog, [this] {
            if (auto *row = entries->currentItem())
                emit entries->itemActivated(row, 0);
        });
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [this] {
            std::vector<std::string> selected;
            for (int n = 0; n < entries->topLevelItemCount(); ++n) {
                auto *row = entries->topLevelItem(n);
                if (row->checkState(0) == Qt::Checked)
                    selected.push_back(row->data(0, Qt::UserRole).toString().toStdString());
            }
            if (selected.empty() || selected.size() > static_cast<std::size_t>(limit->value())) {
                explanation->setText("Select at least one video, up to the import limit.");
                return;
            }
            importing = true;
            import->setEnabled(false);
            discover->setEnabled(false);
            resume->setEnabled(false);
            host.import_collection(page, std::move(selected), language->text().toStdString(),
                                   refresh->isChecked());
        });
        QObject::connect(
            &host, &Host::caption_batch_changed, &dialog, [this](const CaptionBatch &b) {
                if (b.id.empty())
                    return;
                batch_id = b.id;
                bool unfinished{};
                for (const auto &i : b.items) {
                    unfinished |=
                        i.state == "pending" || i.state == "failed" || i.state == "cancelled";
                    for (int n = 0; n < entries->topLevelItemCount(); ++n) {
                        auto *row = entries->topLevelItem(n);
                        if (row->data(0, Qt::UserRole).toString() == q(i.entry.source.url)) {
                            row->setText(2,
                                         q(i.state) + (i.error.empty() ? "" : " · " + q(i.error)));
                            row->setToolTip(2, q(i.error));
                        }
                    }
                }
                resume->setProperty("unfinished", unfinished);
                explanation->setText(
                    "Batch " + q(b.id) +
                    " · completed captions remain usable. Video stays on YouTube.");
            });
        QObject::connect(
            &host, &Host::operation_changed, &dialog, [this](const OperationProjection &p) {
                importing = p.busy;
                import->setEnabled(
                    !p.busy &&
                    std::any_of(page.entries.begin(), page.entries.end(),
                                [](const auto &e) { return e.source.kind == SourceKind::video; }));
                discover->setEnabled(!p.busy);
                resume->setEnabled(!p.busy && !batch_id.empty() &&
                                   resume->property("unfinished").toBool());
                if (p.error)
                    explanation->setText(q(p.message));
            });
        QObject::connect(stop, &QPushButton::clicked, &dialog, [this] {
            host.cancel_source_discovery();
            host.cancel_operation();
        });
        QObject::connect(resume, &QPushButton::clicked, &dialog, [this] {
            resume->setEnabled(false);
            host.resume_youtube(batch_id);
        });
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        QObject::connect(&dialog, &QDialog::finished, &dialog,
                         [this] { host.cancel_source_discovery(); });
    }
};
YouTubeDialog::YouTubeDialog(Host &host, std::string language, QWidget *parent)
    : QDialog(parent), impl_(std::make_unique<Impl>(*this, host, std::move(language))) {}
YouTubeDialog::~YouTubeDialog() = default;
} // namespace fim::qt
