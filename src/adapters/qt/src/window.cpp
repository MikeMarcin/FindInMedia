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
		class hit_delegate final : public QStyledItemDelegate
		{
		public:
			explicit hit_delegate(QObject* aParent)
				: QStyledItemDelegate(aParent)
			{ }
			QSize sizeHint(const QStyleOptionViewItem& aOption, const QModelIndex&) const override
			{
				return { 360, aOption.fontMetrics.height() * 5 + 24 };
			}
			void paint(QPainter* aPainter, const QStyleOptionViewItem& aOption,
					   const QModelIndex& aIndex) const override
			{
				auto opt = aOption;
				initStyleOption(&opt, aIndex);
				opt.text.clear();
				const auto* style = opt.widget ? opt.widget->style() : QApplication::style();
				style->drawControl(QStyle::CE_ItemViewItem, &opt, aPainter, opt.widget);
				const auto* model = dynamic_cast<const result_model*>(aIndex.model());
				const auto* hit   = model ? model->at(aIndex.row()) : nullptr;
				if (!hit) {
					return;
				}
				aPainter->save();
				aPainter->setClipRect(opt.rect);
				aPainter->setPen(opt.palette.color(
					opt.state & QStyle::State_Selected ? QPalette::HighlightedText : QPalette::Text));
				auto headingFont = opt.font;
				headingFont.setBold(true);
				aPainter->setFont(headingFont);
				auto       content = opt.rect.adjusted(12, 8, -12, -8);
				const auto badge   = hit->MatchClass == match_class::exact
					? QString{ }
					: "  [" + q(match_class_name(hit->MatchClass)) + ": " + q(hit->MatchedTerm) + "]";
				const auto heading = q(timecode(hit->StartMs)) + badge + "   " + q(hit->Title);
				aPainter->drawText(
					content.adjusted(0, 0, 0, -content.height() + opt.fontMetrics.height() + 3),
					Qt::AlignLeft | Qt::AlignVCenter,
					QFontMetrics(headingFont).elidedText(heading, Qt::ElideRight, content.width()));
				aPainter->setFont(opt.font);
				const auto full    = q(hit->Text);
				const auto before  = q(std::string_view(hit->Text).substr(
					0, static_cast<std::size_t>(std::max(0, hit->MatchBegin))));
				const auto start   = std::max<qsizetype>(0, before.size() - 160);
				auto       excerpt = full.mid(start, 700);
				if (start > 0) {
					excerpt.prepend("… ");
				}
				if (start + 700 < full.size()) {
					excerpt.append(" …");
				}
				aPainter->drawText(content.adjusted(0, opt.fontMetrics.height() + 9, 0, 0),
								   Qt::AlignTop | Qt::TextWordWrap, excerpt);
				aPainter->restore();
			}
		};
		QLabel* label(QString aText, QWidget* aParent, bool aHeading = false)
		{
			auto* result = new QLabel(std::move(aText), aParent);
			result->setTextFormat(Qt::PlainText);
			if (aHeading) {
				auto font = result->font();
				font.setBold(true);
				result->setFont(font);
			}
			return result;
		}
	} // namespace
	struct window::impl
	{
		window*                   Window;
		host&                     Host;
		media_model*              MediaModel;
		result_model*             ResultModel;
		cue_model*                CueModel;
		QListView*                Library;
		QListView*                Results;
		QTableView*               Transcript;
		QLineEdit*                Query;
		QComboBox*                Mode;
		QCheckBox*                CaptionVariants;
		QLabel*                   VariantReason;
		QComboBox*                SourceScopes;
		QPushButton*              PreviousCollections;
		QPushButton*              NextCollections;
		std::string               SourceScope;
		QTimer*                   Debounce;
		QLabel*                   ScopeLabel;
		QLabel*                   ResultLabel;
		QLabel*                   LibraryLabel;
		QLabel*                   ContextTitle;
		QLabel*                   ContextMeta;
		QLabel*                   Status;
		QStackedWidget*           ResultStack;
		QLabel*                   Empty;
		QPushButton*              Open;
		QPushButton*              ExportButton;
		QPushButton*              Earlier;
		QPushButton*              Later;
		QPushButton*              PreviousLibrary;
		QPushButton*              NextLibrary;
		QProgressBar*             Progress;
		QPushButton*              Cancel;
		QAction*                  ImportAction;
		QAction*                  YoutubeAction;
		QAction*                  ExportAction;
		context_projection        Context;
		media_id                  Scope{ };
		std::size_t               LibraryOffset{ };
		std::int64_t              LibraryTotal{ };
		bool                      Applying{ };
		bool                      OperationError{ };
		settings                  Preferences;
		bool                      PreferencesReady{ };
		QPointer<settings_window> SettingsWindow;
		QPointer<chess_study>     ChessWindow;

		impl(window* aW, host& aH)
			: Window(aW)
			, Host(aH)
		{
			Window->setWindowTitle("FindInMedia");
			Window->resize(1240, 800);
			Window->setMinimumSize(800, 540);
			MediaModel       = new media_model(Window);
			ResultModel      = new result_model(Window);
			CueModel         = new cue_model(Window);
			auto* root       = new QWidget(Window);
			auto* rootLayout = new QVBoxLayout(root);
			rootLayout->setContentsMargins(16, 12, 16, 12);
			auto* title     = label("Find the moment.", root, true);
			auto  titleFont = title->font();
			titleFont.setPointSizeF(titleFont.pointSizeF() + 6);
			title->setFont(titleFont);
			rootLayout->addWidget(title);
			rootLayout->addWidget(label("Search the words spoken in your media.", root));
			auto* searchRow = new QHBoxLayout;
			Query           = new QLineEdit(root);
			Query->setObjectName("search");
			Query->setAccessibleName("Search spoken words");
			Query->setPlaceholderText("A word, an idea, a phrase…");
			Query->setClearButtonEnabled(true);
			Query->setMaxLength(512);
			Query->setMinimumHeight(38);
			Mode = new QComboBox(root);
			Mode->setObjectName("searchMode");
			Mode->setAccessibleName("Search matching mode");
			Mode->addItems({ "All words", "Exact phrase", "Any word" });
			enable_row_accessibility(Mode->view());
			auto* search = new QPushButton("Search", root);
			search->setAccessibleName("Run search");
			searchRow->addWidget(Query, 1);
			searchRow->addWidget(Mode);
			searchRow->addWidget(search);
			rootLayout->addLayout(searchRow);
			auto* variantRow = new QHBoxLayout;
			CaptionVariants  = new QCheckBox("&Include caption variants", root);
			CaptionVariants->setObjectName("captionVariants");
			CaptionVariants->setAccessibleName("Include caption variants");
			VariantReason = label("", root);
			VariantReason->setObjectName("captionVariantsReason");
			variantRow->addWidget(CaptionVariants);
			variantRow->addWidget(VariantReason, 1);
			rootLayout->addLayout(variantRow);
			update_variant_eligibility();
			auto* splitter = new QSplitter(Qt::Horizontal, root);
			rootLayout->addWidget(splitter, 1);
			auto* left       = new QWidget(splitter);
			auto* leftLayout = new QVBoxLayout(left);
			leftLayout->setContentsMargins(0, 6, 10, 0);
			LibraryLabel = label("Library", left, true);
			leftLayout->addWidget(LibraryLabel);
			auto* all = new QPushButton("All media", left);
			all->setObjectName("allMedia");
			leftLayout->addWidget(all);
			SourceScopes = new QComboBox(left);
			SourceScopes->setObjectName("sourceScopes");
			SourceScopes->setAccessibleName("Retained YouTube source scope");
			SourceScopes->addItem("All sources", QString{ });
			enable_row_accessibility(SourceScopes->view());
			leftLayout->addWidget(SourceScopes);
			auto* collectionPages = new QHBoxLayout;
			PreviousCollections   = new QPushButton("Previous sources", left);
			NextCollections       = new QPushButton("More sources", left);
			collectionPages->addWidget(PreviousCollections);
			collectionPages->addWidget(NextCollections);
			leftLayout->addLayout(collectionPages);
			PreviousCollections->setEnabled(false);
			NextCollections->setEnabled(false);
			QObject::connect(
				SourceScopes, qOverload<int>(&QComboBox::currentIndexChanged), Window, [this] {
					SourceScope = SourceScopes->currentData().toString().toStdString();
					Scope       = 0;
					ScopeLabel->setText(SourceScope.empty() ? "All media"
															: "In " + SourceScopes->currentText());
					Library->clearSelection();
					run_search();
				});
			QObject::connect(
				&Host, &host::collections_changed, Window, [this](const collections_projection& aP) {
					if (!aP.Error.empty()) {
						show_status(aP.Error);
						return;
					}
					const auto     chosen   = q(SourceScope);
					const auto     previous = SourceScopes->currentText();
					QSignalBlocker block(SourceScopes);
					SourceScopes->clear();
					SourceScopes->addItem("All sources", QString{ });
					for (const auto& c : aP.Collections) {
						SourceScopes->addItem(q(c.Title) + " · " + q(c.Kind) + " · " + QString::number(c.Imported) + " imported",
											  q(c.Id));
					}
					auto index = SourceScopes->findData(chosen);
					if (index < 0 && !chosen.isEmpty()) {
						SourceScopes->addItem(previous, chosen);
						index = SourceScopes->count() - 1;
					}
					SourceScopes->setCurrentIndex(std::max(0, index));
					PreviousCollections->setEnabled(aP.Offset > 0);
					NextCollections->setEnabled(aP.Collections.size() == 50);
					PreviousCollections->setProperty(
						"offset", static_cast<qulonglong>(aP.Offset >= 50 ? aP.Offset - 50 : 0));
					NextCollections->setProperty("offset", static_cast<qulonglong>(aP.Offset + 50));
				});
			QObject::connect(PreviousCollections, &QPushButton::clicked, Window, [this] {
				Host.load_collections(PreviousCollections->property("offset").toULongLong());
			});
			QObject::connect(NextCollections, &QPushButton::clicked, Window, [this] {
				Host.load_collections(NextCollections->property("offset").toULongLong());
			});
			Library = new QListView(left);
			Library->setObjectName("library");
			Library->setAccessibleName("Media library");
			Library->setModel(MediaModel);
			enable_row_accessibility(Library);
			Library->setEditTriggers(QAbstractItemView::NoEditTriggers);
			Library->setSpacing(3);
			leftLayout->addWidget(Library, 1);
			auto* pageRow   = new QHBoxLayout;
			PreviousLibrary = new QPushButton("Previous", left);
			NextLibrary     = new QPushButton("Next", left);
			pageRow->addWidget(PreviousLibrary);
			pageRow->addWidget(NextLibrary);
			leftLayout->addLayout(pageRow);
			auto* add = new QPushButton("Import…", left);
			add->setObjectName("importFiles");
			leftLayout->addWidget(add);
			auto* center       = new QWidget(splitter);
			auto* centerLayout = new QVBoxLayout(center);
			centerLayout->setContentsMargins(8, 6, 8, 0);
			ScopeLabel = label("All media", center);
			ScopeLabel->setWordWrap(true);
			centerLayout->addWidget(ScopeLabel);
			ResultLabel = label("Search results", center, true);
			centerLayout->addWidget(ResultLabel);
			ResultStack = new QStackedWidget(center);
			Empty       = label("Import a caption file or captioned video to start.\n\nVTT and SRT "
								"transcripts stay in your local library.",
								center);
			Empty->setAlignment(Qt::AlignCenter);
			Empty->setWordWrap(true);
			ResultStack->addWidget(Empty);
			Results = new QListView(center);
			Results->setObjectName("results");
			Results->setAccessibleName("Timestamped search results");
			Results->setModel(ResultModel);
			enable_row_accessibility(Results);
			Results->setItemDelegate(new hit_delegate(Results));
			Results->setEditTriggers(QAbstractItemView::NoEditTriggers);
			Results->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
			Results->setAlternatingRowColors(true);
			ResultStack->addWidget(Results);
			centerLayout->addWidget(ResultStack, 1);
			auto* right       = new QWidget(splitter);
			auto* rightLayout = new QVBoxLayout(right);
			rightLayout->setContentsMargins(10, 6, 0, 0);
			ContextTitle = label("Transcript", right, true);
			ContextTitle->setWordWrap(true);
			rightLayout->addWidget(ContextTitle);
			ContextMeta = label("Select a result to read its context.", right);
			ContextMeta->setWordWrap(true);
			rightLayout->addWidget(ContextMeta);
			auto* actions = new QHBoxLayout;
			Open          = new QPushButton("Open at time", right);
			Open->setObjectName("openAtTime");
			ExportButton = new QPushButton("Export…", right);
			ExportButton->setObjectName("exportTranscript");
			actions->addWidget(Open);
			actions->addWidget(ExportButton);
			rightLayout->addLayout(actions);
			Transcript = new QTableView(right);
			Transcript->setObjectName("transcript");
			Transcript->setAccessibleName("Transcript captions and timestamps");
			Transcript->setModel(CueModel);
			enable_row_accessibility(Transcript);
			Transcript->setEditTriggers(QAbstractItemView::NoEditTriggers);
			Transcript->setSelectionBehavior(QAbstractItemView::SelectRows);
			Transcript->setSelectionMode(QAbstractItemView::SingleSelection);
			Transcript->horizontalHeader()->hide();
			Transcript->verticalHeader()->hide();
			Transcript->horizontalHeader()->setStretchLastSection(true);
			Transcript->setColumnWidth(0, 90);
			Transcript->setWordWrap(true);
			rightLayout->addWidget(Transcript, 1);
			auto* contextPages = new QHBoxLayout;
			Earlier            = new QPushButton("Earlier", right);
			Later              = new QPushButton("Later", right);
			Earlier->setAccessibleName("Earlier transcript captions");
			Later->setAccessibleName("Later transcript captions");
			contextPages->addWidget(Earlier);
			contextPages->addWidget(Later);
			rightLayout->addLayout(contextPages);
			splitter->setSizes({ 220, 520, 430 });
			splitter->setCollapsible(0, false);
			splitter->setCollapsible(1, false);
			Window->setCentralWidget(root);

			Status = label("Opening library…", Window);
			Status->setObjectName("status");
			Status->setAccessibleName("Application status");
			Window->statusBar()->addWidget(Status, 1);
			Progress = new QProgressBar(Window);
			Progress->setRange(0, 0);
			Progress->setMaximumWidth(90);
			Cancel = new QPushButton("Cancel", Window);
			Cancel->setObjectName("cancelOperation");
			Window->statusBar()->addPermanentWidget(Progress);
			Window->statusBar()->addPermanentWidget(Cancel);
			Progress->hide();
			Cancel->hide();
			auto* file  = Window->menuBar()->addMenu("&File");
			auto* chess = file->addAction("Chess &study…");
			chess->setObjectName("chessStudyAction");
			chess->setShortcut(QKeySequence("Ctrl+Shift+K"));
			QObject::connect(chess, &QAction::triggered, Window, [this] {
				if (!ChessWindow) {
					ChessWindow = new chess_study(Host, Window);
					ChessWindow->setAttribute(Qt::WA_DeleteOnClose);
				}
				ChessWindow->show();
				ChessWindow->raise();
				ChessWindow->activateWindow();
			});
			ImportAction = file->addAction("&Import captions or media…");
			ImportAction->setShortcut(QKeySequence::Open);
			YoutubeAction = file->addAction("Import &YouTube…");
			YoutubeAction->setObjectName("youtubeImportAction");
			auto* resumeYoutube = file->addAction("Resume YouTube import…");
			QObject::connect(resumeYoutube, &QAction::triggered, Window, [this] {
				bool ok{ };
				auto id = QInputDialog::getText(Window, "Resume YouTube import", "Batch ID",
												QLineEdit::Normal, { }, &ok);
				if (ok && !id.isEmpty()) {
					Host.resume_youtube(id.toStdString());
				}
			});
			ExportAction = file->addAction("&Export selected transcript…");
			ExportAction->setObjectName("exportAction");
			ExportAction->setShortcut(QKeySequence("Ctrl+Shift+E"));
			file->addSeparator();
			auto* location = file->addAction("Library location…");
			file->addSeparator();
			file->addAction("Quit", QKeySequence::Quit, Window, &QWidget::close);
			auto* edit  = Window->menuBar()->addMenu("&Edit");
			auto* focus = edit->addAction("Find spoken words");
			focus->setShortcuts({ QKeySequence::Find, QKeySequence("Ctrl+K") });
			auto* copy = edit->addAction("Copy selected passage", QKeySequence::Copy);
			auto* play = edit->addAction("Open selected moment", QKeySequence("Ctrl+Return"));
			edit->addSeparator();
			auto* settings = edit->addAction("&Settings…");
			settings->setObjectName("settingsAction");
			settings->setMenuRole(QAction::PreferencesRole);
			settings->setShortcut(QKeySequence("Ctrl+,"));
			auto* help  = Window->menuBar()->addMenu("&Help");
			auto* about = help->addAction("About FindInMedia");
			Debounce    = new QTimer(Window);
			Debounce->setSingleShot(true);
			Debounce->setInterval(220);
			QObject::connect(Query, &QLineEdit::textChanged, Window, [this] {
				update_variant_eligibility();
				if (Preferences.SearchAsYouType) {
					Debounce->start();
				} else if (Query->text().isEmpty()) {
					run_search();
				}
			});
			QObject::connect(Query, &QLineEdit::returnPressed, Window, [this] { run_search(); });
			QObject::connect(search, &QPushButton::clicked, Window, [this] { run_search(); });
			QObject::connect(Debounce, &QTimer::timeout, Window, [this] { run_search(); });
			QObject::connect(Mode, &QComboBox::currentIndexChanged, Window, [this] { run_search(); });
			QObject::connect(CaptionVariants, &QCheckBox::toggled, Window, [this] { run_search(); });
			QObject::connect(focus, &QAction::triggered, Window, [this] {
				Query->setFocus();
				Query->selectAll();
			});
			QObject::connect(settings, &QAction::triggered, Window, [this] {
				if (!SettingsWindow) {
					SettingsWindow = new settings_window(Host, Window);
					QObject::connect(SettingsWindow.data(), &QDialog::finished, Window,
									 [this, dialog = SettingsWindow] {
										 if (SettingsWindow == dialog) {
											 SettingsWindow.clear();
										 }
									 });
				}
				SettingsWindow->show();
				SettingsWindow->raise();
				SettingsWindow->activateWindow();
			});
			QObject::connect(ImportAction, &QAction::triggered, Window, [this] { import_files(); });
			QObject::connect(add, &QPushButton::clicked, Window, [this] { import_files(); });
			QObject::connect(YoutubeAction, &QAction::triggered, Window, [this] { import_youtube(); });
			QObject::connect(ExportAction, &QAction::triggered, Window,
							 [this] { export_transcript(); });
			QObject::connect(ExportButton, &QPushButton::clicked, Window,
							 [this] { export_transcript(); });
			QObject::connect(Open, &QPushButton::clicked, Window, [this] { open_selected(); });
			QObject::connect(play, &QAction::triggered, Window, [this] { open_selected(); });
			QObject::connect(Cancel, &QPushButton::clicked, &Host, &host::cancel_operation);
			QObject::connect(copy, &QAction::triggered, Window, [this] {
				if (const auto* cue = CueModel->at(Transcript->currentIndex().row())) {
					QApplication::clipboard()->setText(q(timecode(cue->StartMs)) + " " + q(cue->Text));
				} else if (const auto* hit = ResultModel->at(Results->currentIndex().row())) {
					QApplication::clipboard()->setText(q(timecode(hit->StartMs)) + " " + q(hit->Text));
				}
			});
			QObject::connect(location, &QAction::triggered, Window, [this] {
				QMessageBox::information(Window, "Local library",
										 q(Host.data_directory()) + "\n\nCaptions and the search index are stored here. The "
																	"Rust library is preserved separately.");
			});
			QObject::connect(about, &QAction::triggered, Window, [this] {
				QMessageBox::about(
					Window, "FindInMedia",
					"FindInMedia 0.1\n\nLocal, timestamped search for spoken media.\nC++ and Qt.");
			});
			QObject::connect(all, &QPushButton::clicked, Window, [this] {
				Scope = 0;
				SourceScope.clear();
				SourceScopes->setCurrentIndex(0);
				ScopeLabel->setText("All media");
				Library->clearSelection();
				run_search();
			});
			QObject::connect(Library->selectionModel(), &QItemSelectionModel::currentChanged, Window,
							 [this](const QModelIndex& aIndex) {
								 if (Applying) {
									 return;
								 }
								 if (const auto* media = MediaModel->at(aIndex.row())) {
									 Scope = media->Id;
									 SourceScope.clear();
									 {
										 QSignalBlocker block(SourceScopes);
										 SourceScopes->setCurrentIndex(0);
									 }
									 ScopeLabel->setText("In " + q(media->Title));
									 if (Query->text().isEmpty()) {
										 Host.show_context(media->Id);
									 } else {
										 run_search();
									 }
								 }
							 });
			QObject::connect(Results->selectionModel(), &QItemSelectionModel::currentChanged, Window,
							 [this](const QModelIndex& aIndex) {
								 if (!Applying) {
									 if (const auto* hit = ResultModel->at(aIndex.row())) {
										 Host.show_context(hit->Key.MediaId, hit->Key.CueOrdinal);
									 }
								 }
							 });
			QObject::connect(Results, &QListView::doubleClicked, Window,
							 [this](const QModelIndex& aIndex) {
								 if (const auto* hit = ResultModel->at(aIndex.row())) {
									 Host.open_media(hit->Key.MediaId, hit->StartMs);
								 }
							 });
			QObject::connect(Transcript, &QTableView::doubleClicked, Window,
							 [this] { open_selected(); });
			QObject::connect(PreviousLibrary, &QPushButton::clicked, Window, [this] {
				Host.load_library(LibraryOffset >= 100 ? LibraryOffset - 100 : 0);
			});
			QObject::connect(NextLibrary, &QPushButton::clicked, Window,
							 [this] { Host.load_library(LibraryOffset + 100); });
			QObject::connect(Earlier, &QPushButton::clicked, Window, [this] {
				if (!Context.Cues.empty()) {
					Host.show_context(Context.Media.Id, std::max(0, Context.Cues.front().Ordinal - 95));
				}
			});
			QObject::connect(Later, &QPushButton::clicked, Window, [this] {
				if (!Context.Cues.empty()) {
					Host.show_context(Context.Media.Id, Context.Cues.back().Ordinal + 1);
				}
			});
			bind_projections();
			apply_settings(Host.settings());
			Open->setEnabled(false);
			ExportButton->setEnabled(false);
			ExportAction->setEnabled(false);
			Earlier->setEnabled(false);
			Later->setEnabled(false);
			PreviousLibrary->setEnabled(false);
			NextLibrary->setEnabled(false);
			Query->setFocus();
			Host.load_library();
			Host.load_collections();
		}
		void bind_projections()
		{
			QObject::connect(&Host, &host::settings_changed, Window,
							 [this](const settings_projection& aP) { apply_settings(aP); });
			QObject::connect(&Host, &host::library_changed, Window, [this](const library_projection& aP) {
				Applying = true;
				MediaModel->apply(aP.Media);
				Applying      = false;
				LibraryOffset = aP.Offset;
				LibraryTotal  = aP.Total;
				LibraryLabel->setText("Library · " + QString::number(aP.Total));
				PreviousLibrary->setEnabled(aP.Offset > 0);
				NextLibrary->setEnabled(static_cast<std::int64_t>(aP.Offset) + static_cast<std::int64_t>(aP.Media.size()) < aP.Total);
				if (!aP.Error.empty()) {
					show_status(aP.Error);
				} else if (Status->text() == "Opening library…") {
					show_status("Library ready");
				}
				if (Query->text().isEmpty()) {
					Empty->setText(
						aP.Total
							? "Search for a word or phrase.\n\nChoose media in the library to read its "
							  "transcript."
							: "Your library starts with a transcript.\n\nImport VTT or SRT captions, a "
							  "media file with a sidecar,\nor a captioned YouTube video.");
				}
			});
			QObject::connect(&Host, &host::search_changed, Window, [this](const search_projection& aP) {
				if (aP.Busy) {
					ResultLabel->setText("Searching…");
					return;
				}
				Applying = true;
				ResultModel->apply(aP.Hits);
				Applying              = false;
				const auto countLabel = QString::number(aP.Hits.size()) + (aP.HasMore ? "+ matches" : (aP.Hits.size() == 1 ? " match" : " matches"));
				ResultLabel->setText(aP.Query.empty()
										 ? "Search results"
										 : countLabel + (aP.HasMore ? " · refine to see more" : ""));
				ResultStack->setCurrentIndex(aP.Hits.empty() ? 0 : 1);
				if (!aP.Error.empty()) {
					Empty->setText(q(aP.Error));
					show_status(aP.Error);
				} else if (!aP.Query.empty() && aP.Hits.empty()) {
					Empty->setText("No matches for “" + q(aP.Query) + "”.\n\nTry fewer words or choose Any word.");
				} else if (aP.Query.empty()) {
					Empty->setText(LibraryTotal ? "Search for a word or phrase.\n\nChoose media in "
												  "the library to read its transcript."
												: "Import captions to start searching.");
				}
				if (!OperationError && aP.Error.empty() && !aP.Query.empty()) {
					show_status(countLabel.toStdString() + " for “" + aP.Query + "”");
				}
				if (!aP.Hits.empty()) {
					if (!Results->currentIndex().isValid()) {
						Results->setCurrentIndex(ResultModel->index(0));
					} else if (const auto* hit = ResultModel->at(Results->currentIndex().row())) {
						Host.show_context(hit->Key.MediaId, hit->Key.CueOrdinal);
					}
				}
			});
			QObject::connect(&Host, &host::context_changed, Window, [this](const context_projection& aP) {
				Context = aP;
				CueModel->apply(aP.Cues);
				const auto title = aP.Media.Id ? q(aP.Media.Title) : QStringLiteral("Transcript");
				ContextTitle->setText(aP.Media.Provenance.SourceKind == "local_asr"
										  ? title + QStringLiteral(" — Local transcription")
										  : title);
				ContextTitle->setToolTip(aP.Media.Provenance.Engine.empty()
											 ? QString{ }
											 : q(aP.Media.Provenance.Engine + " · " + aP.Media.Provenance.Language));
				ContextMeta->setText(
					aP.Media.Id
						? QString::number(aP.Media.CueCount) + " captions · " + q(timecode(aP.Media.DurationMs))
						: (aP.Error.empty() ? "Select a result to read its context." : q(aP.Error)));
				Open->setEnabled(aP.Media.Id && !aP.Media.PlaybackUri.empty());
				Open->setToolTip(
					aP.Media.PlaybackUri.empty()
						? "Import matching media with a VTT/SRT sidecar to enable playback."
						: "Open at the selected caption's timestamp");
				ExportButton->setEnabled(aP.Media.Id != 0);
				ExportAction->setEnabled(aP.Media.Id != 0);
				Earlier->setEnabled(!aP.Cues.empty() && aP.Cues.front().Ordinal > 0);
				Later->setEnabled(!aP.Cues.empty() && aP.Cues.back().Ordinal + 1 < aP.Media.CueCount);
				Transcript->resizeRowsToContents();
				for (int row = 0; row < CueModel->rowCount(); ++row) {
					if (CueModel->at(row)->Ordinal == aP.SelectedOrdinal) {
						Transcript->selectRow(row);
						Transcript->scrollTo(CueModel->index(row, 0),
											 QAbstractItemView::PositionAtCenter);
						break;
					}
				}
			});
			QObject::connect(&Host, &host::operation_changed, Window,
							 [this](const operation_projection& aP) {
								 Progress->setVisible(aP.Busy);
								 Cancel->setVisible(aP.Busy);
								 ImportAction->setEnabled(!aP.Busy);
								 YoutubeAction->setEnabled(!aP.Busy);
								 ExportButton->setEnabled(!aP.Busy && Context.Media.Id);
								 ExportAction->setEnabled(!aP.Busy && Context.Media.Id);
								 OperationError = aP.Error;
								 show_status(aP.Message);
							 });
		}
		void apply_settings(const settings_projection& aP)
		{
			if (!aP.Ready || aP.Busy) {
				return;
			}
			if (!PreferencesReady || Preferences != aP.Values) {
				const bool matchingChanged = !PreferencesReady || Preferences.SearchMode != aP.Values.SearchMode;
				const bool limitChanged    = Preferences.ResultLimit != aP.Values.ResultLimit;
				Preferences                = aP.Values;
				PreferencesReady           = true;
				if (matchingChanged) {
					const QSignalBlocker blocker(Mode);
					Mode->setCurrentIndex(static_cast<int>(Preferences.SearchMode));
				}
				if (!Preferences.SearchAsYouType) {
					Debounce->stop();
				}
				if (!Query->text().isEmpty() && (matchingChanged || limitChanged)) {
					run_search();
				}
			}
			if (!aP.Error.empty()) {
				OperationError = true;
				show_status("Settings: " + aP.Error);
			}
		}
		void show_status(const std::string& aMessage)
		{
			auto full   = q(aMessage);
			auto single = full;
			single.replace('\n', " · ");
			if (Status->toolTip() == full) {
				return;
			}
			Status->setText(single.left(350));
			Status->setToolTip(full);
			QAccessibleAnnouncementEvent announcement(Status, single.left(350));
			QAccessible::updateAccessibility(&announcement);
		}
		void update_variant_eligibility()
		{
			const auto eligible = caption_variants_eligible(
				Query->text().toStdString(), static_cast<search_mode>(Mode->currentIndex()));
			const QSignalBlocker block(CaptionVariants);
			if (!eligible) {
				CaptionVariants->setChecked(false);
			}
			CaptionVariants->setEnabled(eligible);
			const auto reason = eligible ? "Adds unfinished words and bounded caption spellings."
										 : "Requires one ASCII word of 3–12 characters, outside Exact phrase.";
			VariantReason->setText(reason);
			CaptionVariants->setAccessibleDescription(reason);
			CaptionVariants->setToolTip(reason);
		}
		void run_search()
		{
			Debounce->stop();
			update_variant_eligibility();
			OperationError = false;
			Host.search(Query->text().toStdString(), static_cast<search_mode>(Mode->currentIndex()),
						Scope, SourceScope, CaptionVariants->isChecked());
		}
		void import_files()
		{
			const auto               files = QFileDialog::getOpenFileNames(Window, "Import captions or media", { },
																		   "Captions and media (*.vtt *.srt *.mp4 *.mkv *.webm "
																		   "*.mp3 *.wav *.m4a *.mov);;All files (*)");
			std::vector<std::string> paths;
			for (const auto& file : files) {
				paths.push_back(file.toStdString());
			}
			Host.import_files(std::move(paths));
		}
		void import_youtube()
		{
			you_tube_dialog dialog(Host, Preferences.CaptionLanguage, Window);
			dialog.exec();
		}
		void export_transcript()
		{
			if (!Context.Media.Id) {
				return;
			}
			const QStringList filters{ "Markdown (*.md)", "Plain text (*.txt)", "WebVTT (*.vtt)",
									   "SubRip (*.srt)" };
			const QStringList formats{ "md", "txt", "vtt", "srt" };
			QString           selected = filters.at(formats.indexOf(q(Preferences.ExportFormat)));
			const auto        output   = QFileDialog::getSaveFileName(
				Window, "Export transcript", "transcript." + q(Preferences.ExportFormat),
				filters.join(";;"), &selected);
			if (output.isEmpty()) {
				return;
			}
			const auto format = formats.at(std::max<qsizetype>(0, filters.indexOf(selected)));
			Host.export_media(Context.Media.Id, output.toStdString(), format.toStdString());
		}
		void open_selected()
		{
			if (const auto* cue = CueModel->at(Transcript->currentIndex().row())) {
				Host.open_media(Context.Media.Id, cue->StartMs);
			} else if (const auto* hit = ResultModel->at(Results->currentIndex().row())) {
				Host.open_media(hit->Key.MediaId, hit->StartMs);
			}
		}
	};
	window::window(host& aHost, QWidget* aParent)
		: QMainWindow(aParent)
		, Impl(std::make_unique<impl>(this, aHost))
	{ }
	window::~window() = default;
} // namespace fim::qt
