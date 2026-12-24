#include "fim/youtube_dialog.hpp"
#include "fim/accessibility.hpp"
#include "fim/ui_kit.hpp"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStyle>
#include <QTabBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <set>
namespace fim::qt {
	namespace {
		// Keep the selected scope visible even in inactive native windows.
		class scope_tabs final : public QTabBar
		{
		public:
			using QTabBar::QTabBar;

		protected:
			void paintEvent(QPaintEvent* aEvent) override
			{
				QTabBar::paintEvent(aEvent);
				QPainter painter(this);
				auto     tab = tabRect(currentIndex());
				tab.setTop(tab.bottom() - 1);
				painter.fillRect(tab, palette().brush(QPalette::Accent));
			}
		};
		QString q(std::string_view aS)
		{
			return QString::fromUtf8(aS.data(), static_cast<qsizetype>(aS.size()));
		}
		QLabel* label(QString aText, QWidget* aParent)
		{
			auto* result = new QLabel(std::move(aText), aParent);
			result->setTextFormat(Qt::PlainText);
			return result;
		}
	} // namespace
	struct you_tube_dialog::impl
	{
		you_tube_dialog&                 Dialog;
		host&                            Host;
		source_page                      Page;
		bool                             Discovering{ };
		std::function<void(std::size_t)> DiscoverPage;
		QVBoxLayout*                     Form;
		QWidget *                        Options, *Address;
		QPlainTextEdit*                  Channels;
		QTabBar*                         Scope;
		std::vector<you_tube_source>     ChannelSources;
		QLabel*                          Heading;
		QProgressBar*                    PageProgress;
		QLineEdit *                      Url, *Language;
		QCheckBox *                      Playlist, *Refresh;
		QCheckBox *                      All, *Chess, *Tabs, *SelectPage;
		QLabel *                         ChessHint, *ShelfLabel;
		QComboBox*                       Shelf;
		QString                          UsualLanguage;
		bool                             ShelfChosen{ }, ChessChosen{ };
		QHBoxLayout*                     Navigation;
		QPushButton *                    Discover, *Previous, *Next, *Browse, *Import, *Stop;
		QTreeWidget*                     Entries;
		QLabel*                          Explanation;
		QDialogButtonBox*                Buttons;
		impl(you_tube_dialog& aD, host& aH, std::string aLanguageValue)
			: Dialog(aD)
			, Host(aH)
		{
			Dialog.setObjectName("youtubeImport");
			Dialog.setWindowTitle("Import from YouTube");
			Dialog.resize(900, 630);
			Form = new QVBoxLayout(&Dialog);
			Form->setContentsMargins(kPaneMargin, kPaneMargin, kPaneMargin, kPaneMargin);
			Scope = new scope_tabs(&Dialog);
			Scope->setObjectName("youtubeScope");
			Scope->setAccessibleName(tr("YouTube import type"));
			Scope->addTab(tr("Discover videos"));
			Scope->addTab(tr("Queue channels"));
			Scope->setExpanding(false);
			Scope->setDrawBase(false);
			Form->addWidget(Scope, 0, Qt::AlignHCenter);
			Url = new quiet_field(&Dialog);
			Url->setObjectName("youtubeUrl");
			Url->setPlaceholderText("YouTube video, playlist or channel URL");
			Url->setMaxLength(4096);
			Url->setAccessibleName("YouTube video, playlist or channel URL");
			Language = new quiet_field(q(aLanguageValue), &Dialog);
			Language->setObjectName("captionLanguage");
			Language->setMaxLength(16);
			Language->setAccessibleName("Caption language");
			Playlist = new QCheckBox("Use playlist from a video URL", &Dialog);
			Refresh  = new QCheckBox("Refresh existing captions", &Dialog);
			All      = new QCheckBox("Import the entire channel or playlist", &Dialog);
			All->setObjectName("youtubeAll");
			All->setEnabled(false);
			Tabs = new QCheckBox("Include Shorts and past live streams", &Dialog);
			Tabs->setObjectName("youtubeIncludeTabs");
			Tabs->setChecked(true);
			Tabs->hide();
			Chess = new QCheckBox(tr("Chess content: index board positions"), &Dialog);
			Chess->setObjectName("youtubeChess");
			ChessHint = label(tr("Scans the full video using a temporary download."), &Dialog);
			ChessHint->setWordWrap(true);
			ChessHint->hide();
			Chess->setToolTip(tr("Only analyze videos you have permission to process. Captions are optional."));
			Address       = new QWidget(&Dialog);
			auto* address = new QHBoxLayout(Address);
			address->setContentsMargins(0, 0, 0, 0);
			Discover = new quiet_button(tr("Discover"), &Dialog);
			Discover->setObjectName("youtubeDiscover");
			auto* sourceLabel = label(tr("Source URL"), &Dialog);
			sourceLabel->setBuddy(Url);
			address->addWidget(sourceLabel);
			address->addWidget(Url, 1);
			address->addWidget(Discover);
			Form->addWidget(Address);
			Options       = new QWidget(&Dialog);
			auto* options = new QGridLayout(Options);
			options->setContentsMargins(0, 0, 0, 0);
			auto* captions = new QHBoxLayout;
			Language->setMaximumWidth(Language->fontMetrics().horizontalAdvance("zh-Hant-TW    "));
			// The shelf comes first because it decides what the rest starts from. With one shelf there is nothing to choose.
			UsualLanguage = q(aLanguageValue);
			Shelf         = new quiet_combo(Options);
			Shelf->setObjectName("youtubeShelf");
			Shelf->setAccessibleName(tr("Shelf these videos land on"));
			enable_row_accessibility(Shelf->view());
			for (const auto& shelf : Host.shelves().Shelves) {
				Shelf->addItem(q(shelf.Name), QVariant::fromValue<qlonglong>(shelf.Id));
			}
			ShelfLabel = label(tr("Shelf"), Options);
			ShelfLabel->setBuddy(Shelf);
			captions->addWidget(ShelfLabel);
			Shelf->setMaximumWidth(220);
			captions->addWidget(Shelf);
			captions->addSpacing(Shelf->count() > 1 ? kRowInset : 0);
			ShelfLabel->setVisible(Shelf->count() > 1);
			Shelf->setVisible(Shelf->count() > 1);
			QObject::connect(Shelf, &QComboBox::activated, &Dialog, [this] { ShelfChosen = true; });
			QObject::connect(Shelf, &QComboBox::currentIndexChanged, &Dialog, [this] { follow_shelf(); });
			QObject::connect(Chess, &QCheckBox::clicked, &Dialog, [this] { ChessChosen = true; });
			auto* languageLabel = label(tr("Caption language"), Options);
			languageLabel->setBuddy(Language);
			captions->addWidget(languageLabel);
			captions->addWidget(Language);
			captions->addWidget(Refresh);
			captions->addWidget(Playlist);
			captions->addStretch();
			options->addLayout(captions, 0, 0, 1, 2);
			options->addWidget(Chess, 1, 0);
			options->addWidget(ChessHint, 1, 1);
			auto* coverage = new QHBoxLayout;
			coverage->addWidget(All);
			coverage->addWidget(Tabs);
			coverage->addStretch();
			options->addLayout(coverage, 2, 0, 1, 2);
			options->setColumnStretch(1, 1);
			Form->addWidget(Options);
			Navigation = new QHBoxLayout;
			Heading    = label(tr("Videos"), &Dialog);
			style_page_title(Heading);
			Previous = new quiet_button(tr("Previous"), &Dialog);
			Next     = new quiet_button(tr("Next"), &Dialog);
			Browse   = new quiet_button(tr("Browse selected playlist"), &Dialog);
			Browse->setObjectName("youtubeBrowsePlaylist");
			Navigation->addWidget(Heading, 1);
			Navigation->addWidget(Browse);
			Navigation->addWidget(Previous);
			Navigation->addWidget(Next);
			Form->addLayout(Navigation);
			PageProgress = new QProgressBar(&Dialog);
			PageProgress->setAccessibleName(tr("Discovering videos"));
			PageProgress->setRange(0, 0);
			Form->addWidget(PageProgress);
			Entries = new QTreeWidget(&Dialog);
			Entries->setObjectName("youtubeEntries");
			Entries->setAccessibleName("Discovered videos and playlists");
			Entries->setHeader(new quiet_header(Entries));
			Entries->setHeaderLabels({ "", "Type", "Availability" });
			style_flush(Entries);
			auto* header = Entries->header();
			header->setSectionsMovable(false);
			SelectPage = new QCheckBox(header->viewport());
			SelectPage->setObjectName("youtubeSelectPage");
			SelectPage->setAccessibleName("Select all videos on this page");
			SelectPage->setToolTip("Select or clear all videos on this page");
			SelectPage->setFocusPolicy(Qt::StrongFocus);
			auto*     headerLayout = new QHBoxLayout(header->viewport());
			const int margin       = header->style()->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, header) + 1;
			headerLayout->setContentsMargins(margin, 0, margin, 0);
			headerLayout->addWidget(SelectPage);
			auto* titleColumn = label(tr("Title"), header->viewport());
			style_muted(titleColumn);
			headerLayout->addWidget(titleColumn);
			headerLayout->addStretch();
			header->setMinimumHeight(SelectPage->sizeHint().height());
			enable_row_accessibility(Entries);
			Entries->setRootIsDecorated(false);
			Entries->setSelectionMode(QAbstractItemView::SingleSelection);
			header->setSectionResizeMode(0, QHeaderView::Stretch);
			header->setStretchLastSection(false);
			header->setSectionResizeMode(1, QHeaderView::ResizeToContents);
			header->setSectionResizeMode(2, QHeaderView::Stretch);
			Entries->setUniformRowHeights(true);
			Entries->setWordWrap(false);
			make_empty_hint(Entries, tr("The videos at this address appear here, ready to choose."))->setObjectName("youtubeEntriesHint");
			Form->addWidget(Entries, 1);
			Channels = new QPlainTextEdit(&Dialog);
			Channels->setObjectName("youtubeChannels");
			Channels->setAccessibleName(tr("YouTube channel URLs or handles, one per line"));
			Channels->setPlaceholderText(tr("https://www.youtube.com/@channel\n@anotherchannel"));
			style_paper(Channels);
			Channels->hide();
			Form->addWidget(Channels, 1);
			QObject::connect(Scope, &QTabBar::currentChanged, &Dialog, [this](int aIndex) {
				const bool bulk = aIndex == 1;
				Address->setVisible(!bulk);
				Entries->setVisible(!bulk);
				Channels->setVisible(bulk);
				Playlist->setVisible(!bulk);
				refresh();
				if (bulk) {
					Channels->setFocus();
				} else {
					Url->setFocus();

					Explanation->setText(Page.Entries.empty() ? tr("Enter a video, playlist or channel URL, then choose Discover.") : tr("Choose videos or import the entire source."));
				}
			});
			QObject::connect(Channels, &QPlainTextEdit::textChanged, &Dialog, [this] { check_channels(); });
			Explanation = label("Discover a source to choose videos or import an entire channel or playlist.", &Dialog);
			Explanation->setObjectName("youtubeStatus");
			Explanation->setWordWrap(true);
			Form->addWidget(Explanation);
			Buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &Dialog);
			Import  = Buttons->button(QDialogButtonBox::Ok);
			Import->setText("Import selected");
			Import->setEnabled(false);
			Buttons->button(QDialogButtonBox::Cancel)->setText("Close");
			Stop = new quiet_button(tr("Cancel discovery"), &Dialog);
			Buttons->addButton(Stop, QDialogButtonBox::ActionRole);
			auto* background = label(tr("Imports run in the background. Follow progress or add another source in Imports."), &Dialog);
			background->setWordWrap(true);
			style_muted(background);
			Form->addWidget(background);
			Form->addWidget(Buttons);

			DiscoverPage = [this](std::size_t aOffset) {
				if (!Discovering) {
					Host.resolve_youtube(Url->text().trimmed().toStdString(), aOffset, Playlist->isChecked());
				}
			};
			QObject::connect(Discover, &QPushButton::clicked, &Dialog, [this] { DiscoverPage(0); });
			QObject::connect(Previous, &QPushButton::clicked, &Dialog, [this] { DiscoverPage(Page.Offset >= 50 ? Page.Offset - 50 : 0); });
			QObject::connect(Next, &QPushButton::clicked, &Dialog, [this] { DiscoverPage(Page.Offset + 50); });
			const auto reset = [this] {
				All->setChecked(false);
				Host.cancel_source_discovery();
			};
			QObject::connect(Url, &QLineEdit::textChanged, &Dialog, reset);
			QObject::connect(Playlist, &QCheckBox::toggled, &Dialog, reset);
			QObject::connect(Chess, &QCheckBox::toggled, ChessHint, &QLabel::setVisible);
			propose_shelf(Host.shelves().landing());
			follow_shelf();
			QObject::connect(SelectPage, &QCheckBox::clicked, &Dialog, [this](bool aChecked) {
				const QSignalBlocker blocker(Entries);
				for (int n = 0; n < Entries->topLevelItemCount(); ++n) {
					auto* row = Entries->topLevelItem(n);
					if (row->flags().testFlag(Qt::ItemIsUserCheckable)) {
						row->setCheckState(0, aChecked ? Qt::Checked : Qt::Unchecked);
					}
				}
				update_selection(true);
			});
			QObject::connect(Entries, &QTreeWidget::itemChanged, &Dialog, [this](QTreeWidgetItem*, int aColumn) {
				if (aColumn == 0) {
					update_selection(true);
				}
			});
			QObject::connect(All, &QCheckBox::toggled, &Dialog, [this] {
				const QSignalBlocker blocker(Entries);
				for (int n = 0; n < Entries->topLevelItemCount(); ++n) {
					auto* row = Entries->topLevelItem(n);
					if (!row->data(0, Qt::CheckStateRole).isValid()) {
						continue;
					}
					if (All->isChecked()) {
						row->setData(0, Qt::UserRole + 1, row->checkState(0) == Qt::Checked);
						row->setCheckState(0, Qt::Checked);
					} else if (row->data(0, Qt::UserRole + 1).isValid()) {
						row->setCheckState(0, row->data(0, Qt::UserRole + 1).toBool() ? Qt::Checked : Qt::Unchecked);
					}
				}
				refresh();
				if (All->isChecked()) {
					Explanation->setText("All pages will be imported from the beginning. Completed videos are reused unless you refresh captions.");
				} else {
					Explanation->setText("Check the videos to import from this page.");
				}
			});
			QObject::connect(&Host, &host::source_changed, &Dialog, [this](const source_projection& aP) {
				Discovering = aP.Busy;
				if (Discovering) {
					Explanation->setText("Discovering YouTube source…");
					refresh();
					return;
				}
				Page = aP.Page;
				All->setChecked(false);
				show_page(Page);
				propose_shelf(aP.Shelf.value_or(Host.shelves().landing()));
				if (!aP.Error.empty()) {
					Explanation->setText(q(aP.Error));
				} else if (Page.Source.Kind == source_kind::channel_playlists) {
					Explanation->setText("Open one playlist to choose its videos or import it in full.");
				} else if (Page.Entries.empty()) {
					Explanation->setText("Enter a video, playlist or channel URL, then choose Discover.");
				} else {
					Explanation->setText(Page.Entries.size() > 5 ? "The first five videos are selected. Use the Title checkbox to select or clear this page." : "Check the videos you want to import.");
				}
				refresh();
			});
			QObject::connect(
				Entries, &QTreeWidget::itemActivated, &Dialog, [this](QTreeWidgetItem* aRow, int) {
					if (Discovering) {
						return;
					}
					auto target = aRow->data(0, Qt::UserRole).toString();
					try {
						if (plan_youtube_source(target.toStdString()).Kind != source_kind::video) {
							Url->setText(target);
							DiscoverPage(0);
						}
					} catch (const error& e) {
						Explanation->setText(q(e.what()));
					}
				});
			QObject::connect(Browse, &QPushButton::clicked, &Dialog, [this] {
				if (auto* row = Entries->currentItem()) {
					emit Entries->itemActivated(row, 0);
				}
			});
			QObject::connect(Buttons, &QDialogButtonBox::accepted, &Dialog, [this] { start(); });
			QObject::connect(Stop, &QPushButton::clicked, &Host, &host::cancel_source_discovery);
			QObject::connect(Buttons, &QDialogButtonBox::rejected, &Dialog, &QDialog::reject);
			QObject::connect(&Dialog, &QDialog::finished, &Dialog,
							 [this] { if (Discovering) { Host.cancel_source_discovery(); } });
			refresh();
		}
		/// Offers a shelf until a person picks one.
		void propose_shelf(shelf_id aShelf)
		{
			if (const auto index = Shelf->findData(QVariant::fromValue<qlonglong>(aShelf)); !ShelfChosen && index >= 0) {
				Shelf->setCurrentIndex(index);
			}
		}
		/// A shelf brings its language and chess choice, except where a person has already decided.
		void follow_shelf()
		{
			const auto* shelf = find_shelf(Host.shelves().Shelves, Shelf->currentData().toLongLong());
			if (!shelf) {
				return;
			}
			if (!Language->isModified()) {
				Language->setText(shelf->CaptionLanguage.empty() ? UsualLanguage : q(shelf->CaptionLanguage));
			}
			if (!ChessChosen) {
				Chess->setChecked(shelf->Chess);
			}
		}
		void show_page(const source_page& aPage)
		{
			const QSignalBlocker blocker(Entries);
			Entries->clear();
			Entries->headerItem()->setText(1, tr("Type"));
			Entries->headerItem()->setText(2, tr("Availability"));
			int videos{ };
			for (const auto& entry : aPage.Entries) {
				auto* row = new QTreeWidgetItem(Entries, { q(entry.Title), q(source_kind_name(entry.Source.Kind)), q(entry.Availability) });
				row->setToolTip(0, Qt::convertFromPlainText(q(entry.Title)));
				row->setData(0, Qt::UserRole, q(entry.Source.Url));
				if (entry.Source.Kind == source_kind::video) {
					row->setCheckState(0, All->isChecked() || videos++ < 5 ? Qt::Checked : Qt::Unchecked);
				}
			}
		}
		void update_selection(bool aAnnounce)
		{
			int videos{ };
			int checked{ };
			for (int n = 0; n < Entries->topLevelItemCount(); ++n) {
				const auto* row = Entries->topLevelItem(n);
				if (row->data(0, Qt::CheckStateRole).isValid()) {
					++videos;
					if (row->checkState(0) == Qt::Checked) {
						++checked;
					}
				}
			}
			const bool mixed = checked > 0 && checked < videos;
			SelectPage->setTristate(mixed);
			SelectPage->setCheckState(mixed ? Qt::PartiallyChecked : (checked ? Qt::Checked : Qt::Unchecked));
			const bool idle = !Discovering;
			SelectPage->setEnabled(idle && videos > 0 && !All->isChecked());
			if (idle) {
				Heading->setText(videos ? tr("Page %1, %2 of %3 selected").arg(Page.Offset / 50 + 1).arg(checked).arg(videos) : tr("Discover videos"));
			}
			Import->setEnabled(idle && checked > 0);
			SelectPage->setToolTip(All->isChecked() ? tr("Turn off whole-source import to edit the selection on this page.") : tr("Select or clear all videos on this page"));
			Import->setToolTip(checked ? QString{ } : tr("Select at least one video to import."));
			if (aAnnounce) {
				Explanation->setText(checked ? tr("Choose Import selected to import the checked videos.") : tr("Check at least one video to import."));
			}
		}
		void check_channels()
		{
			ChannelSources.clear();
			Import->setEnabled(false);
			Import->setText(tr("Queue channels"));
			Import->setToolTip({ });
			Heading->setText(tr("One channel URL or @handle per line"));
			Explanation->setText(tr("Each channel imports in full, in the order listed. Duplicate addresses are skipped."));
			if (Channels->document()->characterCount() > 410000) {
				Explanation->setText(tr("Paste up to 100 channel addresses."));
				return;
			}
			std::set<std::string> seen;
			int                   duplicates{ };
			int                   line = 0;
			for (const auto& text : Channels->toPlainText().split('\n')) {
				++line;
				auto url = text.trimmed().toStdString();
				if (url.empty()) {
					continue;
				}
				if (url.starts_with('@')) {
					url.insert(0, "https://www.youtube.com/");
				}
				try {
					auto source = plan_youtube_source(url);
					if (source.Kind != source_kind::channel || !source.Url.ends_with("/videos")) {
						throw error("invalid_channel");
					}
					if (seen.insert(source.Url).second) {
						ChannelSources.push_back(std::move(source));
					} else {
						++duplicates;
					}
				} catch (const error&) {
					Explanation->setText(tr("Line %1 needs a channel URL or @handle. Use Discover videos for a playlist or video.").arg(line));
					return;
				}
			}
			if (ChannelSources.size() > import_queue::Capacity) {
				Explanation->setText(tr("Add up to 100 channels at a time."));
				return;
			}
			if (duplicates) {
				Explanation->setText(duplicates == 1 ? tr("One duplicate skipped. Each channel imports in full, in the order listed.") : tr("%1 duplicates skipped. Each channel imports in full, in the order listed.").arg(duplicates));
			}
			if (!ChannelSources.empty()) {
				Import->setEnabled(true);
				Import->setText(ChannelSources.size() == 1 ? tr("Queue 1 channel") : tr("Queue %1 channels").arg(ChannelSources.size()));
			}
		}
		void refresh()
		{
			Scope->setEnabled(!Discovering);
			if (Scope->currentIndex() == 1) {
				All->hide();
				Tabs->show();
				Previous->hide();
				Next->hide();
				Browse->hide();
				check_channels();
				return;
			}
			const bool idle       = !Discovering;
			const bool collection = Page.Source.Kind == source_kind::channel || Page.Source.Kind == source_kind::playlist;
			const bool whole      = collection && All->isChecked();
			const bool channel    = Page.Source.Kind == source_kind::channel;
			All->setText(channel ? "Import entire channel" : "Import entire playlist");
			All->setVisible(collection);
			All->setEnabled(idle && collection);
			Tabs->setVisible(whole && channel && Page.Source.Url.ends_with("/videos"));
			Tabs->setEnabled(idle);
			Chess->setEnabled(idle);
			Language->setEnabled(idle);
			Shelf->setEnabled(idle);
			Playlist->setEnabled(idle);
			Refresh->setEnabled(idle);
			PageProgress->setVisible(Discovering);
			if (Discovering) {
				Heading->setText(tr("Discovering videos…"));
			}
			Stop->setVisible(Discovering);
			Previous->setVisible(Page.Offset || Page.HasMore);
			Next->setVisible(Page.Offset || Page.HasMore);
			Discover->setEnabled(idle && !Url->text().trimmed().isEmpty());
			Previous->setEnabled(idle && !whole && Page.Offset > 0);
			Next->setEnabled(idle && !whole && Page.HasMore);
			Browse->setVisible(Page.Source.Kind == source_kind::channel_playlists);
			Browse->setEnabled(idle);
			Entries->setEnabled(!Discovering);
			Import->setText(whole ? (channel ? "Import channel" : "Import playlist") : "Import selected");
			const QSignalBlocker blocker(Entries);
			for (int n = 0; n < Entries->topLevelItemCount(); ++n) {
				auto* row   = Entries->topLevelItem(n);
				auto  flags = row->flags();
				flags.setFlag(Qt::ItemIsUserCheckable, idle && !whole && row->data(0, Qt::CheckStateRole).isValid());
				row->setFlags(flags);
			}
			update_selection(false);
		}
		void start()
		{
			if (Discovering) {
				return;
			}
			const auto     language = Language->text().trimmed().toStdString();
			const shelf_id shelf    = Shelf->currentData().toLongLong();
			if (!valid_caption_language(language)) {
				Explanation->setText(tr("Enter a caption language such as en or zh-Hant."));
				Language->setFocus();
				return;
			}
			if (Scope->currentIndex() == 1) {
				if (Import->isEnabled() && Host.import_channels(ChannelSources, language, Refresh->isChecked(), Chess->isChecked(), Tabs->isChecked(), shelf)) {
					Dialog.accept();
				} else {
					Explanation->setText(tr("Too many imports. Remove paused entries in Imports or add fewer channels."));
				}
				return;
			}
			std::vector<std::string> selected;
			const bool               all = All->isChecked();
			if (!all) {
				for (int n = 0; n < Entries->topLevelItemCount(); ++n) {
					auto* row = Entries->topLevelItem(n);
					if (row->checkState(0) == Qt::Checked) {
						selected.push_back(row->data(0, Qt::UserRole).toString().toStdString());
					}
				}
				if (selected.empty()) {
					Explanation->setText("Check at least one video.");
					return;
				}
			}
			if (Host.import_collection(Page, std::move(selected), language, Refresh->isChecked(), all, Chess->isChecked(), Tabs->isVisible() && Tabs->isChecked(), shelf)) {
				Dialog.accept();
			} else {
				Explanation->setText(tr("The queue is full. Remove a paused entry in Imports and try again."));
			}
		}
	};
	you_tube_dialog::you_tube_dialog(host& aHost, std::string aLanguage, QWidget* aParent)
		: QDialog(aParent)
		, Impl(std::make_unique<impl>(*this, aHost, std::move(aLanguage)))
	{ }
	you_tube_dialog::~you_tube_dialog() = default;
} // namespace fim::qt
