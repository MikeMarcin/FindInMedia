#include "fim/youtube_dialog.hpp"
#include "fim/accessibility.hpp"
#include "fim/ui_kit.hpp"
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStyle>
#include <QTextDocument>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
namespace fim::qt {
	namespace {
		// Native Cocoa progress layers can disappear when the dialog is composited.
		// Keep the accessible QProgressBar range and draw the track with the active palette.
		class import_progress final : public QProgressBar
		{
		public:
			using QProgressBar::QProgressBar;

		protected:
			void paintEvent(QPaintEvent*) override
			{
				QPainter painter(this);
				painter.setRenderHint(QPainter::Antialiasing);
				const auto   thickness = std::max(4, fontMetrics().height() / 2);
				const QRectF track(0, (height() - thickness) / 2.0, width(), thickness);
				QPainterPath clip;
				clip.addRoundedRect(track, thickness / 2.0, thickness / 2.0);
				painter.setClipPath(clip);
				painter.fillRect(track, palette().mid());
				if (maximum() == minimum()) {
					painter.fillRect(track, QBrush(palette().color(QPalette::Accent), Qt::BDiagPattern));
					return;
				}
				const auto fraction = static_cast<double>(value() - minimum()) / (maximum() - minimum());
				if (fraction > 0) {
					auto fill = track;
					fill.setWidth(fraction * track.width());
					if (isRightToLeft()) {
						fill.moveRight(track.right());
					}
					painter.fillRect(fill, palette().brush(QPalette::Accent));
				}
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
		std::string                      BatchId;
		bool                             Importing{ }, Discovering{ }, Retry{ };
		std::string                      Displayed;
		std::function<void(std::size_t)> DiscoverPage;
		QVBoxLayout*                     Form;
		QWidget *                        Options, *Activity;
		QLabel *                         Heading, *Counts, *Warning;
		QProgressBar*                    PageProgress;
		struct active_video
		{
			QLabel*       Title;
			QLabel*       Detail;
			QProgressBar* Bar;
		};
		std::array<active_video, 2> Active{ };
		QPushButton*                Issues;
		QStringList                 Problems;
		QLineEdit *                 Url, *Language;
		QCheckBox *                 Playlist, *Refresh;
		QCheckBox *                 All, *Chess, *Tabs, *SelectPage;
		QLabel*                     ChessHint;
		QHBoxLayout*                Navigation;
		QPushButton *               Discover, *Previous, *Next, *Browse, *Import, *Stop, *Resume;
		QTreeWidget*                Entries;
		QLabel*                     Explanation;
		QDialogButtonBox*           Buttons;
		impl(you_tube_dialog& aD, host& aH, std::string aLanguageValue)
			: Dialog(aD)
			, Host(aH)
		{
			Dialog.setObjectName("youtubeImport");
			Dialog.setWindowTitle("Import from YouTube");
			Dialog.resize(900, 630);
			Form = new QVBoxLayout(&Dialog);
			Url  = new QLineEdit(&Dialog);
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
			Chess = new QCheckBox(tr("Chess content · Index board positions"), &Dialog);
			Chess->setObjectName("youtubeChess");
			ChessHint = label(tr("Scans the full video using a temporary download."), &Dialog);
			ChessHint->setWordWrap(true);
			ChessHint->hide();
			Chess->setToolTip(tr("Only analyze videos you have permission to process. Captions are optional."));
			auto* address = new QHBoxLayout;
			Discover      = new QPushButton(tr("Discover"), &Dialog);
			Discover->setObjectName("youtubeDiscover");
			auto* sourceLabel = label(tr("Source URL"), &Dialog);
			sourceLabel->setBuddy(Url);
			address->addWidget(sourceLabel);
			address->addWidget(Url, 1);
			address->addWidget(Discover);
			Form->addLayout(address);
			Options       = new QWidget(&Dialog);
			auto* options = new QGridLayout(Options);
			options->setContentsMargins(0, 0, 0, 0);
			auto* captions = new QHBoxLayout;
			Language->setMaximumWidth(Language->fontMetrics().horizontalAdvance("zh-Hant-TW  "));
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
			options->addWidget(All, 2, 0);
			options->addWidget(Tabs, 2, 1);
			options->setColumnStretch(1, 1);
			Form->addWidget(Options);
			Navigation = new QHBoxLayout;
			Heading    = label(tr("Videos"), &Dialog);
			style_page_title(Heading);
			Previous = new QPushButton(tr("Previous"), &Dialog);
			Next     = new QPushButton(tr("Next"), &Dialog);
			Browse   = new QPushButton(tr("Browse selected playlist"), &Dialog);
			Browse->setObjectName("youtubeBrowsePlaylist");
			Navigation->addWidget(Heading, 1);
			Navigation->addWidget(Browse);
			Navigation->addWidget(Previous);
			Navigation->addWidget(Next);
			Form->addLayout(Navigation);
			Activity       = new QWidget(&Dialog);
			auto* progress = new QGridLayout(Activity);
			progress->setContentsMargins(0, 0, 0, 0);
			Counts = label({ }, Activity);
			Counts->setObjectName("youtubeCounts");
			PageProgress = new import_progress(Activity);
			PageProgress->setAccessibleName(tr("Current page progress"));
			PageProgress->setObjectName("youtubeProgress");
			PageProgress->setTextVisible(false);
			progress->addWidget(Counts, 0, 0, 1, 3);
			progress->addWidget(PageProgress, 1, 0, 1, 3);
			int line = 2;
			for (auto& video : Active) {
				video.Title = make_elided_label({ }, Activity);
				video.Title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
				video.Detail = label({ }, Activity);
				video.Bar    = new import_progress(Activity);
				video.Bar->setTextVisible(false);
				video.Bar->setObjectName("youtubeVideoProgress");
				video.Bar->setToolTip(tr("Estimated progress across scanning and verification. Verification revisits earlier positions."));
				progress->addWidget(video.Title, line, 0);
				progress->addWidget(video.Bar, line, 1);
				progress->addWidget(video.Detail, line, 2);
				++line;
			}
			progress->setColumnStretch(0, 3);
			progress->setColumnStretch(1, 2);
			Form->addWidget(Activity);
			Warning = label({ }, &Dialog);
			Warning->setObjectName("youtubeWarning");
			Warning->setWordWrap(true);
			Warning->hide();
			Form->addWidget(Warning);
			Entries = new QTreeWidget(&Dialog);
			Entries->setObjectName("youtubeEntries");
			Entries->setAccessibleName("Discovered videos and playlists");
			Entries->setHeaderLabels({ "", "Type", "Availability / import outcome" });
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
			headerLayout->addWidget(label(tr("Title"), header->viewport()));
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
			Form->addWidget(Entries, 1);
			Explanation = label("Discover a source to choose videos or import an entire channel or playlist.", &Dialog);
			Explanation->setObjectName("youtubeStatus");
			Explanation->setWordWrap(true);
			Form->addWidget(Explanation);
			Buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &Dialog);
			Import  = Buttons->button(QDialogButtonBox::Ok);
			Import->setText("Import selected");
			Import->setEnabled(false);
			Buttons->button(QDialogButtonBox::Cancel)->setText("Close");
			Stop = new QPushButton("Cancel import", &Dialog);
			Stop->setEnabled(false);
			Resume = new QPushButton("Resume unfinished", &Dialog);
			Resume->setEnabled(false);
			Buttons->addButton(Stop, QDialogButtonBox::ActionRole);
			Buttons->addButton(Resume, QDialogButtonBox::ActionRole);
			Issues = new QPushButton(tr("Review issues…"), &Dialog);
			Issues->setObjectName("youtubeIssues");
			Issues->hide();
			Buttons->addButton(Issues, QDialogButtonBox::ActionRole);
			QObject::connect(Issues, &QPushButton::clicked, &Dialog, [this] {
				QDialog details(&Dialog);
				details.setWindowTitle(tr("Import issues"));
				auto* layout = new QVBoxLayout(&details);
				auto* text   = new QPlainTextEdit(&details);
				text->setReadOnly(true);
				text->setPlainText(Problems.join("\n\n"));
				text->setAccessibleName(tr("Videos and recovery steps"));
				auto* close = new QDialogButtonBox(QDialogButtonBox::Close, &details);
				QObject::connect(close, &QDialogButtonBox::rejected, &details, &QDialog::reject);
				layout->addWidget(text);
				layout->addWidget(close);
				details.resize(570, 320);
				details.exec();
			});
			Form->addWidget(Buttons);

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
				if (!All->isChecked() && Displayed != Page.Snapshot) {
					show_page(Page);
				}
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
				reset_activity();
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
					Explanation->setText(Page.Entries.size() > 5 ? "The first five videos are selected. Use the Title checkbox to select or clear this page." : "Check the videos you want to import.");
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
					refresh();
				}
				show_progress(aBatch);
				Explanation->setToolTip("Caption batch " + q(aBatch.Id));
			});
			QObject::connect(&Host, &host::operation_changed, &Dialog, [this](const operation_projection& aP) {
				const bool changed = Importing != aP.Busy;
				Importing          = aP.Busy;
				if (!Importing) {
					Retry = aP.Error && !BatchId.empty();
				}
				if (!Importing && Warning->isVisible()) {
					Warning->hide();
				}
				if (changed || !Importing || BatchId.empty()) {
					Explanation->setText(q(aP.Message).simplified().left(320));
					refresh();
				}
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
					reset_activity();
					Host.resume_youtube(BatchId);
				}
			});
			QObject::connect(Buttons, &QDialogButtonBox::rejected, &Dialog, &QDialog::reject);
			QObject::connect(&Dialog, &QDialog::finished, &Dialog,
							 [this] { if (Discovering) { Host.cancel_source_discovery(); } });
			refresh();
		}
		void reset_activity()
		{
			Problems.clear();
			Issues->hide();
			Warning->hide();
			Counts->clear();
			PageProgress->setRange(0, 0);
			for (auto& video : Active) {
				video.Title->hide();
				video.Detail->hide();
				video.Bar->hide();
			}
		}
		void add_issue(const QString& aTitle, const QString& aProblem)
		{
			const auto message = aTitle + "\n" + aProblem.simplified().left(360);
			if (!Problems.contains(message) && Problems.size() < 100) {
				Problems.append(message);
				Issues->setText(tr("Review issues (%1)…").arg(Problems.size()));
				Issues->show();
			}
		}
		static QString caption_status(const batch_item& aItem, bool aPaused)
		{
			if (aPaused && (aItem.State == "pending" || aItem.Error.starts_with("HTTP Error 429"))) {
				return tr("Paused");
			}
			if (aItem.State == "imported") {
				return tr("Ready");
			}
			if (aItem.State == "skipped") {
				return tr("Saved");
			}
			if (aItem.State == "pending") {
				return tr("Queued");
			}
			return aItem.State == "failed" ? tr("Failed") : tr("Cancelled");
		}
		void show_progress(const caption_batch& aBatch)
		{
			const bool chess  = !aBatch.Items.empty() && !aBatch.Items.front().ChessState.empty();
			const bool paused = aBatch.CaptionsPaused || std::any_of(aBatch.Items.begin(), aBatch.Items.end(), [](const auto& aItem) {
									return aItem.Error.starts_with("HTTP Error 429");
								});
			Warning->setVisible(paused);
			if (paused) {
				Warning->setText(chess ? tr("YouTube paused captions (HTTP 429). Chess analysis continues. Retry captions later.") : tr("YouTube paused captions (HTTP 429). Wait before resuming."));
			}
			Entries->headerItem()->setText(1, chess ? tr("Captions") : tr("Type"));
			Entries->headerItem()->setText(2, chess ? tr("Chess analysis") : tr("Caption status"));
			int       ready{ }, failed{ }, queued{ }, active{ }, amount{ };
			const int count = static_cast<int>(aBatch.Items.size());
			for (const auto& item : aBatch.Items) {
				const auto  title    = q(item.Entry.Title).simplified();
				const bool  fetching = !chess && !aBatch.ActiveCaption.empty() && aBatch.ActiveCaption == item.Entry.Source.Url;
				const auto& state    = chess ? item.ChessState : item.State;
				const auto  captions = caption_status(item, paused);
				auto        status   = chess ? q(item.ChessDetail) : captions;
				if (fetching) {
					status = tr("Fetching captions");
				}
				if (state == "done" || state == "skipped" || state == "imported") {
					++ready;
					amount += 1000;
				} else if (state == "failed") {
					++failed;
					amount += 1000;
					const auto reason = q(chess ? item.ChessError : item.Error).simplified().section(". ", 0, 0);
					status            = tr("Failed · %1").arg(reason);
				} else if (!fetching && (state == "queued" || state == "pending" || state == "cancelled")) {
					++queued;
					if (chess && status.isEmpty()) {
						status = tr("Queued");
					}
				} else if (active < static_cast<int>(Active.size())) {
					auto&      video = Active[static_cast<std::size_t>(active++)];
					const auto value = item.ChessProgress;
					video.Title->setText(title);
					video.Title->setToolTip(Qt::convertFromPlainText(title));
					video.Bar->setAccessibleName(title);
					video.Bar->setRange(0, value < 0 ? 0 : 1000);
					if (value >= 0) {
						amount += value;
						video.Bar->setValue(value);
						status += tr(" · %1%").arg(value / 10);
					}
					video.Detail->setText(status);
				}
				if (!item.Error.empty() && item.State == "failed") {
					add_issue(title, tr("Captions · %1").arg(q(item.Error)));
				}
				if (!item.ChessError.empty()) {
					add_issue(title, tr("Chess · %1").arg(q(item.ChessError)));
				}
				for (int n = 0; n < Entries->topLevelItemCount(); ++n) {
					auto* row = Entries->topLevelItem(n);
					if (row->data(0, Qt::UserRole).toString() != q(item.Entry.Source.Url)) {
						continue;
					}
					if (chess) {
						row->setText(1, captions);
						row->setToolTip(1, Qt::convertFromPlainText(q(item.Error)));
					}
					row->setText(2, status);
					row->setToolTip(2, Qt::convertFromPlainText(status));
					break;
				}
			}
			for (std::size_t i = 0; i < Active.size(); ++i) {
				const bool visible = i < static_cast<std::size_t>(active);
				Active[i].Title->setVisible(visible);
				Active[i].Bar->setVisible(visible);
				Active[i].Detail->setVisible(visible);
			}
			const auto stage = chess ? tr("Indexing chess positions") : tr("Importing captions");
			if (All->isChecked() && Page.Source.Kind == source_kind::channel) {
				const auto tab = aBatch.Page.Source.Url.ends_with("/shorts") ? tr("Shorts") : aBatch.Page.Source.Url.ends_with("/streams") ? tr("Live streams")
																																		   : tr("Videos");
				Heading->setText(stage + "  ·  " + tab);
			} else {
				Heading->setText(stage);
			}
			Counts->setText(tr("Page %1    ·    %2 of %3 finished    ·    %4 ready    ·    %5 failed    ·    %6 active    ·    %7 queued")
								.arg(aBatch.Page.Offset / 50 + 1)
								.arg(ready + failed)
								.arg(count)
								.arg(ready)
								.arg(failed)
								.arg(active)
								.arg(queued));
			PageProgress->setRange(0, count * 1000);
			PageProgress->setValue(amount);
			if (Importing) {
				Explanation->setText(tr("Completed work is saved. You can cancel and resume later."));
			}
		}
		void show_page(const source_page& aPage)
		{
			const QSignalBlocker blocker(Entries);
			Entries->clear();
			Displayed = aPage.Snapshot;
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
			const bool idle = !Discovering && !Importing;
			SelectPage->setEnabled(idle && videos > 0 && !All->isChecked());
			if (idle) {
				Heading->setText(videos ? tr("Page %1   ·   %2 of %3 selected").arg(Page.Offset / 50 + 1).arg(checked).arg(videos) : tr("Discover videos"));
			}
			Import->setEnabled(idle && checked > 0);
			SelectPage->setToolTip(All->isChecked() ? tr("Turn off whole-source import to edit the selection on this page.") : tr("Select or clear all videos on this page"));
			Import->setToolTip(checked ? QString{ } : tr("Select at least one video to import."));
			if (aAnnounce) {
				Explanation->setText(checked ? tr("Choose Import selected to import the checked videos.") : tr("Check at least one video to import."));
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
			Url->setReadOnly(Importing);
			if (Importing && Url->hasFocus()) {
				Url->clearFocus();
			}
			Language->setEnabled(idle);
			Playlist->setEnabled(idle);
			Refresh->setEnabled(idle);
			Options->setVisible(!Importing);
			Activity->setVisible(!idle);
			Discover->setVisible(!Importing);
			if (Discovering || (Importing && BatchId.empty())) {
				Heading->setText(Discovering ? tr("Discovering videos…") : tr("Preparing import…"));
				PageProgress->setRange(0, 0);
			}
			Stop->setText(Discovering ? tr("Cancel discovery") : tr("Cancel import"));
			Stop->setVisible(!idle);
			Stop->setEnabled(!idle);
			Buttons->button(QDialogButtonBox::Cancel)->setText(Importing ? tr("Run in background") : tr("Close"));
			Resume->setVisible(idle && Retry);
			Import->setVisible(idle);
			Previous->setVisible(!Importing && (Page.Offset || Page.HasMore));
			Next->setVisible(!Importing && (Page.Offset || Page.HasMore));
			Resume->setEnabled(idle && Retry);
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
			reset_activity();
			Host.import_collection(Page, std::move(selected), Language->text().trimmed().toStdString(), !aRetry && Refresh->isChecked(), all, Chess->isChecked(), Tabs->isVisible() && Tabs->isChecked());
		}
	};
	you_tube_dialog::you_tube_dialog(host& aHost, std::string aLanguage, QWidget* aParent)
		: QDialog(aParent)
		, Impl(std::make_unique<impl>(*this, aHost, std::move(aLanguage)))
	{ }
	you_tube_dialog::~you_tube_dialog() = default;
} // namespace fim::qt
