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
#include <QTextDocument>
#include <QTreeWidget>
#include <algorithm>
namespace fim::qt {
	namespace {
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
		std::string                      BatchId;
		bool                             Importing{ }, Discovering{ }, Retry{ };
		std::string                      Displayed;
		std::function<void(std::size_t)> DiscoverPage;
		QFormLayout*                     Form;
		QLineEdit *                      Url, *Language;
		QCheckBox *                      Playlist, *Refresh;
		QCheckBox *                      All, *Chess, *Tabs;
		QLabel*                          ChessHint;
		QHBoxLayout*                     Navigation;
		QPushButton *                    Discover, *Previous, *Next, *Browse, *Import, *Stop, *Resume;
		QTreeWidget*                     Entries;
		QLabel*                          Explanation;
		QDialogButtonBox*                Buttons;
		impl(you_tube_dialog& aD, host& aH, std::string aLanguageValue)
			: Dialog(aD)
			, Host(aH)
		{
			Dialog.setObjectName("youtubeImport");
			Dialog.setWindowTitle("Import from YouTube");
			Dialog.resize(870, 610);
			Form = new QFormLayout(&Dialog);
			Form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
			Url = new QLineEdit(&Dialog);
			Url->setObjectName("youtubeUrl");
			Url->setPlaceholderText("YouTube video, playlist or channel URL");
			Url->setMaxLength(4096);
			Url->setAccessibleName("YouTube video, playlist or channel URL");
			Language = new QLineEdit(q(aLanguageValue), &Dialog);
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
			Chess = new QCheckBox("Chess content · Index board positions", &Dialog);
			Chess->setObjectName("youtubeChess");
			ChessHint = label("Chess analysis downloads video temporarily and scans the first 10 minutes of each video. Only import media you may process.", &Dialog);
			ChessHint->setWordWrap(true);
			ChessHint->hide();
			Form->addRow("Source URL", Url);
			Form->addRow("Caption language", Language);
			Form->addRow(Playlist);
			Form->addRow(Refresh);
			Form->addRow(All);
			Form->addRow(Tabs);
			Form->addRow(Chess);
			Form->addRow(ChessHint);
			Navigation = new QHBoxLayout;
			Discover   = new QPushButton("Discover", &Dialog);
			Discover->setObjectName("youtubeDiscover");
			Previous = new QPushButton("Previous", &Dialog);
			Next     = new QPushButton("Next", &Dialog);
			Previous->setEnabled(false);
			Next->setEnabled(false);
			Navigation->addWidget(Discover);
			Navigation->addWidget(Previous);
			Navigation->addWidget(Next);
			Browse = new QPushButton("Browse selected playlist", &Dialog);
			Browse->setObjectName("youtubeBrowsePlaylist");
			Navigation->addWidget(Browse);
			Form->addRow(Navigation);
			Entries = new QTreeWidget(&Dialog);
			Entries->setObjectName("youtubeEntries");
			Entries->setAccessibleName("Discovered videos and playlists");
			Entries->setHeaderLabels({ "Select / title", "Type", "Availability / import outcome" });
			enable_row_accessibility(Entries);
			Entries->setRootIsDecorated(false);
			Entries->setSelectionMode(QAbstractItemView::SingleSelection);
			Entries->header()->setSectionResizeMode(0, QHeaderView::Stretch);
			Entries->header()->setStretchLastSection(false);
			Entries->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
			Entries->header()->setSectionResizeMode(2, QHeaderView::Stretch);
			Entries->setUniformRowHeights(true);
			Entries->setWordWrap(false);
			Form->addRow(Entries);
			Explanation = label("Discover a source to choose videos or import an entire channel or playlist.", &Dialog);
			Explanation->setObjectName("youtubeStatus");
			Explanation->setWordWrap(true);
			Form->addRow(Explanation);
			Buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &Dialog);
			Import  = Buttons->button(QDialogButtonBox::Ok);
			Import->setText("Import selected");
			Import->setEnabled(false);
			Buttons->button(QDialogButtonBox::Cancel)->setText("Close");
			Stop = new QPushButton("Cancel current job", &Dialog);
			Stop->setEnabled(false);
			Resume = new QPushButton("Resume unfinished", &Dialog);
			Resume->setEnabled(false);
			Buttons->addButton(Stop, QDialogButtonBox::ActionRole);
			Buttons->addButton(Resume, QDialogButtonBox::ActionRole);
			Form->addRow(Buttons);

			DiscoverPage = [this](std::size_t aOffset) {
				if (!Importing && !Discovering) {
					Host.resolve_youtube(Url->text().trimmed().toStdString(), aOffset, Playlist->isChecked());
				}
			};
			QObject::connect(Discover, &QPushButton::clicked, &Dialog, [this] { DiscoverPage(0); });
			QObject::connect(Previous, &QPushButton::clicked, &Dialog, [this] { DiscoverPage(Page.Offset >= 50 ? Page.Offset - 50 : 0); });
			QObject::connect(Next, &QPushButton::clicked, &Dialog, [this] { DiscoverPage(Page.Offset + 50); });
			const auto reset = [this] {
				Retry = false;
				BatchId.clear();
				All->setChecked(false);
				Host.cancel_source_discovery();
			};
			QObject::connect(Url, &QLineEdit::textChanged, &Dialog, reset);
			QObject::connect(Playlist, &QCheckBox::toggled, &Dialog, reset);
			QObject::connect(Chess, &QCheckBox::toggled, ChessHint, &QLabel::setVisible);
			QObject::connect(All, &QCheckBox::toggled, &Dialog, [this] {
				if (!All->isChecked() && Displayed != Page.Snapshot) {
					show_page(Page);
				}
				for (int n = 0; n < Entries->topLevelItemCount(); ++n) {
					auto* row = Entries->topLevelItem(n);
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
				Page  = aP.Page;
				Retry = false;
				BatchId.clear();
				All->setChecked(false);
				show_page(Page);
				if (!aP.Error.empty()) {
					Explanation->setText(q(aP.Error));
				} else if (Page.Source.Kind == source_kind::channel_playlists) {
					Explanation->setText("Open one playlist to choose its videos or import it in full.");
				} else if (Page.Entries.empty()) {
					Explanation->setText("Enter a video, playlist or channel URL, then choose Discover.");
				} else {
					Explanation->setText(Page.Entries.size() > 5 ? "Check videos on this page or import the entire source. The first five are checked." : "Check the videos you want to import.");
				}
				refresh();
			});
			QObject::connect(
				Entries, &QTreeWidget::itemActivated, &Dialog, [this](QTreeWidgetItem* aRow, int) {
					if (Importing || Discovering) {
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
			QObject::connect(Buttons, &QDialogButtonBox::accepted, &Dialog, [this] { start(false); });
			QObject::connect(&Host, &host::caption_batch_changed, &Dialog, [this](const caption_batch& aBatch) {
				if (aBatch.Id.empty()) {
					return;
				}
				BatchId = aBatch.Id;
				if (Displayed != aBatch.Page.Snapshot) {
					show_page(aBatch.Page);
				}
				for (const auto& item : aBatch.Items) {

					for (int n = 0; n < Entries->topLevelItemCount(); ++n) {
						auto* row = Entries->topLevelItem(n);
						if (row->data(0, Qt::UserRole).toString() != q(item.Entry.Source.Url)) {
							continue;
						}
						QString status = q(item.State);

						if (!item.ChessState.empty()) {
							status += " · Chess " + q(item.ChessState);
						}
						if (!item.Error.empty()) {
							status += " · " + q(item.Error).simplified().left(170);
						}
						if (!item.ChessError.empty()) {
							status += " · " + q(item.ChessError).simplified().left(140);
						}
						row->setText(2, status);
						row->setToolTip(2, Qt::convertFromPlainText(status));
					}
				}
				Explanation->setToolTip("Caption batch " + q(aBatch.Id));
			});
			QObject::connect(&Host, &host::operation_changed, &Dialog, [this](const operation_projection& aP) {
				Importing = aP.Busy;
				if (!Importing) {
					Retry = aP.Error && !BatchId.empty();
				}
				Explanation->setText(q(aP.Message).simplified().left(320));
				refresh();
			});
			QObject::connect(Stop, &QPushButton::clicked, &Dialog, [this] {
				if (Discovering) {
					Host.cancel_source_discovery();
				}
				if (Importing) {
					Host.cancel_operation();
				}
			});
			QObject::connect(Resume, &QPushButton::clicked, &Dialog, [this] {
				if (All->isChecked() || Chess->isChecked()) {
					start(true);
				} else {
					Host.resume_youtube(BatchId);
				}
			});
			QObject::connect(Buttons, &QDialogButtonBox::rejected, &Dialog, &QDialog::reject);
			QObject::connect(&Dialog, &QDialog::finished, &Dialog,
							 [this] { if(Discovering){ Host.cancel_source_discovery();
} });
			refresh();
		}
		void show_page(const source_page& aPage)
		{
			Entries->clear();
			Displayed = aPage.Snapshot;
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
		void refresh()
		{
			const bool idle       = !Discovering && !Importing;
			const bool collection = Page.Source.Kind == source_kind::channel || Page.Source.Kind == source_kind::playlist;
			const bool whole      = collection && All->isChecked();
			const bool channel    = Page.Source.Kind == source_kind::channel;
			All->setText(channel ? "Import entire channel" : "Import entire playlist");
			All->setVisible(collection);
			All->setEnabled(idle && collection);
			Tabs->setVisible(whole && channel && Page.Source.Url.ends_with("/videos"));
			Tabs->setEnabled(idle);
			Chess->setEnabled(idle);
			Url->setEnabled(!Importing);
			Language->setEnabled(idle);
			Playlist->setEnabled(idle);
			Refresh->setEnabled(idle);
			Stop->setEnabled(!idle);
			Resume->setEnabled(idle && Retry);
			Discover->setEnabled(idle && !Url->text().trimmed().isEmpty());
			Previous->setEnabled(idle && !whole && Page.Offset > 0);
			Next->setEnabled(idle && !whole && Page.HasMore);
			Browse->setVisible(Page.Source.Kind == source_kind::channel_playlists);
			Browse->setEnabled(idle);
			Entries->setEnabled(!Discovering);
			Import->setText(whole ? (channel ? "Import channel" : "Import playlist") : "Import selected");
			Import->setEnabled(idle && std::any_of(Page.Entries.begin(), Page.Entries.end(), [](const auto& aE) { return aE.Source.Kind == source_kind::video; }));
			for (int n = 0; n < Entries->topLevelItemCount(); ++n) {
				auto* row   = Entries->topLevelItem(n);
				auto  flags = row->flags();
				flags.setFlag(Qt::ItemIsUserCheckable, idle && !whole);
				row->setFlags(flags);
			}
		}
		void start(bool aRetry)
		{
			if (Importing || Discovering) {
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
			Retry = false;
			BatchId.clear();
			Host.import_collection(Page, std::move(selected), Language->text().trimmed().toStdString(), !aRetry && Refresh->isChecked(), all, Chess->isChecked(), Tabs->isVisible() && Tabs->isChecked());
		}
	};
	you_tube_dialog::you_tube_dialog(host& aHost, std::string aLanguage, QWidget* aParent)
		: QDialog(aParent)
		, Impl(std::make_unique<impl>(*this, aHost, std::move(aLanguage)))
	{ }
	you_tube_dialog::~you_tube_dialog() = default;
} // namespace fim::qt
