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
		QLabel* note(const QString& aText, QWidget* aParent)
		{
			auto* label = new QLabel(aText, aParent);
			label->setTextFormat(Qt::PlainText);
			label->setWordWrap(true);
			return label;
		}
		QLineEdit* read_only(const QString& aName, QWidget* aParent)
		{
			auto* field = new QLineEdit(aParent);
			field->setObjectName(aName);
			field->setReadOnly(true);
			return field;
		}
	} // namespace
	struct settings_window::impl
	{
		settings_window*  Window;
		host&             Host;
		QTabWidget*       Tabs;
		QComboBox*        Mode;
		QCheckBox*        LiveSearch;
		QSpinBox*         Limit;
		QSpinBox*         LeadIn;
		QLineEdit*        Language;
		QComboBox*        Format;
		QLineEdit*        Filename;
		QLineEdit*        Downloader;
		QLineEdit*        Player;
		QLabel*           Status;
		QDialogButtonBox* Buttons;
		QPushButton*      Refresh;
		bool              Loaded{ };
		bool              Submitting{ };
		bool              CloseAfterSave{ };

		impl(settings_window* aW, host& aH)
			: Window(aW)
			, Host(aH)
		{
			Window->setObjectName("settingsWindow");
			Window->setWindowTitle("Settings — FindInMedia");
			Window->setAttribute(Qt::WA_DeleteOnClose);
			Window->resize(570, 460);
			auto* layout = new QVBoxLayout(Window);
			Tabs         = new QTabWidget(Window);
			Tabs->setObjectName("settingsTabs");
			layout->addWidget(Tabs, 1);

			auto* searchPage = new QWidget(Tabs);
			auto* search     = new QFormLayout(searchPage);
			search->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
			Mode = new QComboBox(searchPage);
			Mode->setObjectName("defaultSearchMode");
			Mode->addItems({ "All words", "Exact phrase", "Any word" });
			enable_row_accessibility(Mode->view());
			search->addRow("Default matching mode", Mode);
			LiveSearch = new QCheckBox("Search as I type", searchPage);
			LiveSearch->setObjectName("searchAsYouType");
			search->addRow(LiveSearch);
			Limit = new QSpinBox(searchPage);
			Limit->setObjectName("resultLimit");
			Limit->setRange(1, 100);
			search->addRow("Maximum search results", Limit);
			LeadIn = new QSpinBox(searchPage);
			LeadIn->setObjectName("playbackLeadIn");
			LeadIn->setRange(0, 30);
			LeadIn->setSuffix(" s");
			search->addRow("Playback lead-in", LeadIn);
			search->addRow(note("Lead-in opens a moment slightly before its caption. Playback never "
								"starts before the beginning of the recording.",
								searchPage));
			search->addRow(note("Apply changes to use the matching mode now. You can also change it "
								"for an individual search in the main window. Press Return or Search "
								"to search when search as you type is off.",
								searchPage));
			Tabs->addTab(searchPage, "Search && playback");

			auto* importPage = new QWidget(Tabs);
			auto* imports    = new QFormLayout(importPage);
			imports->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
			Language = new QLineEdit(importPage);
			Language->setObjectName("defaultCaptionLanguage");
			Language->setMaxLength(16);
			Language->setPlaceholderText("en");
			imports->addRow("YouTube caption language", Language);
			imports->addRow(note("A language code such as en, es or pt-BR. You can change it when "
								 "importing a video. Availability depends on the video's captions.",
								 importPage));
			Format = new QComboBox(importPage);
			Format->setObjectName("defaultExportFormat");
			Format->addItem("Markdown (.md)", "md");
			Format->addItem("Plain text (.txt)", "txt");
			Format->addItem("WebVTT (.vtt)", "vtt");
			Format->addItem("SubRip (.srt)", "srt");
			enable_row_accessibility(Format->view());
			imports->addRow("Default transcript format", Format);
			imports->addRow(note("The export dialog starts with this format. Original captions remain "
								 "in your local library.",
								 importPage));
			Tabs->addTab(importPage, "Import && export");

			auto* libraryPage = new QWidget(Tabs);
			auto* library     = new QFormLayout(libraryPage);
			library->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
			auto* directory = read_only("libraryDirectory", libraryPage);
			directory->setText(q(Host.data_directory()));
			library->addRow("Library folder", directory);
			auto* reveal = new QPushButton("Open library folder", libraryPage);
			library->addRow(reveal);
			Filename = read_only("settingsFilename", libraryPage);
			library->addRow("Preferences file", Filename);
			Downloader = read_only("downloaderPath", libraryPage);
			library->addRow("YouTube captions (yt-dlp)", Downloader);
			Player = read_only("playerPath", libraryPage);
			library->addRow("Local playback (ffplay)", Player);
			library->addRow(note("Install yt-dlp to import YouTube captions. Without ffplay, local "
								 "media opens in your default player with a timestamp to seek to. "
								 "YouTube moments open in your browser.",
								 libraryPage));
			Refresh = new QPushButton("Refresh tools", libraryPage);
			library->addRow(Refresh);
			library->addRow(note("Appearance follows your system font, palette and style. Each Qt "
								 "library keeps its own preferences; the Rust library stays separate.",
								 libraryPage));
			Tabs->addTab(libraryPage, "Library && tools");

			Status = note("", Window);
			Status->setObjectName("settingsStatus");
			Status->setAccessibleName("Settings status");
			layout->addWidget(Status);
			Buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Apply | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults,
										   Window);
			Buttons->setObjectName("settingsButtons");
			layout->addWidget(Buttons);
			QObject::connect(Buttons->button(QDialogButtonBox::Save), &QPushButton::clicked, Window,
							 [this] { save(true); });
			QObject::connect(Buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, Window,
							 [this] { save(false); });
			QObject::connect(Buttons, &QDialogButtonBox::rejected, Window, &QDialog::reject);
			QObject::connect(Buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked,
							 Window, [this] { set_fields(settings{ }); });
			QObject::connect(Mode, &QComboBox::currentIndexChanged, Window,
							 [this] { update_buttons(); });
			QObject::connect(LiveSearch, &QCheckBox::toggled, Window, [this] { update_buttons(); });
			QObject::connect(Limit, &QSpinBox::valueChanged, Window, [this] { update_buttons(); });
			QObject::connect(LeadIn, &QSpinBox::valueChanged, Window, [this] { update_buttons(); });
			QObject::connect(Language, &QLineEdit::textChanged, Window, [this] { update_buttons(); });
			QObject::connect(Format, &QComboBox::currentIndexChanged, Window,
							 [this] { update_buttons(); });
			QObject::connect(reveal, &QPushButton::clicked, &Host, &host::reveal_data_directory);
			QObject::connect(Refresh, &QPushButton::clicked, &Host, &host::refresh_media_tools);
			QObject::connect(&Host, &host::settings_changed, Window,
							 [this](const settings_projection& aP) { apply(aP); });
			Mode->setAccessibleName("Default matching mode");
			Limit->setAccessibleName("Maximum search results");
			LeadIn->setAccessibleName("Playback lead-in seconds");
			Language->setAccessibleName("Default YouTube caption language");
			Format->setAccessibleName("Default transcript format");
			directory->setAccessibleName("Library folder");
			Filename->setAccessibleName("Preferences file");
			Downloader->setAccessibleName("YouTube downloader path");
			Player->setAccessibleName("Local player path");
			apply(Host.settings());
		}
		settings draft() const
		{
			return { static_cast<search_mode>(Mode->currentIndex()),
					 LiveSearch->isChecked(),
					 static_cast<std::size_t>(Limit->value()),
					 LeadIn->value(),
					 Language->text().trimmed().toStdString(),
					 Format->currentData().toString().toStdString() };
		}
		void set_fields(const settings& aValues)
		{
			const QSignalBlocker m(Mode), s(LiveSearch), l(Limit), p(LeadIn), c(Language), e(Format);
			Mode->setCurrentIndex(static_cast<int>(aValues.SearchMode));
			LiveSearch->setChecked(aValues.SearchAsYouType);
			Limit->setValue(static_cast<int>(aValues.ResultLimit));
			LeadIn->setValue(aValues.PlaybackLeadInSeconds);
			Language->setText(q(aValues.CaptionLanguage));
			Format->setCurrentIndex(Format->findData(q(aValues.ExportFormat)));
			update_buttons();
		}
		void update_buttons()
		{
			const auto& p        = Host.settings();
			const bool  editable = p.Ready && !p.Busy && p.Writable;
			const bool  dirty    = draft() != p.Values || !p.Error.empty();
			Buttons->button(QDialogButtonBox::Save)->setEnabled(p.Ready && !p.Busy && p.Writable);
			Buttons->button(QDialogButtonBox::Apply)->setEnabled(editable && dirty);
			Buttons->button(QDialogButtonBox::RestoreDefaults)->setEnabled(editable);
			Buttons->button(QDialogButtonBox::Cancel)->setEnabled(!Submitting);
			Refresh->setEnabled(p.Ready && !p.Busy);
		}
		void apply(const settings_projection& aP)
		{
			if (aP.Ready && !Loaded) {
				Loaded = true;
				set_fields(aP.Values);
			}
			const bool editable = aP.Ready && !aP.Busy && aP.Writable;
			QWidget*   fields[]{ Mode, LiveSearch, Limit, LeadIn, Language, Format };
			for (auto* field : fields) {
				field->setEnabled(editable);
			}
			Filename->setText(q(aP.Filename));
			Downloader->setText(aP.Downloader.empty() ? "Not found" : q(aP.Downloader));
			Player->setText(aP.Player.empty() ? "Not found — default player" : q(aP.Player));
			QString message = q(aP.Error);
			if (aP.Busy) {
				message = Submitting ? "Saving preferences…" : "Loading preferences and tools…";
			}
			if (Submitting && !aP.Busy) {
				Submitting = false;
				if (aP.Error.empty()) {
					set_fields(aP.Values);
					message = "Preferences saved.";
					if (CloseAfterSave) {
						Window->accept();
					}
				}
			}
			show_status(message);
			update_buttons();
		}
		void show_status(const QString& aMessage)
		{
			if (Status->text() == aMessage) {
				return;
			}
			Status->setText(aMessage);
			Status->setToolTip(aMessage);
			Status->setAccessibleDescription(aMessage);
			if (!aMessage.isEmpty()) {
				QAccessibleAnnouncementEvent announcement(Status, aMessage);
				QAccessible::updateAccessibility(&announcement);
			}
		}
		void save(bool aClose)
		{
			try {
				validate_settings(draft());
			} catch (const error& failure) {
				show_status(q(failure.what()));
				Language->setFocus();
				return;
			}
			if (draft() == Host.settings().Values && Host.settings().Error.empty()) {
				if (aClose) {
					Window->accept();
				}
				return;
			}
			Submitting     = true;
			CloseAfterSave = aClose;
			Host.save_settings(draft());
		}
	};
	settings_window::settings_window(host& aHost, QWidget* aParent)
		: QDialog(aParent)
		, Impl(std::make_unique<impl>(this, aHost))
	{ }
	settings_window::~settings_window() = default;
} // namespace fim::qt
