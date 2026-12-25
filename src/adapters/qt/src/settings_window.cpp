#include "fim/settings_window.hpp"
#include "fim/accessibility.hpp"
#include "fim/appearance.hpp"
#include "fim/imports_window.hpp"
#include "fim/models.hpp"
#include "fim/ui_kit.hpp"

#include <QAccessible>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace fim::qt {
	namespace {
		constexpr int   kSidebarWidth = 196;
		constexpr QSize kThemeTile(176, 104);

		/// A miniature of the main window in one variant: search field, results with one selected, transcript.
		void paint_window_preview(QPainter& aPainter, const QRect& aFrame, const theme_colors& aColors)
		{
			const QColor muted = blend(aColors.Surface, aColors.Text, 0.5);
			aPainter.fillRect(aFrame, aColors.Surface);
			aPainter.setPen(Qt::NoPen);
			aPainter.fillRect(QRect(aFrame.left(), aFrame.top(), aFrame.width(), 25), aColors.Masthead);
			aPainter.setBrush(aColors.Masthead == aColors.Base ? aColors.AlternateBase : aColors.Base);
			aPainter.drawRoundedRect(QRectF(aFrame.left() + 10.0, aFrame.top() + 6.0, aFrame.width() - 52.0, 13.0), 3.0, 3.0);
			aPainter.setBrush(aColors.Trim);
			aPainter.drawRoundedRect(QRectF(aFrame.right() - 35.0, aFrame.top() + 6.0, 26.0, 13.0), 3.0, 3.0);
			aPainter.setBrush(muted);
			aPainter.drawRoundedRect(QRectF(aFrame.left() + 15.0, aFrame.top() + 11.0, 34.0, 3.0), 1.5, 1.5);

			const int   top = aFrame.top() + 32;
			const QRect list(aFrame.left() + 10, top, 34, aFrame.bottom() - top - 8);
			for (int row = 0; row < 4; ++row) {
				aPainter.setBrush(row == 0 ? aColors.Text : muted);
				aPainter.drawRoundedRect(QRectF(list.left(), list.top() + 3.0 + (row * 11.0), row == 2 ? 22.0 : 30.0, 3.0), 1.5, 1.5);
			}

			const QRect results(list.right() + 10, top, 66, list.height());
			const int   rowHeight = results.height() / 3;
			for (int row = 0; row < 3; ++row) {
				const QRect line(results.left(), results.top() + (row * rowHeight), results.width(), rowHeight);
				const bool  selected = row == 0;
				if (selected) {
					aPainter.setBrush(aColors.Selection);
					aPainter.drawRoundedRect(line, 3.0, 3.0);
				}
				const QColor ink = selected && contrast_ratio(aColors.Base, aColors.Selection) > contrast_ratio(aColors.BaseText, aColors.Selection) ? aColors.Base : aColors.BaseText;
				aPainter.setBrush(muted);
				aPainter.drawRoundedRect(QRectF(line.left() + 5.0, line.top() + 5.0, 14.0, 3.0), 1.5, 1.5);
				aPainter.setBrush(aColors.Marker);
				aPainter.drawRect(QRectF(line.left() + 19.0 + (row * 7.0), line.top() + 9.5, 18.0, 5.5));
				aPainter.setBrush(ink);
				aPainter.drawRoundedRect(QRectF(line.left() + 5.0, line.top() + 11.0, line.width() - 12.0, 2.5), 1.25, 1.25);
				aPainter.drawRoundedRect(QRectF(line.left() + 5.0, line.top() + 16.0, line.width() - 26.0, 2.5), 1.25, 1.25);
			}

			const QRect transcript(results.right() + 9, top, aFrame.right() - results.right() - 18, list.height());
			for (int row = 0; row < 5; ++row) {
				aPainter.setBrush(aColors.Accent);
				aPainter.drawRoundedRect(QRectF(transcript.left(), transcript.top() + 3.0 + (row * 11.0), 8.0, 3.0), 1.5, 1.5);
				aPainter.setBrush(row == 1 ? aColors.Text : muted);
				aPainter.drawRoundedRect(QRectF(transcript.left() + 12.0, transcript.top() + 3.0 + (row * 11.0), transcript.width() - (row % 2 == 0 ? 14.0 : 22.0), 3.0), 1.5, 1.5);
			}
		}

		void paint_theme_tile(QPainter& aPainter, const QRect& aFrame, theme_mode aMode)
		{
			paint_window_preview(aPainter, aFrame, builtin_theme_colors(resolve_theme_variant(aMode, false)));
			if (!follows_system(aMode)) {
				return;
			}
			// A system mode shows both of its variants, split on the diagonal by clipping alone.
			QPainterPath lower;
			lower.moveTo(aFrame.right() + 1.0, aFrame.top());
			lower.lineTo(aFrame.right() + 1.0, aFrame.bottom() + 1.0);
			lower.lineTo(aFrame.left(), aFrame.bottom() + 1.0);
			lower.closeSubpath();
			aPainter.save();
			aPainter.setClipPath(lower, Qt::IntersectClip);
			paint_window_preview(aPainter, aFrame, builtin_theme_colors(resolve_theme_variant(aMode, true)));
			aPainter.restore();
		}

		QString theme_caption(theme_mode aMode)
		{
			if (follows_system(aMode)) {
				return system_is_dark() ? "Follows the desktop, dark now" : "Follows the desktop, light now";
			}
			if (aMode == theme_mode::light) {
				return "Ink and highlighter";
			}
			return aMode == theme_mode::dark ? "Ink after dark" : "Maximum contrast";
		}

		QString mode_id(theme_mode aMode)
		{
			return q(theme_mode_id(aMode));
		}
	} // namespace
	struct settings_window::impl
	{
		struct search_entry
		{
			QString  Label;
			QString  Location;
			int      Page{ };
			QWidget* Target{ };
		};
		settings_window*          Window;
		host&                     Host;
		QLineEdit*                SearchEdit;
		QStackedWidget*           SidebarStack;
		QListWidget*              PageList;
		QListWidget*              ResultList;
		QStackedWidget*           Pages;
		std::vector<search_entry> SearchIndex;
		QComboBox*                Mode;
		QCheckBox*                LiveSearch;
		QCheckBox*                Thumbnails;
		QSpinBox*                 Limit;
		QSpinBox*                 LeadIn;
		QSpinBox*                 ChessLimit;
		QCheckBox*                KeepEvidence;
		QComboBox*                Agent;
		QLineEdit*                AgentModel;
		QLabel*                   AgentState;
		QPlainTextEdit*           Instructions;
		QLineEdit*                Language;
		QComboBox*                Format;
		QLabel*                   Filename;
		QLabel*                   Downloader;
		QLabel*                   Player;
		QLabel*                   Frames;
		QLabel*                   Fetcher;
		tile_strip*               Themes;
		QLabel*                   Status;
		QDialogButtonBox*         Buttons;
		QPushButton*              Refresh;
		bool                      Loaded{ };
		bool                      Submitting{ };
		bool                      CloseAfterSave{ };

		void add_page(const QString& aTitle, std::initializer_list<settings_card*> aCards, const QString& aLede = { })
		{
			auto* page   = new QWidget(Pages);
			auto* layout = new QVBoxLayout(page);
			layout->setContentsMargins(20, kCardInset, 20, kCardInset);
			layout->setSpacing(kCardGap);
			auto* title = new QLabel(aTitle, page);
			style_page_title(title);
			layout->addWidget(title);
			if (!aLede.isEmpty()) {
				auto* lede = new QLabel(aLede, page);
				lede->setTextFormat(Qt::PlainText);
				lede->setWordWrap(true);
				style_muted(lede);
				layout->addWidget(lede);
			}
			const int pageIndex = Pages->count();
			for (auto* card : aCards) {
				card->setParent(page);
				layout->addWidget(card);
				for (const auto& row : card->rows()) {
					SearchIndex.push_back({ row.Label, aTitle + ", " + card->title(), pageIndex, row.Target });
				}
			}
			layout->addStretch(1);
			auto* scroller = new QScrollArea(Pages);
			scroller->setFrameShape(QFrame::NoFrame);
			scroller->setWidgetResizable(true);
			scroller->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
			scroller->setFocusPolicy(Qt::NoFocus);
			scroller->setWidget(page);
			Pages->addWidget(scroller);
			auto* entry = new QListWidgetItem(aTitle, PageList);
			entry->setSizeHint(QSize(0, 32));
		}

		impl(settings_window* aW, host& aH)
			: Window(aW)
			, Host(aH)
		{
			Window->setObjectName("settingsWindow");
			Window->setWindowTitle("Settings — FindInMedia");
			Window->setAttribute(Qt::WA_DeleteOnClose);
			Window->setMinimumSize(700, 440);
			Window->resize(880, 580);
			auto* root = new QVBoxLayout(Window);
			root->setContentsMargins(0, 0, 0, 0);
			root->setSpacing(0);
			auto* content = new QHBoxLayout;
			content->setContentsMargins(0, 0, 0, 0);
			content->setSpacing(0);

			// Sidebar: search above the page list; results replace the list while a query is typed.
			auto* sidebar       = new QWidget(Window);
			auto* sidebarLayout = new QVBoxLayout(sidebar);
			sidebarLayout->setContentsMargins(8, 12, 8, 8);
			sidebarLayout->setSpacing(8);
			sidebar->setFixedWidth(kSidebarWidth);
			SearchEdit = new quiet_field(sidebar);
			SearchEdit->setObjectName("settingsSearch");
			SearchEdit->setAccessibleName("Search settings");
			SearchEdit->setPlaceholderText("Search settings");
			SearchEdit->setClearButtonEnabled(true);
			sidebarLayout->addWidget(SearchEdit);
			SidebarStack = new QStackedWidget(sidebar);
			PageList     = new QListWidget(SidebarStack);
			PageList->setObjectName("settingsPages");
			PageList->setAccessibleName("Settings sections");
			PageList->setItemDelegate(new detail_delegate(PageList));
			ResultList = new QListWidget(SidebarStack);
			ResultList->setObjectName("settingsSearchResults");
			ResultList->setAccessibleName("Matching settings");
			ResultList->setWordWrap(true);
			auto* noMatch = new QLabel("No settings match.", SidebarStack);
			noMatch->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
			noMatch->setContentsMargins(4, 12, 4, 0);
			style_muted(noMatch);
			for (auto* list : { PageList, ResultList }) {
				list->setFrameShape(QFrame::NoFrame);
				auto palette = list->palette();
				palette.setColor(QPalette::Base, Qt::transparent);
				list->setPalette(palette);
				list->viewport()->setAutoFillBackground(false);
				list->viewport()->setBackgroundRole(QPalette::Window);
				enable_row_accessibility(list);
			}
			SidebarStack->addWidget(PageList);
			SidebarStack->addWidget(ResultList);
			SidebarStack->addWidget(noMatch);
			sidebarLayout->addWidget(SidebarStack, 1);
			content->addWidget(sidebar);
			auto* divider = new QFrame(Window);
			divider->setFrameShape(QFrame::VLine);
			divider->setFrameShadow(QFrame::Plain);
			divider->setForegroundRole(QPalette::Mid);
			divider->setFixedWidth(1);
			content->addWidget(divider);
			Pages = new QStackedWidget(Window);
			Pages->setObjectName("settingsPageStack");
			content->addWidget(Pages, 1);
			root->addLayout(content, 1);

			auto* searchCard = new settings_card("searchCard", "Search", Window);
			Mode             = new quiet_combo(searchCard);
			Mode->setObjectName("defaultSearchMode");
			Mode->addItems({ "All words", "Exact phrase", "Any word" });
			enable_row_accessibility(Mode->view());
			searchCard->add_row("Default matching mode", Mode,
								"Apply to use it now. You can also change the mode for one search in the main window.");
			LiveSearch = new QCheckBox(searchCard);
			LiveSearch->setObjectName("searchAsYouType");
			searchCard->add_row("Search as I type", LiveSearch,
								"When off, press Return or Search to run a search.");
			Limit = new QSpinBox(searchCard);
			Limit->setObjectName("resultLimit");
			Limit->setRange(1, 100);
			searchCard->add_row("Maximum search results", Limit);
			auto* playbackCard = new settings_card("playbackCard", "Playback", Window);
			LeadIn             = new QSpinBox(playbackCard);
			LeadIn->setObjectName("playbackLeadIn");
			LeadIn->setRange(0, 30);
			LeadIn->setSuffix(" s");
			playbackCard->add_row("Playback lead-in", LeadIn,
								  "Opens a moment slightly before its caption. Playback never starts before the beginning of the recording.");
			add_page("Search & playback", { searchCard, playbackCard });

			auto* importCard = new settings_card("importCard", "YouTube import", Window);
			Language         = new quiet_field(importCard);
			Language->setObjectName("defaultCaptionLanguage");
			Language->setMaxLength(16);
			Language->setPlaceholderText("en");
			Language->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
			Language->setFixedWidth(120);
			importCard->add_row("Caption language", Language,
								"A language code such as en, es or pt-BR. You can change it when importing a video. Availability depends on the video's captions.");
			Thumbnails = new QCheckBox(importCard);
			Thumbnails->setObjectName("youtubeThumbnails");
			importCard->add_row("Show video thumbnails", Thumbnails,
								"Fetches a video's thumbnail from YouTube's image server the first time it is shown, then keeps it in the library folder. When off, only thumbnails already kept are shown.");
			auto* exportCard = new settings_card("exportCard", "Transcript export", Window);
			Format           = new quiet_combo(exportCard);
			Format->setObjectName("defaultExportFormat");
			Format->addItem("Markdown (.md)", "md");
			Format->addItem("Plain text (.txt)", "txt");
			Format->addItem("WebVTT (.vtt)", "vtt");
			Format->addItem("SubRip (.srt)", "srt");
			enable_row_accessibility(Format->view());
			exportCard->add_row("Default transcript format", Format,
								"The export dialog starts with this format. Original captions remain in your local library.");
			add_page("Import & export", { importCard, exportCard });

			auto* agentCard = new settings_card("agentCard", "Agent", Window);
			Agent           = new quiet_combo(agentCard);
			Agent->setObjectName("agent");
			for (const auto* id : { "claude", "codex" }) {
				Agent->addItem(q(agent_name(id)), id);
			}
			enable_row_accessibility(Agent->view());
			agentCard->add_row("Find topics with", Agent, "The command-line app reads transcripts under your own sign-in, with its tools switched off. Shelves that read everything use it from their next run.");
			AgentModel = new quiet_field(agentCard);
			AgentModel->setObjectName("agentModel");
			AgentModel->setMaxLength(100);
			AgentModel->setPlaceholderText("Chosen by the agent");
			AgentModel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
			AgentModel->setFixedWidth(220);
			agentCard->add_row("Model", AgentModel, "Leave empty to let the agent choose. Otherwise use a name it knows, such as haiku for Claude Code.");
			auto* check = new quiet_button("Check again", agentCard);
			check->setObjectName("checkAgent");
			check->setAccessibleName("Check the agent again");
			AgentState = agentCard->add_value_row("Status", { }, check);
			AgentState->setObjectName("agentStatus");
			auto* instructionCard = new settings_card("instructionCard", "Instructions", Window);
			auto* builtin         = new quiet_button("Reset", instructionCard);
			builtin->setObjectName("resetInstructions");
			builtin->setAccessibleName("Reset instructions to the built-in ones");
			builtin->setToolTip("Go back to the built-in instructions");
			instructionCard->add_header_button(builtin);
			auto* lede = new QLabel("What the agent is told to look for. Each shelf can add its own note. The reply format and the checks on what comes back are added afterwards and stay the same.", instructionCard);
			lede->setWordWrap(true);
			style_muted(lede);
			instructionCard->add_wide(lede);
			Instructions = new QPlainTextEdit(instructionCard);
			Instructions->setObjectName("topicInstructions");
			Instructions->setTabChangesFocus(true);
			Instructions->setMinimumHeight(Instructions->fontMetrics().lineSpacing() * 14);
			style_paper(Instructions);
			instructionCard->add_wide(Instructions);
			SearchIndex.push_back({ "Topic instructions", "Topics, Instructions", Pages->count(), Instructions });
			add_page("Topics", { agentCard, instructionCard }, "An agent can note what each part of a transcript is about, so you can search by subject. It reads nothing until you ask, or until a shelf is set to read everything.");
			QObject::connect(Agent, &QComboBox::currentIndexChanged, Window, [this] {
				AgentModel->clear(); // It names a model of the other agent.
				check_agent();
				update_buttons();
			});
			QObject::connect(AgentModel, &QLineEdit::textChanged, Window, [this] { update_buttons(); });
			QObject::connect(Instructions, &QPlainTextEdit::textChanged, Window, [this] { update_buttons(); });
			QObject::connect(check, &QPushButton::clicked, Window, [this] { check_agent(); });
			QObject::connect(builtin, &QPushButton::clicked, Window, [this] { Instructions->setPlainText(q(builtin_topic_instructions())); });
			QObject::connect(&Host, &host::agent_checked, Window, [this](const agent_projection& aP) { show_agent(aP); });

			auto* libraryCard = new settings_card("libraryCard", "Library", Window);
			auto* reveal      = new quiet_button("Open Folder", libraryCard);
			reveal->setObjectName("revealLibrary");
			reveal->setAccessibleName("Open library folder");
			auto* directory = libraryCard->add_value_row("Library folder", q(Host.data_directory()), reveal);
			directory->setObjectName("libraryDirectory");
			Filename = libraryCard->add_value_row("Preferences file", { }, nullptr,
												  "Each library folder keeps its own preferences.");
			Filename->setObjectName("settingsFilename");
			auto* chessCard = new settings_card("chessCard", "Chess index", Window);
			auto* cleanup   = new quiet_button("Free space…", chessCard);
			cleanup->setObjectName("freeChessSpace");
			cleanup->setAccessibleName("Free space in this chess index");
			chessCard->add_header_button(cleanup);
			QObject::connect(cleanup, &QPushButton::clicked, Window, [this] {
				if (request_chess_cleanup(Window, Host)) {
					show_status("Cleanup queued. Open Imports to see progress and space freed.");
				}
			});
			ChessLimit = new QSpinBox(chessCard);
			ChessLimit->setObjectName("chessIndexLimit");
			ChessLimit->setAccessibleName("Chess index limit in GiB");
			ChessLimit->setSuffix(" GiB");
			ChessLimit->setRange(4, settings::MaxChessIndexGiB);
			chessCard->add_row("Chess index limit", ChessLimit, "Allow space for temporary downloads and keep at least 2 GiB free. Lowering the limit keeps saved positions.");
			KeepEvidence = new QCheckBox(chessCard);
			KeepEvidence->setObjectName("keepChessEvidence");
			chessCard->add_row("Keep detailed frame evidence", KeepEvidence, "Saves individual board observations and recognition samples for new chess imports. Uses more disk space.");
			auto* retention = new QLabel("New imports keep searchable positions and timestamps. Turn this on before importing for frame review and corrections. Unfinished work is always saved.", chessCard);
			retention->setWordWrap(true);
			style_muted(retention);
			chessCard->add_wide(retention);
			auto* toolsCard = new settings_card("toolsCard", "Tools", Window);
			Refresh         = new quiet_button("Refresh", toolsCard);
			Refresh->setObjectName("refreshTools");
			Refresh->setAccessibleName("Refresh tools");
			Refresh->setToolTip("Look for the tools again");
			toolsCard->add_header_button(Refresh);
			Downloader = toolsCard->add_value_row("YouTube captions (yt-dlp)", { }, nullptr,
												  "Install yt-dlp to import YouTube captions.");
			Downloader->setObjectName("downloaderPath");
			Player = toolsCard->add_value_row("Local playback (ffplay)", { }, nullptr,
											  "Without ffplay, local media opens in your default player with a timestamp to seek to. YouTube moments open in your browser.");
			Player->setObjectName("playerPath");
			Frames = toolsCard->add_value_row("Video frames (ffmpeg)", { }, nullptr,
											  "With ffmpeg, linked local videos show a frame of each moment.");
			Frames->setObjectName("framesPath");
			Fetcher = toolsCard->add_value_row("YouTube thumbnails (curl)", { }, nullptr,
											   "With curl, YouTube videos show their thumbnail.");
			Fetcher->setObjectName("fetcherPath");
			add_page("Library & tools", { libraryCard, chessCard, toolsCard });

			auto* themeCard = new settings_card("themeCard", "Theme", Window);
			Themes          = new tile_strip("Theme", kThemeTile, themeCard);
			Themes->setObjectName("themeStrip");
			auto* resetTheme = new quiet_button("Reset", themeCard);
			resetTheme->setObjectName("resetTheme");
			resetTheme->setAccessibleName("Reset theme to System");
			resetTheme->setToolTip("Go back to the System theme");
			themeCard->add_header_button(resetTheme);
			themeCard->add_wide(Themes);
			std::vector<strip_tile> tiles;
			tiles.reserve(all_theme_modes.size());
			for (const auto mode : all_theme_modes) {
				tiles.push_back({ mode_id(mode), theme_mode_name(mode), theme_caption(mode),
								  [mode](QPainter& aPainter, const QRect& aFrame) { paint_theme_tile(aPainter, aFrame, mode); } });
			}
			Themes->set_tiles(std::move(tiles));
			SearchIndex.push_back({ "Theme", "Appearance", Pages->count(), Themes });
			add_page("Appearance", { themeCard },
					 "A theme previews right away. Save keeps it; Cancel restores the saved look. Text uses your system font.");

			// Footer: the one place a draft is kept or dropped.
			root->addWidget(make_hairline(Window));
			auto* footer = new QWidget(Window);
			footer->setAutoFillBackground(true);
			footer->setBackgroundRole(QPalette::Light);
			auto* footerLayout = new QHBoxLayout(footer);
			footerLayout->setContentsMargins(kCardInset, kRowInset, kCardInset, kRowInset);
			Status = make_elided_label({ }, footer);
			Status->setObjectName("settingsStatus");
			Status->setAccessibleName("Settings status");
			style_muted(Status);
			footerLayout->addWidget(Status, 1);
			Buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Apply | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults,
										   footer);
			Buttons->setObjectName("settingsButtons");
			footerLayout->addWidget(Buttons);
			root->addWidget(footer);

			QObject::connect(PageList, &QListWidget::currentRowChanged, Window, [this](int aRow) {
				if (aRow >= 0) {
					Pages->setCurrentIndex(aRow);
					if (Loaded && AgentState->text().isEmpty() && Pages->currentWidget()->isAncestorOf(AgentState)) {
						check_agent();
					}
				}
			});
			QObject::connect(SearchEdit, &QLineEdit::textChanged, Window,
							 [this](const QString& aQuery) { update_search(aQuery); });
			const auto openResult = [this](QListWidgetItem* aItem) {
				const auto index = aItem ? aItem->data(Qt::UserRole).toInt() : -1;
				if (index < 0 || index >= static_cast<int>(SearchIndex.size())) {
					return;
				}
				const auto& entry = SearchIndex[static_cast<std::size_t>(index)];
				PageList->setCurrentRow(entry.Page);
				if (entry.Target) {
					entry.Target->setFocus(Qt::ShortcutFocusReason);
				}
			};
			QObject::connect(ResultList, &QListWidget::itemClicked, Window, openResult);
			QObject::connect(ResultList, &QListWidget::itemActivated, Window, openResult);
			auto* find = new QShortcut(QKeySequence::Find, Window);
			QObject::connect(find, &QShortcut::activated, Window, [this] {
				SearchEdit->setFocus(Qt::ShortcutFocusReason);
				SearchEdit->selectAll();
			});
			Themes->set_on_chosen([this](const QString& aId) {
				preview_theme(aId);
				update_buttons();
			});
			QObject::connect(resetTheme, &QPushButton::clicked, Window, [this] {
				Themes->set_selected("system");
				preview_theme("system");
				update_buttons();
			});
			// A previewed theme is part of the draft: closing without saving restores the saved one.
			QObject::connect(Window, &QDialog::finished, Window, [this](int) {
				const auto saved = theme_mode_from_id(Host.settings().Values.Theme);
				if (current_theme_mode() != saved) {
					apply_theme(saved);
				}
			});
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
			QObject::connect(Thumbnails, &QCheckBox::toggled, Window, [this] { update_buttons(); });
			QObject::connect(Limit, &QSpinBox::valueChanged, Window, [this] { update_buttons(); });
			QObject::connect(KeepEvidence, &QCheckBox::toggled, Window, [this] { update_buttons(); });
			QObject::connect(ChessLimit, &QSpinBox::valueChanged, Window, [this] { update_buttons(); });
			QObject::connect(LeadIn, &QSpinBox::valueChanged, Window, [this] { update_buttons(); });
			QObject::connect(Language, &QLineEdit::textChanged, Window, [this] { update_buttons(); });
			QObject::connect(Format, &QComboBox::currentIndexChanged, Window,
							 [this] { update_buttons(); });
			QObject::connect(reveal, &QPushButton::clicked, &Host, &host::reveal_data_directory);
			QObject::connect(Refresh, &QPushButton::clicked, &Host, &host::refresh_media_tools);
			QObject::connect(&Host, &host::settings_changed, Window,
							 [this](const settings_projection& aP) { apply(aP); });
			Mode->setAccessibleName("Default matching mode");
			LiveSearch->setAccessibleName("Search as I type");
			Limit->setAccessibleName("Maximum search results");
			LeadIn->setAccessibleName("Playback lead-in seconds");
			Language->setAccessibleName("Default YouTube caption language");
			Format->setAccessibleName("Default transcript format");
			directory->setAccessibleName("Library folder");
			Filename->setAccessibleName("Preferences file");
			Downloader->setAccessibleName("YouTube downloader path");
			Player->setAccessibleName("Local player path");
			Frames->setAccessibleName("Video frame reader path");
			Fetcher->setAccessibleName("Thumbnail fetcher path");
			Thumbnails->setAccessibleName("Show video thumbnails");
			Agent->setAccessibleName("Agent that finds topics");
			AgentModel->setAccessibleName("Agent model");
			AgentState->setAccessibleName("Agent status");
			Instructions->setAccessibleName("Instructions for finding topics");
			PageList->setCurrentRow(0);
			apply(Host.settings());
		}
		void check_agent()
		{
			Host.check_agent(Agent->currentData().toString().toStdString());
		}
		void show_agent(const agent_projection& aP)
		{
			if (q(aP.Agent) != Agent->currentData().toString()) {
				return;
			}
			using enum agent_status::state;
			const auto version = aP.Status.Version.empty() ? QString{ } : "Version " + q(aP.Status.Version) + ", ";
			const auto state   = aP.Status.State;
			AgentState->setText(aP.Busy ? QStringLiteral("Checking…") : state == missing ? QStringLiteral("Not found")
									: state == signed_out                                ? version + "not signed in"
									: state == ready                                     ? version + "signed in"
																						 : version + "sign-in unknown");
			AgentState->setToolTip(q(aP.Status.Path));
		}
		void update_search(const QString& aQuery)
		{
			const auto query = aQuery.trimmed();
			if (query.isEmpty()) {
				SidebarStack->setCurrentWidget(PageList);
				return;
			}
			ResultList->clear();
			for (std::size_t index = 0; index < SearchIndex.size(); ++index) {
				const auto& entry = SearchIndex[index];
				if (!entry.Label.contains(query, Qt::CaseInsensitive) && !entry.Location.contains(query, Qt::CaseInsensitive)) {
					continue;
				}
				auto* item = new QListWidgetItem(entry.Label + "\n" + entry.Location, ResultList);
				item->setData(Qt::UserRole, static_cast<int>(index));
			}
			SidebarStack->setCurrentIndex(ResultList->count() > 0 ? 1 : 2);
		}
		void preview_theme(const QString& aId)
		{
			const auto mode = theme_mode_from_id(aId.toStdString());
			if (current_theme_mode() != mode) {
				apply_theme(mode);
			}
		}
		settings draft() const
		{
			// Anything without a field here keeps its saved value.
			auto values                  = Host.settings().Values;
			values.SearchMode            = static_cast<search_mode>(Mode->currentIndex());
			values.SearchAsYouType       = LiveSearch->isChecked();
			values.ResultLimit           = static_cast<std::size_t>(Limit->value());
			values.PlaybackLeadInSeconds = LeadIn->value();
			values.CaptionLanguage       = Language->text().trimmed().toStdString();
			values.ExportFormat          = Format->currentData().toString().toStdString();
			values.Theme                 = Themes->selected().toStdString();
			values.YoutubeThumbnails     = Thumbnails->isChecked();
			values.ChessIndexGiB         = ChessLimit->value();
			values.KeepChessEvidence     = KeepEvidence->isChecked();
			values.Agent                 = Agent->currentData().toString().toStdString();
			values.AgentModel            = AgentModel->text().trimmed().toStdString();
			const auto instructions      = Instructions->toPlainText().trimmed();
			values.TopicInstructions     = instructions == q(builtin_topic_instructions()) ? std::string{ } : instructions.toStdString();
			return values;
		}
		void set_fields(const settings& aValues)
		{
			const QSignalBlocker m(Mode), s(LiveSearch), l(Limit), p(LeadIn), c(Language), e(Format), t(Thumbnails), b(ChessLimit), k(KeepEvidence), a(Agent), o(AgentModel), i(Instructions);
			const bool           otherAgent = Agent->currentData().toString() != q(aValues.Agent);
			Agent->setCurrentIndex(Agent->findData(q(aValues.Agent)));
			AgentModel->setText(q(aValues.AgentModel));
			Instructions->setPlainText(q(aValues.TopicInstructions.empty() ? builtin_topic_instructions() : std::string_view(aValues.TopicInstructions)));
			if (otherAgent && !AgentState->text().isEmpty()) {
				check_agent();
			}
			KeepEvidence->setChecked(aValues.KeepChessEvidence);
			ChessLimit->setValue(aValues.ChessIndexGiB);
			Thumbnails->setChecked(aValues.YoutubeThumbnails);
			Mode->setCurrentIndex(static_cast<int>(aValues.SearchMode));
			LiveSearch->setChecked(aValues.SearchAsYouType);
			Limit->setValue(static_cast<int>(aValues.ResultLimit));
			LeadIn->setValue(aValues.PlaybackLeadInSeconds);
			Language->setText(q(aValues.CaptionLanguage));
			Format->setCurrentIndex(Format->findData(q(aValues.ExportFormat)));
			Themes->set_selected(q(aValues.Theme));
			preview_theme(q(aValues.Theme));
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
			QWidget*   fields[]{ Mode, LiveSearch, Limit, LeadIn, Language, Format, Themes, Thumbnails, ChessLimit, KeepEvidence, Agent, AgentModel, Instructions };
			for (auto* field : fields) {
				field->setEnabled(editable);
			}
			Filename->setText(q(aP.Filename));
			Downloader->setText(aP.Downloader.empty() ? "Not found" : q(aP.Downloader));
			Player->setText(aP.Player.empty() ? "Not found — default player" : q(aP.Player));
			Frames->setText(aP.Frames.empty() ? "Not found — no frames" : q(aP.Frames));
			Fetcher->setText(aP.Fetcher.empty() ? "Not found — no thumbnails" : q(aP.Fetcher));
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
		void focus(const QWidget* aTarget)
		{
			SearchEdit->clear();
			for (const auto& entry : SearchIndex) {
				if (entry.Target == aTarget) {
					PageList->setCurrentRow(entry.Page);
					entry.Target->setFocus(Qt::ShortcutFocusReason);
					break;
				}
			}
		}
		void save(bool aClose)
		{
			try {
				validate_settings(draft());
			} catch (const error& failure) {
				show_status(q(failure.what()));
				if (valid_caption_language(Language->text().trimmed().toStdString())) {
					focus(AgentModel);
				} else {
					focus(Language);
				}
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
	void settings_window::focus_chess_limit()
	{
		Impl->focus(Impl->ChessLimit);
		Impl->ChessLimit->selectAll();
	}
	void settings_window::focus_agent()
	{
		Impl->focus(Impl->Agent);
	}
} // namespace fim::qt
