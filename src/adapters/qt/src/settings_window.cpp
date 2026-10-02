#include "fim/settings_window.hpp"
#include "fim/accessibility.hpp"
#include "fim/models.hpp"

#include <QAccessible>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

namespace fim::qt {
namespace {
QLabel *note(const QString &text, QWidget *parent) {
    auto *label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}
QLineEdit *read_only(const QString &name, QWidget *parent) {
    auto *field = new QLineEdit(parent);
    field->setObjectName(name);
    field->setReadOnly(true);
    return field;
}
} // namespace
struct SettingsWindow::Impl {
    SettingsWindow *window;
    Host &host;
    QTabWidget *tabs;
    QComboBox *mode;
    QCheckBox *live_search;
    QSpinBox *limit;
    QSpinBox *lead_in;
    QLineEdit *language;
    QComboBox *format;
    QLineEdit *filename;
    QLineEdit *downloader;
    QLineEdit *player;
    QLabel *status;
    QDialogButtonBox *buttons;
    QPushButton *refresh;
    bool loaded{};
    bool submitting{};
    bool close_after_save{};

    Impl(SettingsWindow *w, Host &h) : window(w), host(h) {
        window->setObjectName("settingsWindow");
        window->setWindowTitle("Settings — FindInMedia");
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->resize(570, 460);
        auto *layout = new QVBoxLayout(window);
        tabs = new QTabWidget(window);
        tabs->setObjectName("settingsTabs");
        layout->addWidget(tabs, 1);

        auto *search_page = new QWidget(tabs);
        auto *search = new QFormLayout(search_page);
        search->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        mode = new QComboBox(search_page);
        mode->setObjectName("defaultSearchMode");
        mode->addItems({"All words", "Exact phrase", "Any word"});
        enable_row_accessibility(mode->view());
        search->addRow("Default matching mode", mode);
        live_search = new QCheckBox("Search as I type", search_page);
        live_search->setObjectName("searchAsYouType");
        search->addRow(live_search);
        limit = new QSpinBox(search_page);
        limit->setObjectName("resultLimit");
        limit->setRange(1, 100);
        search->addRow("Maximum search results", limit);
        lead_in = new QSpinBox(search_page);
        lead_in->setObjectName("playbackLeadIn");
        lead_in->setRange(0, 30);
        lead_in->setSuffix(" s");
        search->addRow("Playback lead-in", lead_in);
        search->addRow(note("Lead-in opens a moment slightly before its caption. Playback never "
                            "starts before the beginning of the recording.",
                            search_page));
        search->addRow(note("Apply changes to use the matching mode now. You can also change it "
                            "for an individual search in the main window. Press Return or Search "
                            "to search when search as you type is off.",
                            search_page));
        tabs->addTab(search_page, "Search && playback");

        auto *import_page = new QWidget(tabs);
        auto *imports = new QFormLayout(import_page);
        imports->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        language = new QLineEdit(import_page);
        language->setObjectName("defaultCaptionLanguage");
        language->setMaxLength(16);
        language->setPlaceholderText("en");
        imports->addRow("YouTube caption language", language);
        imports->addRow(note("A language code such as en, es or pt-BR. You can change it when "
                             "importing a video. Availability depends on the video's captions.",
                             import_page));
        format = new QComboBox(import_page);
        format->setObjectName("defaultExportFormat");
        format->addItem("Markdown (.md)", "md");
        format->addItem("Plain text (.txt)", "txt");
        format->addItem("WebVTT (.vtt)", "vtt");
        format->addItem("SubRip (.srt)", "srt");
        enable_row_accessibility(format->view());
        imports->addRow("Default transcript format", format);
        imports->addRow(note("The export dialog starts with this format. Original captions remain "
                             "in your local library.",
                             import_page));
        tabs->addTab(import_page, "Import && export");

        auto *library_page = new QWidget(tabs);
        auto *library = new QFormLayout(library_page);
        library->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        auto *directory = read_only("libraryDirectory", library_page);
        directory->setText(q(host.data_directory()));
        library->addRow("Library folder", directory);
        auto *reveal = new QPushButton("Open library folder", library_page);
        library->addRow(reveal);
        filename = read_only("settingsFilename", library_page);
        library->addRow("Preferences file", filename);
        downloader = read_only("downloaderPath", library_page);
        library->addRow("YouTube captions (yt-dlp)", downloader);
        player = read_only("playerPath", library_page);
        library->addRow("Local playback (ffplay)", player);
        library->addRow(note("Install yt-dlp to import YouTube captions. Without ffplay, local "
                             "media opens in your default player with a timestamp to seek to. "
                             "YouTube moments open in your browser.",
                             library_page));
        refresh = new QPushButton("Refresh tools", library_page);
        library->addRow(refresh);
        library->addRow(note("Appearance follows your system font, palette and style. Each Qt "
                             "library keeps its own preferences; the Rust library stays separate.",
                             library_page));
        tabs->addTab(library_page, "Library && tools");

        status = note("", window);
        status->setObjectName("settingsStatus");
        status->setAccessibleName("Settings status");
        layout->addWidget(status);
        buttons =
            new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Apply |
                                     QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults,
                                 window);
        buttons->setObjectName("settingsButtons");
        layout->addWidget(buttons);
        QObject::connect(buttons->button(QDialogButtonBox::Save), &QPushButton::clicked, window,
                         [this] { save(true); });
        QObject::connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, window,
                         [this] { save(false); });
        QObject::connect(buttons, &QDialogButtonBox::rejected, window, &QDialog::reject);
        QObject::connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked,
                         window, [this] { set_fields(Settings{}); });
        QObject::connect(mode, &QComboBox::currentIndexChanged, window,
                         [this] { update_buttons(); });
        QObject::connect(live_search, &QCheckBox::toggled, window, [this] { update_buttons(); });
        QObject::connect(limit, &QSpinBox::valueChanged, window, [this] { update_buttons(); });
        QObject::connect(lead_in, &QSpinBox::valueChanged, window, [this] { update_buttons(); });
        QObject::connect(language, &QLineEdit::textChanged, window, [this] { update_buttons(); });
        QObject::connect(format, &QComboBox::currentIndexChanged, window,
                         [this] { update_buttons(); });
        QObject::connect(reveal, &QPushButton::clicked, &host, &Host::reveal_data_directory);
        QObject::connect(refresh, &QPushButton::clicked, &host, &Host::refresh_media_tools);
        QObject::connect(&host, &Host::settings_changed, window,
                         [this](const SettingsProjection &p) { apply(p); });
        mode->setAccessibleName("Default matching mode");
        limit->setAccessibleName("Maximum search results");
        lead_in->setAccessibleName("Playback lead-in seconds");
        language->setAccessibleName("Default YouTube caption language");
        format->setAccessibleName("Default transcript format");
        directory->setAccessibleName("Library folder");
        filename->setAccessibleName("Preferences file");
        downloader->setAccessibleName("YouTube downloader path");
        player->setAccessibleName("Local player path");
        apply(host.settings());
    }
    Settings draft() const {
        return {static_cast<SearchMode>(mode->currentIndex()),
                live_search->isChecked(),
                static_cast<std::size_t>(limit->value()),
                lead_in->value(),
                language->text().trimmed().toStdString(),
                format->currentData().toString().toStdString()};
    }
    void set_fields(const Settings &values) {
        const QSignalBlocker m(mode), s(live_search), l(limit), p(lead_in), c(language), e(format);
        mode->setCurrentIndex(static_cast<int>(values.search_mode));
        live_search->setChecked(values.search_as_you_type);
        limit->setValue(static_cast<int>(values.result_limit));
        lead_in->setValue(values.playback_lead_in_seconds);
        language->setText(q(values.caption_language));
        format->setCurrentIndex(format->findData(q(values.export_format)));
        update_buttons();
    }
    void update_buttons() {
        const auto &p = host.settings();
        const bool editable = p.ready && !p.busy && p.writable;
        const bool dirty = draft() != p.values || !p.error.empty();
        buttons->button(QDialogButtonBox::Save)->setEnabled(p.ready && !p.busy && p.writable);
        buttons->button(QDialogButtonBox::Apply)->setEnabled(editable && dirty);
        buttons->button(QDialogButtonBox::RestoreDefaults)->setEnabled(editable);
        buttons->button(QDialogButtonBox::Cancel)->setEnabled(!submitting);
        refresh->setEnabled(p.ready && !p.busy);
    }
    void apply(const SettingsProjection &p) {
        if (p.ready && !loaded) {
            loaded = true;
            set_fields(p.values);
        }
        const bool editable = p.ready && !p.busy && p.writable;
        QWidget *fields[]{mode, live_search, limit, lead_in, language, format};
        for (auto *field : fields)
            field->setEnabled(editable);
        filename->setText(q(p.filename));
        downloader->setText(p.downloader.empty() ? "Not found" : q(p.downloader));
        player->setText(p.player.empty() ? "Not found — default player" : q(p.player));
        QString message = q(p.error);
        if (p.busy)
            message = submitting ? "Saving preferences…" : "Loading preferences and tools…";
        if (submitting && !p.busy) {
            submitting = false;
            if (p.error.empty()) {
                set_fields(p.values);
                message = "Preferences saved.";
                if (close_after_save)
                    window->accept();
            }
        }
        show_status(message);
        update_buttons();
    }
    void show_status(const QString &message) {
        if (status->text() == message)
            return;
        status->setText(message);
        status->setToolTip(message);
        status->setAccessibleDescription(message);
        if (!message.isEmpty()) {
            QAccessibleAnnouncementEvent announcement(status, message);
            QAccessible::updateAccessibility(&announcement);
        }
    }
    void save(bool close) {
        try {
            validate_settings(draft());
        } catch (const Error &error) {
            show_status(q(error.what()));
            language->setFocus();
            return;
        }
        if (draft() == host.settings().values && host.settings().error.empty()) {
            if (close)
                window->accept();
            return;
        }
        submitting = true;
        close_after_save = close;
        host.save_settings(draft());
    }
};
SettingsWindow::SettingsWindow(Host &host, QWidget *parent)
    : QDialog(parent), impl_(std::make_unique<Impl>(this, host)) {}
SettingsWindow::~SettingsWindow() = default;
} // namespace fim::qt
