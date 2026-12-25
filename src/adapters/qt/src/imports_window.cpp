#include "fim/imports_window.hpp"
#include "fim/accessibility.hpp"
#include "fim/appearance.hpp"
#include "fim/ui_kit.hpp"
#include <QAction>
#include <QDateTime>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListView>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QTabWidget>
#include <QTableView>
#include <QTextDocument>
#include <algorithm>
#include <array>

namespace fim::qt {
	namespace {
		QString q(const std::string& aText) { return QString::fromStdString(aText); }
		QString tr(const char* aText) { return QCoreApplication::translate("Imports", aText); }
		QLabel* label(QWidget* aOwner)
		{
			auto* value = new QLabel(aOwner);
			value->setTextFormat(Qt::PlainText);
			value->setWordWrap(true);
			value->setMinimumWidth(0);
			value->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
			return value;
		}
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
		QString retry_time(std::int64_t aTime)
		{
			return QLocale().toString(QDateTime::fromMSecsSinceEpoch(aTime), "ddd HH:mm");
		}
		QString state_label(const import_job& aJob, bool aHold)
		{
			switch (aJob.State) {
			case import_state::queued:    return aHold && aJob.waits_for_captions() ? tr("Waiting for captions") : tr("Queued");
			case import_state::running:   return tr("Running");
			case import_state::stopping:  return tr("Pausing…");
			case import_state::paused:    return tr("Paused");
			case import_state::attention: return aJob.Limited ? tr("Rate limited") : tr("Needs attention");
			case import_state::complete:  return tr("Completed");
			}
			return { };
		}
		class source_delegate final : public QStyledItemDelegate
		{
		public:
			using QStyledItemDelegate::QStyledItemDelegate;
			QSize sizeHint(const QStyleOptionViewItem& aOption, const QModelIndex&) const override
			{
				return { 1, 2 * aOption.fontMetrics.height() + 24 };
			}
			void paint(QPainter* aPainter, const QStyleOptionViewItem& aOption, const QModelIndex& aIndex) const override
			{
				const auto& colors   = current_theme_colors();
				const bool  selected = aOption.state.testFlag(QStyle::State_Selected);
				const auto& palette  = aOption.palette;
				const auto  box      = aOption.rect.adjusted(12, 8, -12, -8);
				aPainter->save();
				aPainter->setClipRect(aOption.rect);
				paint_row_ground(aPainter, aOption);
				const auto text = aIndex.data().toString();
				auto       font = aOption.font;
				font.setWeight(QFont::DemiBold);
				aPainter->setFont(font);
				aPainter->setPen(selected ? palette.color(QPalette::HighlightedText) : palette.color(QPalette::WindowText));
				aPainter->drawText(box, Qt::AlignTop | Qt::AlignLeft, QFontMetrics(font).elidedText(text.section('\n', 0, 0), Qt::ElideRight, box.width()));
				aPainter->setFont(aOption.font);
				const auto state = static_cast<import_state>(aIndex.data(Qt::UserRole + 1).toInt());
				const auto color = state == import_state::attention ? colors.Caution : state == import_state::running ? colors.Accent
					: state == import_state::complete                                                                 ? colors.Positive
																													  : palette.color(QPalette::PlaceholderText);
				aPainter->setRenderHint(QPainter::Antialiasing);
				aPainter->setBrush(selected ? palette.color(QPalette::HighlightedText) : color);
				aPainter->setPen(Qt::NoPen);
				aPainter->drawEllipse(QPoint(box.left() + 4, box.bottom() - aOption.fontMetrics.height() / 2), 3, 3);
				aPainter->setPen(selected ? palette.color(QPalette::HighlightedText) : palette.color(QPalette::PlaceholderText));
				aPainter->drawText(box.adjusted(14, 0, 0, 0), Qt::AlignBottom | Qt::AlignLeft, aOption.fontMetrics.elidedText(text.section('\n', 1), Qt::ElideRight, box.width() - 14));
				aPainter->restore();
			}
		};

		QTableView* table(QWidget* aParent, const QString& aName, const QStringList& aLabels)
		{
			auto* view  = new QTableView(aParent);
			auto* model = new QStandardItemModel(0, static_cast<int>(aLabels.size()), view);
			model->setHorizontalHeaderLabels(aLabels);
			view->setHorizontalHeader(new quiet_header(view));
			view->setModel(model);
			style_flush(view);
			view->setAccessibleName(aName);
			view->verticalHeader()->hide();
			view->verticalHeader()->setDefaultSectionSize(view->fontMetrics().height() + 10);
			view->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
			view->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
			view->horizontalHeader()->setSectionsClickable(false);
			view->setSelectionBehavior(QAbstractItemView::SelectRows);
			view->setSelectionMode(QAbstractItemView::SingleSelection);
			view->setEditTriggers(QAbstractItemView::NoEditTriggers);
			view->setShowGrid(false);
			view->setAlternatingRowColors(true);
			view->setWordWrap(false);
			enable_row_accessibility(view);
			return view;
		}
		void resize_rows(QTableView* aView, std::size_t aSize)
		{
			auto* model = static_cast<QStandardItemModel*>(aView->model());
			if (model->rowCount() != static_cast<int>(aSize)) {
				model->setRowCount(static_cast<int>(aSize));
			}
		}
		void cell(QTableView* aView, int aRow, int aColumn, const QString& aText, const QString& aHint = { })
		{
			auto*      model = aView->model();
			const auto index = model->index(aRow, aColumn);
			model->setData(index, aText, Qt::DisplayRole);
			model->setData(index, Qt::convertFromPlainText(aHint.isEmpty() ? aText : aHint), Qt::ToolTipRole);
		}
		QString problem(const import_issue& aIssue)
		{
			const auto reason = q(aIssue.Reason);
			if (reason.contains("429")) {
				return tr("Waiting for captions (HTTP 429)");
			}
			if (reason.contains("403")) {
				return tr("YouTube denied access (HTTP 403)");
			}
			if (reason.startsWith("The chess index is full")) {
				return tr("Chess index full");
			}
			if (reason.contains("two-hour")) {
				return tr("Analysis time limit reached");
			}
			if (reason.startsWith("The saved video")) {
				return tr("Video verification failed");
			}
			if (reason.contains("timed out")) {
				return tr("Processing timed out");
			}
			return reason.section(". ", 0, 0);
		}
		QString caption_state(const batch_item& aItem, bool aPaused)
		{
			if (aItem.State == "imported") {
				return tr("Ready");
			}
			if (aItem.State == "skipped") {
				return tr("Saved");
			}
			if (aItem.Error.starts_with("HTTP Error 429")) {
				return tr("Rate limited");
			}
			if (aItem.State == "pending" && aPaused) {
				return tr("Waiting");
			}
			if (aItem.State == "failed") {
				return tr("Failed");
			}
			return aItem.State == "pending" ? tr("Queued") : tr("Paused");
		}
	}
	bool request_chess_cleanup(QWidget* aParent, host& aHost, const std::string& aRetry)
	{
		QMessageBox prompt(QMessageBox::Warning, tr("Chess index"), tr("Remove frame data from completed chess imports?"), QMessageBox::Cancel, aParent);
		prompt.setObjectName("chessCleanupPrompt");
		QString      help    = tr("This permanently removes recognition samples and individual observations from completed, unedited intervals in this library. Searchable positions, timestamps, corrections and unfinished work stay saved.\n\nTo review frames later, index the video again in a new library with detailed frame evidence enabled.");
		QPushButton* compact = nullptr;
		if (aRetry.empty()) {
			help += tr("\n\nCompact Only reclaims unused space and keeps all review data.");
			compact = prompt.addButton(tr("Compact Only"), QMessageBox::ActionRole);
		}
		prompt.setInformativeText(help);
		auto* remove = prompt.addButton(tr("Remove Frame Data"), QMessageBox::DestructiveRole);
		remove->setObjectName("removeFrameData");
		prompt.setDefaultButton(QMessageBox::Cancel);
		prompt.setEscapeButton(QMessageBox::Cancel);
		prompt.exec();
		if (prompt.clickedButton() == remove) {
			if (!aRetry.empty()) {
				aHost.resume_import(aRetry);
				return true;
			}
			return aHost.compact_chess(true);
		}
		return compact && prompt.clickedButton() == compact && aHost.compact_chess();
	}

	struct imports_window::impl
	{
		imports_window&     Dialog;
		host&               Host;
		QListView*          List;
		QStandardItemModel* Sources;
		QLabel *            Summary, *Title, *Meta, *Message, *Warning, *Counts, *Advice, *AdviceTitle, *Empty;
		QWidget *           Details, *Activity;
		QSplitter*          Split;
		QTabWidget*         Tabs;
		QTableView *        Videos, *Problems;
		QPlainTextEdit *    Affected, *Notes;
		QProgressBar*       Progress;
		quiet_button *      Pause, *Resume, *Captions, *Remove, *Continue, *Compact, *Storage, *RetryTimedOut;
		struct video_progress
		{
			QLabel *      Name, *Detail;
			QProgressBar* Bar;
		};
		std::array<video_progress, 2> Active{ };
		std::vector<import_issue>     Issues;
		std::string                   Selected;
		import_state                  LastState{ import_state::queued };
		bool                          Updating{ };

		impl(imports_window& aDialog, host& aHost, QAction* aFiles, QAction* aYouTube, QAction* aStorage)
			: Dialog(aDialog)
			, Host(aHost)
		{
			Dialog.setObjectName("importsWindow");
			Dialog.setWindowTitle(tr("Imports"));
			Dialog.resize(980, 660);
			auto* layout = new QVBoxLayout(&Dialog);
			layout->setSpacing(kCardGap);
			layout->setContentsMargins(kPaneMargin, kPaneMargin, kPaneMargin, kPaneMargin);
			auto* top     = new QHBoxLayout;
			auto* heading = new QLabel(tr("Imports"), &Dialog);
			style_page_title(heading);
			top->addWidget(heading);
			Summary = make_elided_label({ }, &Dialog);
			style_muted(Summary);
			top->addWidget(Summary, 1);
			auto* addFiles  = new quiet_button(tr("Add files…"), &Dialog);
			auto* addSource = new quiet_button(tr("Add YouTube…"), &Dialog);
			addSource->setObjectName("queueYouTube");
			top->addWidget(addFiles);
			top->addWidget(addSource);
			QObject::connect(addFiles, &QPushButton::clicked, aFiles, &QAction::trigger);
			QObject::connect(addSource, &QPushButton::clicked, aYouTube, &QAction::trigger);
			layout->addLayout(top);
			auto* notice = new QHBoxLayout;
			Warning      = label(&Dialog);
			Warning->setObjectName("queueWarning");
			Continue = new quiet_button(tr("Retry now"), &Dialog);
			Continue->setObjectName("continueQueue");
			notice->addWidget(Warning, 1);
			notice->addWidget(Continue);
			layout->addLayout(notice);
			Empty = label(&Dialog);
			Empty->setAlignment(Qt::AlignCenter);
			layout->addWidget(Empty, 1);
			Split = new QSplitter(&Dialog);
			Split->setChildrenCollapsible(false);
			layout->addWidget(Split, 1);
			auto* sidebar = new QWidget(Split);
			auto* side    = new QVBoxLayout(sidebar);
			side->setContentsMargins(0, 0, kCardGap, 0);
			List = new QListView(sidebar);
			List->setObjectName("importQueue");
			List->setAccessibleName(tr("Background imports and history"));
			List->setItemDelegate(new source_delegate(List));
			style_flush(List);
			Sources = new QStandardItemModel(List);
			List->setModel(Sources);
			List->setUniformItemSizes(true);
			List->setEditTriggers(QAbstractItemView::NoEditTriggers);
			List->setMinimumWidth(List->fontMetrics().horizontalAdvance(tr("Waiting for captions")) + 48);
			enable_row_accessibility(List);
			side->addWidget(List, 1);
			Remove = new quiet_button(tr("Remove from list"), sidebar);
			Remove->setObjectName("removeImport");
			Remove->setToolTip(tr("Removes the entry from Imports. Saved captions, videos and positions are kept."));
			side->addWidget(Remove, 0, Qt::AlignLeft);

			Details     = new QWidget(Split);
			auto* right = new QVBoxLayout(Details);
			right->setContentsMargins(kCardGap, 0, 0, 0);
			right->setSpacing(kRowInset);
			Title = make_elided_label({ }, Details);
			style_page_title(Title);
			Meta = make_elided_label({ }, Details);
			style_muted(Meta);
			right->addWidget(Title);
			right->addWidget(Meta);
			Message = label(Details);
			Message->setObjectName("importSummary");
			right->addWidget(Message);
			Activity   = new QWidget(Details);
			auto* grid = new QGridLayout(Activity);
			grid->setContentsMargins(0, 0, 0, 0);
			Counts = label(Activity);
			Counts->setObjectName("youtubeCounts");
			Progress = new import_progress(Activity);
			Progress->setAccessibleName(tr("Current import page progress"));
			Progress->setObjectName("youtubeProgress");
			Progress->setTextVisible(false);
			grid->addWidget(Counts, 0, 0, 1, 3);
			grid->addWidget(Progress, 1, 0, 1, 3);
			int row = 2;
			for (auto& video : Active) {
				video.Name = make_elided_label({ }, Activity);
				video.Bar  = new import_progress(Activity);
				video.Bar->setTextVisible(false);
				video.Bar->setToolTip(tr("Estimated progress through scanning and verification. Verification revisits earlier frames."));
				video.Detail = new QLabel(Activity);
				video.Detail->setTextFormat(Qt::PlainText);
				grid->addWidget(video.Name, row, 0);
				grid->addWidget(video.Bar, row, 1);
				grid->addWidget(video.Detail, row++, 2);
			}
			grid->setColumnStretch(0, 3);
			grid->setColumnStretch(1, 2);
			right->addWidget(Activity);
			Tabs = new QTabWidget(Details);
			Tabs->setDocumentMode(true);
			Tabs->setAccessibleName(tr("Selected import details"));
			Videos = table(Tabs, tr("Videos on this page"), { tr("Title"), tr("Captions"), tr("Chess analysis") });
			Videos->setObjectName("importVideos");
			Videos->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
			Tabs->addTab(Videos, tr("Videos"));
			auto* issuePage = new QWidget(Tabs);
			auto* issues    = new QVBoxLayout(issuePage);
			issues->setContentsMargins(0, 0, 0, 0);
			Problems = table(issuePage, tr("Reasons for unfinished imports"), { tr("What happened"), tr("Stage"), tr("Videos") });
			Problems->setObjectName("importProblems");
			issues->addWidget(Problems, 5);
			auto* recovery = new QHBoxLayout;
			AdviceTitle    = new QLabel(tr("How to fix it"), issuePage);
			style_heading(AdviceTitle);
			Compact = new quiet_button(tr("Free space…"), issuePage);
			Compact->setObjectName("compactChess");
			Compact->setToolTip(tr("Compact the index or remove frame data from completed imports."));
			recovery->addWidget(AdviceTitle, 1);
			Storage = new quiet_button(tr("Index settings…"), issuePage);
			Storage->setObjectName("indexSettings");
			Storage->setEnabled(aStorage != nullptr);
			if (aStorage) {
				QObject::connect(Storage, &QPushButton::clicked, aStorage, &QAction::trigger);
			}
			recovery->addWidget(Compact);
			recovery->addWidget(Storage);
			RetryTimedOut = new quiet_button(tr("Import again"), issuePage);
			RetryTimedOut->setObjectName("retryTimeLimit");
			RetryTimedOut->setToolTip(tr("Queue only these videos in a new import. Reuse saved captions and published intervals."));
			recovery->addWidget(RetryTimedOut);
			QObject::connect(RetryTimedOut, &QPushButton::clicked, &Dialog, [this] {
				const auto& jobs = Host.imports().Jobs;
				const auto  job  = std::ranges::find(jobs, Selected, &import_job::Id);
				if (job == jobs.end()) {
					return;
				}
				auto urls = job->timed_out_videos();
				if (!urls.empty() && Host.import_collection(job->Current.Page, std::move(urls), job->Current.Language, false, false, true, false, job->Shelf)) {
					Selected = jobs.back().Id;
					present(Host.imports());
				}
			});
			issues->addLayout(recovery);
			Advice = label(issuePage);
			Advice->setObjectName("importAdvice");
			Advice->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
			issues->addWidget(Advice);
			Affected = new QPlainTextEdit(issuePage);
			Affected->setReadOnly(true);
			style_paper(Affected);
			Affected->setObjectName("affectedVideos");
			Affected->setAccessibleName(tr("Videos affected by the selected problem"));
			issues->addWidget(Affected, 2);
			Tabs->addTab(issuePage, tr("Issues"));
			right->addWidget(Tabs, 1);
			Notes = new QPlainTextEdit(Details);
			Notes->setReadOnly(true);
			style_paper(Notes);
			Notes->setAccessibleName(tr("Import details and recovery instructions"));
			right->addWidget(Notes, 1);
			auto* controls = new QHBoxLayout;
			controls->addStretch();
			Pause = new quiet_button(tr("Pause"), Details);
			Pause->setObjectName("pauseImport");
			Captions = new quiet_button(tr("Resume captions only"), Details);
			Captions->setObjectName("resumeCaptions");
			Resume = new quiet_button(tr("Resume unfinished"), Details);
			Resume->setObjectName("resumeImport");
			Resume->set_emphasized(true);
			controls->addWidget(Pause);
			controls->addWidget(Captions);
			controls->addWidget(Resume);
			right->addLayout(controls);
			Split->setSizes({ 270, 660 });
			QObject::connect(Pause, &QPushButton::clicked, &Dialog, [this] { Host.pause_import(Selected); });
			QObject::connect(Resume, &QPushButton::clicked, &Dialog, [this] {
				const auto& jobs = Host.imports().Jobs;
				const auto  job  = std::ranges::find(jobs, Selected, &import_job::Id);
				if (job != jobs.end() && job->DiscardEvidence) {
					const auto id = Selected;
					request_chess_cleanup(&Dialog, Host, id);
				} else {
					Host.resume_import(Selected);
				}
			});
			QObject::connect(Captions, &QPushButton::clicked, &Dialog, [this] { Host.resume_import(Selected, true); });
			QObject::connect(Remove, &QPushButton::clicked, &Dialog, [this] { Host.dismiss_import(Selected); });
			QObject::connect(Continue, &QPushButton::clicked, &Host, &host::continue_youtube_queue);
			QObject::connect(Compact, &QPushButton::clicked, &Dialog, [this] { request_chess_cleanup(&Dialog, Host); });
			QObject::connect(List->selectionModel(), &QItemSelectionModel::currentChanged, &Dialog, [this](const QModelIndex& aCurrent) {
				if (!Updating && aCurrent.isValid()) {
					const auto& jobs = Host.imports().Jobs;
					auto        job  = std::ranges::find(jobs, aCurrent.data(Qt::UserRole).toString().toStdString(), &import_job::Id);
					if (job != jobs.end()) {
						details(*job, Host.imports().CaptionRetryAt);
					}
				}
			});
			QObject::connect(&Host, &host::settings_changed, &Dialog, [this] { advice(); });
			QObject::connect(Problems->selectionModel(), &QItemSelectionModel::currentRowChanged, &Dialog, [this] { advice(); });
			QObject::connect(&Host, &host::imports_changed, &Dialog, [this] { Dialog.present(Host.imports()); });
		}
		void advice()
		{
			const auto row = Problems->currentIndex().row();
			if (row < 0 || static_cast<std::size_t>(row) >= Issues.size()) {
				return;
			}
			const auto& issue     = Issues[static_cast<std::size_t>(row)];
			const auto  reason    = q(issue.Reason);
			const bool  throttled = reason.contains("429");
			const bool  full      = reason.startsWith("The chess index is full") || reason.startsWith("The chess index or disk is full");
			const auto& jobs      = Host.imports().Jobs;
			const auto  job       = std::ranges::find(jobs, Selected, &import_job::Id);
			AdviceTitle->setText(throttled ? tr("What happens next") : tr("How to fix it"));
			if (throttled) {
				const bool automatic = job != jobs.end() && (job->State == import_state::queued || job->State == import_state::running) && !job->Request.Retry.exhausted();
				auto       action    = automatic ? tr("FindInMedia will retry automatically.") : tr("Wait before resuming captions.");
				if (automatic && job->Request.Retry.Attempts) {
					action += " " + tr("Retry %1 of %2 is next.").arg(job->Request.Retry.Attempts).arg(caption_retry::Maximum);
				}
				if (job != jobs.end() && job->Request.Chess) {
					action += " " + tr("Saved chess positions remain searchable.");
				}
				Advice->setText(action);
			} else if (full) {
				Advice->setText(tr("The index limit is %1 GiB. Free space by removing frame data or raise the limit in Index settings. Keep at least 2 GiB free, then resume this import.").arg(Host.settings().Values.ChessIndexGiB));
			} else {
				Advice->setText(reason);
			}
			Compact->setVisible(full);
			Storage->setVisible(full && Storage->isEnabled());
			const auto retryCount = issue.Reason == chess_time_limit && job != jobs.end() ? job->timed_out_videos().size() : 0;
			RetryTimedOut->setVisible(retryCount && retryCount == issue.Count);
			RetryTimedOut->setText(retryCount == 1 ? tr("Import this video again") : tr("Import %1 videos again").arg(retryCount));
			QStringList titles;
			for (const auto& title : issue.Titles) {
				titles.append(q(title).simplified());
			}
			if (issue.Count > issue.Titles.size()) {
				titles.append(tr("And %1 more").arg(issue.Count - issue.Titles.size()));
			}
			const auto selection = titles.join("\n");
			if (Affected->toPlainText() != selection) {
				Affected->setPlainText(selection);
			}
		}

		void show_page(const import_job& aJob, bool aRunning)
		{
			const auto& page       = aJob.Current;
			const bool  chess      = std::ranges::any_of(page.Items, [](const auto& aItem) { return !aItem.ChessState.empty(); });
			const bool  paused     = aJob.Limited || page.CaptionsPaused;
			const bool  countChess = chess && !aJob.Request.CaptionsOnly;
			Videos->setColumnHidden(2, !chess);
			resize_rows(Videos, page.Items.size());
			int ready{ }, failed{ }, active{ }, amount{ }, row{ };
			for (const auto& item : page.Items) {
				const auto  title    = q(item.Entry.Title).simplified();
				const auto& state    = countChess ? item.ChessState : item.State;
				const bool  fetching = !page.ActiveCaption.empty() && page.ActiveCaption == item.Entry.Source.Url;
				const auto  caption  = fetching ? tr("Fetching") : caption_state(item, paused || !aRunning);
				auto        detail   = q(item.ChessDetail);
				if (state == "done" || state == "skipped" || state == "imported") {
					++ready;
					amount += 1000;
				} else if (!countChess && item.Error.starts_with("HTTP Error 429")) {
					// This item is waiting alongside the unattempted requests.
				} else if (state == "failed") {
					++failed;
					amount += 1000;
					detail = tr("Failed: %1").arg(q(item.ChessError).section(". ", 0, 0));
				} else if (!aRunning || (!fetching && (state == "queued" || state == "pending" || state == "cancelled"))) {
					detail = aRunning && state == "queued" ? tr("Queued") : tr("Paused");
				} else if (active < static_cast<int>(Active.size())) {
					auto&      video = Active[static_cast<std::size_t>(active++)];
					const auto value = countChess ? item.ChessProgress : -1;
					video.Name->setText(title);
					video.Bar->setAccessibleName(tr("Progress for %1").arg(title));
					video.Bar->setRange(0, value < 0 ? 0 : 1000);
					if (value >= 0) {
						video.Bar->setValue(value);
						amount += value;
						detail += tr(", %1%").arg(value / 10);
					}
					video.Detail->setText(countChess ? detail : tr("Fetching captions"));
				}
				cell(Videos, row, 0, title);
				cell(Videos, row, 1, caption, q(item.Error));
				if (!countChess && chess) {
					detail = item.ChessState == "failed" ? tr("Failed: %1").arg(q(item.ChessError).section(". ", 0, 0)) : q(item.ChessDetail);
				}
				cell(Videos, row++, 2, detail, q(item.ChessError));
			}
			for (std::size_t index = 0; index < Active.size(); ++index) {
				const bool visible = index < static_cast<std::size_t>(active);
				Active[index].Name->setVisible(visible);
				Active[index].Bar->setVisible(visible);
				Active[index].Detail->setVisible(visible);
			}
			const auto count    = static_cast<int>(page.Items.size());
			const auto tab      = page.Page.Source.Url.ends_with("/shorts") ? tr("Shorts") : page.Page.Source.Url.ends_with("/streams") ? tr("Streams")
																																		: tr("Videos");
			const auto pageName = tr("%1, page %2").arg(tab).arg(page.Page.Offset / 50 + 1);
			Tabs->setTabText(0, pageName);
			Counts->setVisible(count > 0);
			Counts->setText(tr("%1 of %2 finished: %3 ready, %4 failed, %5 active, %6 queued").arg(ready + failed).arg(count).arg(ready).arg(failed).arg(active).arg(count - ready - failed - active));
			Progress->setRange(0, count ? count * 1000 : aJob.Permille < 0 ? 0
																		   : 1000);
			Progress->setValue(count ? amount : std::max(0, aJob.Permille));
		}

		void details(const import_job& aJob, bool aHold)
		{
			const bool changed = Selected != aJob.Id;
			const bool running = aJob.State == import_state::running || aJob.State == import_state::stopping;
			const bool queued  = aJob.State == import_state::queued;
			Selected           = aJob.Id;
			Title->setText(q(aJob.Title).simplified());
			QStringList info{ state_label(aJob, aHold) };
			if (aJob.youtube()) {
				const auto& request = aJob.Request;
				if (!request.Page.Source.Id.empty() && request.Page.Source.Id != aJob.Title) {
					info << q(request.Page.Source.Id);
				}
				info << (request.All ? (request.IncludeTabs ? tr("All pages and tabs") : tr("All pages")) : tr("%1 selected").arg(request.Selected.size()));
				info << tr("Captions (%1)").arg(q(request.Language));
				if (request.Chess) {
					info << tr("Chess");
				}
			}
			const auto& shelves = Host.shelves().Shelves;
			if (aJob.Topics) {
				info << QString::fromUtf8(agent_name(aJob.Topics->Agent).data()) + (aJob.Topics->Model.empty() ? QString{ } : " (" + q(aJob.Topics->Model) + ")");
			}
			if (const auto* shelf = find_shelf(shelves, aJob.Shelf); shelves.size() > 1 && shelf && !aJob.Compact && !aJob.Topics) {
				info << tr("On %1").arg(q(shelf->Name));
			}
			Meta->setText(info.join(", "));
			const auto message = q(aJob.Message);
			if (queued && aHold && aJob.waits_for_captions() && !aJob.Current.Items.empty()) {
				const auto limited = std::ranges::count_if(aJob.Current.Items, [](const auto& aItem) { return aItem.Error.starts_with("HTTP Error 429"); });
				const auto pending = std::ranges::count(aJob.Current.Items, "pending", &batch_item::State);
				Message->setText(tr("Captions on this page: %1 rate limited, %2 waiting to start").arg(limited).arg(pending));
			} else if (queued && aJob.Topics) {
				Message->setText(tr("Starts automatically when the topics before it are done."));
			} else if (queued) {
				Message->setText(aHold && aJob.waits_for_captions() ? tr("Caption requests will start automatically after the wait.") : tr("Starts automatically when the previous import finishes."));
			} else if (running && !aJob.Current.Items.empty()) {
				const bool chess = std::ranges::any_of(aJob.Current.Items, [](const auto& aItem) { return aItem.ChessState == "extracting" || aItem.ChessState == "acquiring"; });
				Message->setText(chess ? tr("Indexing chess positions") : tr("Importing captions"));
			} else {
				Message->setText(message.section('\n', 0, 0));
			}
			Activity->setVisible(running);
			Pause->setVisible(running || queued);
			Pause->setText(aJob.Topics ? tr("Pause") : queued ? tr("Pause queued import")
							   : aJob.Compact                 ? tr("Cancel compaction")
															  : tr("Pause import"));
			Pause->setEnabled(aJob.State != import_state::stopping);
			Resume->setVisible(aJob.resumable());
			Resume->setText(aJob.Topics ? tr("Read the rest") : aJob.DiscardEvidence ? tr("Retry cleanup…")
								: aJob.Compact                                       ? tr("Retry compaction")
																					 : tr("Resume unfinished"));
			Captions->setVisible(aJob.resumable() && aJob.youtube() && aJob.Request.Chess);
			Remove->setEnabled(!running && !queued);
			Remove->setToolTip(running || queued ? tr("Pause the import before removing it.") : tr("Keep all saved captions and positions and remove this entry from the list."));
			show_page(aJob, running);
			Issues = aJob.issues();
			resize_rows(Problems, Issues.size());
			for (std::size_t i = 0; i < Issues.size(); ++i) {
				const auto& issue = Issues[i];
				const int   row   = static_cast<int>(i);
				cell(Problems, row, 0, problem(issue), q(issue.Reason));
				cell(Problems, row, 1, q(issue.Stage));
				cell(Problems, row, 2, QString::number(issue.Count));
			}
			const bool hasPage = !aJob.Current.Items.empty();
			const bool issues  = !Issues.empty();
			Tabs->setVisible(hasPage || issues);
			Tabs->setTabVisible(0, hasPage);
			Tabs->setTabVisible(1, issues);
			Tabs->setTabText(1, tr("Issues (%1)").arg(Issues.size()));
			if (issues) {
				if (changed || !Problems->currentIndex().isValid()) {
					Problems->setCurrentIndex(Problems->model()->index(0, 0));
				}
				advice();
			}
			if (changed || LastState != aJob.State) {
				Tabs->setCurrentIndex(issues && !running ? 1 : 0);
			}
			LastState = aJob.State;
			Notes->setVisible(!hasPage && !issues);
			if (!hasPage && !issues) {
				QStringList lines;
				if (!queued && message.contains('\n')) {
					lines << message.section('\n', 1);
				}
				if (aJob.youtube()) {
					lines << q(aJob.Request.Page.Source.Url);
				}
				for (const auto& file : aJob.Files) {
					lines << q(file);
				}
				if (aJob.Topics) {
					lines << tr("The agent reads one part of a transcript at a time. Topics are kept part by part, so they can be searched while the rest is read, and pausing loses none. Imports go on meanwhile.");
				} else if (aJob.DiscardEvidence) {
					lines << tr("Removes frame data from finished, unedited intervals. Searchable positions and unfinished work stay saved. Stopping leaves completed cleanup in place.");
				} else if (aJob.Compact) {
					lines << tr("Compaction reclaims unused space and keeps detailed frame data.");
				}
				if (lines.empty()) {
					lines << tr("Completed files are available in the library.");
				}
				const auto notes = lines.join("\n");
				if (Notes->toPlainText() != notes) {
					Notes->setPlainText(notes);
				}
			}
		}
		void present(const import_queue& aQueue)
		{
			Updating = true;
			std::vector<const import_job*> ordered;
			int                            running{ }, queued{ }, waiting{ }, attention{ };
			for (const auto& job : aQueue.Jobs) {
				if (job.State == import_state::running || job.State == import_state::stopping) {
					ordered.push_back(&job);
					++running;
				}
			}
			for (const auto& job : aQueue.Jobs) {
				if (job.State == import_state::queued) {
					ordered.push_back(&job);
					++queued;
					waiting += job.waits_for_captions() && aQueue.CaptionRetryAt;
				}
			}
			for (auto it = aQueue.Jobs.rbegin(); it != aQueue.Jobs.rend(); ++it) {
				if (it->resumable() || it->State == import_state::complete) {
					ordered.push_back(&*it);
					attention += it->resumable();
				}
			}
			QStringList summary;
			if (running) {
				summary << tr("%1 running").arg(running);
			}
			if (queued > waiting) {
				summary << tr("%1 queued").arg(queued - waiting);
			}
			if (waiting) {
				summary << tr("%1 waiting for captions").arg(waiting);
			}
			if (attention) {
				summary << tr("%1 to review").arg(attention);
			}
			Summary->setText(summary.join(", "));
			auto warning = q(aQueue.Warning);
			if (aQueue.CaptionRetryAt && (waiting || std::ranges::any_of(aQueue.Jobs, [](const auto& aJob) {
											  return aJob.State == import_state::running && aJob.Limited && !aJob.Request.Retry.exhausted();
										  }))) {
				warning += tr(" YouTube limited captions (HTTP 429). Automatic retry after %1. Chess and files can continue.").arg(retry_time(aQueue.CaptionRetryAt));
			}
			Warning->setVisible(!warning.isEmpty());
			Warning->setText(warning.trimmed());
			Continue->setVisible(waiting > 0 && !running);
			Split->setVisible(!ordered.empty());
			Empty->setVisible(ordered.empty());
			Empty->setText(aQueue.Ready ? tr("No imports yet.\n\nAdd files or a YouTube source to start a background import.") : tr("Loading saved imports…"));
			int selected = 0;
			Sources->setRowCount(static_cast<int>(ordered.size()));
			for (std::size_t i = 0; i < ordered.size(); ++i) {
				const auto& job  = *ordered[i];
				auto*       item = Sources->item(static_cast<int>(i));
				if (!item) {
					item = new QStandardItem;
					Sources->setItem(static_cast<int>(i), item);
				}
				auto state = state_label(job, aQueue.CaptionRetryAt);
				if (job.State == import_state::queued && job.waits_for_captions() && aQueue.CaptionRetryAt) {
					state = tr("Retry after %1").arg(retry_time(aQueue.CaptionRetryAt));
				} else if (job.Created) {
					state += QStringLiteral(", ") + QLocale().toString(QDateTime::fromMSecsSinceEpoch(job.Created), "MMM d, HH:mm");
				}
				item->setText(q(job.Title).simplified() + "\n" + state);
				item->setData(q(job.Id), Qt::UserRole);
				item->setData(static_cast<int>(job.State), Qt::UserRole + 1);
				item->setToolTip(Qt::convertFromPlainText(q(job.Title) + "\n" + q(job.Request.Page.Source.Url)));
				if (job.Id == Selected) {
					selected = static_cast<int>(i);
				}
			}
			if (!ordered.empty()) {
				if (List->currentIndex().row() != selected) {
					List->setCurrentIndex(Sources->index(selected, 0));
				}
				details(*ordered[static_cast<std::size_t>(selected)], aQueue.CaptionRetryAt);
			}
			Updating = false;
		}
	};
	imports_window::imports_window(host& aHost, QAction* aFiles, QAction* aYouTube, QAction* aStorage, QWidget* aParent)
		: QDialog(aParent)
		, Impl(std::make_unique<impl>(*this, aHost, aFiles, aYouTube, aStorage))
	{
		present(aHost.imports());
	}
	imports_window::~imports_window() = default;
	void imports_window::present(const import_queue& aQueue)
	{
		Impl->present(aQueue);
	}
}
