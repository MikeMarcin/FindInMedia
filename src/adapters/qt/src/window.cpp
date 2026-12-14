#include "fim/window.hpp"
#include "fim/accessibility.hpp"
#include "fim/appearance.hpp"
#include "fim/chess_study.hpp"
#include "fim/imports_window.hpp"
#include "fim/models.hpp"
#include "fim/settings_window.hpp"
#include "fim/ui_kit.hpp"
#include "fim/youtube_dialog.hpp"

#include <QAbstractButton>
#include <QAccessible>
#include <QAction>
#include <QActionGroup>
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
#include <QPainterPath>
#include <QPixmap>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyledItemDelegate>
#include <QTableView>
#include <QTextLayout>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <map>

namespace fim::qt {
	namespace {
		/// The query field with a hairline edge, so it stays visible in themes where field and window share a colour.
		class query_field final : public QLineEdit
		{
		public:
			using QLineEdit::QLineEdit;

		protected:
			void paintEvent(QPaintEvent* aEvent) override
			{
				QLineEdit::paintEvent(aEvent);
				QPainter painter(this);
				painter.setRenderHint(QPainter::Antialiasing, true);
				painter.setPen(QPen(palette().color(QPalette::Mid), 1.0));
				painter.setBrush(Qt::NoBrush);
				painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6.0, 6.0);
			}
		};

		/// Names one picture: a media address and, for a local file, the moment.
		using preview_key = std::pair<std::string, milliseconds>;
		preview_key key_of(const std::string& aUri, milliseconds aTime)
		{
			// A YouTube video has one thumbnail; a local file has a frame for every moment.
			return { aUri, aUri.starts_with("https://") ? 0 : aTime };
		}
		/// The moment that stands for a whole media item in the library.
		milliseconds poster_time(const media& aMedia)
		{
			return std::min<milliseconds>(aMedia.DurationMs / 4, 60'000);
		}
		/// Pictures the host has delivered. A null pixmap records that a moment has no picture.
		class preview_cache
		{
		public:
			/// The picture of a moment, or null while it is unknown or when there is none.
			const QPixmap* find(const std::string& aUri, milliseconds aTime) const
			{
				const auto found = Pictures.find(key_of(aUri, aTime));
				return found == Pictures.end() || found->second.isNull() ? nullptr : &found->second;
			}
			bool known(const preview_key& aKey) const
			{
				return Pictures.contains(aKey);
			}
			void store(preview_key aKey, QPixmap aPicture)
			{
				if (Pictures.size() >= 400) {
					// Whatever is still on screen is asked for again.
					Pictures.clear();
				}
				Pictures.insert_or_assign(std::move(aKey), std::move(aPicture));
			}
			/// Forgets which moments had no picture, so they are asked for again.
			void forget_missing()
			{
				std::erase_if(Pictures, [](const auto& aEntry) { return aEntry.second.isNull(); });
			}

		private:
			std::map<preview_key, QPixmap> Pictures;
		};
		/// Draws a 16:9 media tile: the picture cropped to fill, or a quiet glyph saying what the item is.
		void paint_tile(QPainter& aPainter, const QRect& aRect, const QPixmap* aPicture, const QPalette& aPalette,
						bool aPlayable, const QString& aBadge, const QFont& aFont)
		{
			aPainter.save();
			aPainter.setRenderHint(QPainter::Antialiasing, true);
			aPainter.setRenderHint(QPainter::SmoothPixmapTransform, true);
			const QRectF area(aRect);
			QPainterPath shape;
			shape.addRoundedRect(area, 5.0, 5.0);
			aPainter.setClipPath(shape, Qt::IntersectClip);
			if (aPicture && !aPicture->isNull()) {
				const QSizeF source = aPicture->size();
				const double scale  = std::max(area.width() / source.width(), area.height() / source.height());
				const QSizeF crop(area.width() / scale, area.height() / scale);
				aPainter.drawPixmap(area, *aPicture,
									QRectF((source.width() - crop.width()) / 2.0, (source.height() - crop.height()) / 2.0, crop.width(), crop.height()));
			} else {
				aPainter.fillRect(aRect, aPalette.color(QPalette::AlternateBase));
				const double unit = std::min(area.width(), area.height()) / 6.0;
				const auto   mid  = area.center();
				aPainter.setPen(Qt::NoPen);
				aPainter.setBrush(aPalette.color(QPalette::PlaceholderText));
				if (aPlayable) {
					QPainterPath play;
					play.moveTo(mid.x() - unit * 0.8, mid.y() - unit);
					play.lineTo(mid.x() + unit, mid.y());
					play.lineTo(mid.x() - unit * 0.8, mid.y() + unit);
					play.closeSubpath();
					aPainter.drawPath(play);
				} else {
					// Caption lines: this item is words only.
					const double thick = std::max(1.5, unit * 0.34);
					aPainter.drawRoundedRect(QRectF(mid.x() - unit * 1.5, mid.y() - unit * 0.8, unit * 3.0, thick), thick / 2, thick / 2);
					aPainter.drawRoundedRect(QRectF(mid.x() - unit * 1.5, mid.y() - thick / 2, unit * 2.1, thick), thick / 2, thick / 2);
					aPainter.drawRoundedRect(QRectF(mid.x() - unit * 1.5, mid.y() + unit * 0.8 - thick, unit * 2.6, thick), thick / 2, thick / 2);
				}
			}
			if (!aBadge.isEmpty()) {
				auto font = aFont;
				font.setPointSizeF(std::max(8.0, font.pointSizeF() * 0.86));
				font.setWeight(QFont::DemiBold);
				const QFontMetrics metrics(font);
				const QSize        size(metrics.horizontalAdvance(aBadge) + 10, metrics.height() + 2);
				const QRect        pill(aRect.right() - size.width() - 3, aRect.bottom() - size.height() - 3, size.width(), size.height());
				auto               scrim = aPalette.color(QPalette::Window);
				scrim.setAlpha(232);
				aPainter.setPen(Qt::NoPen);
				aPainter.setBrush(scrim);
				aPainter.drawRoundedRect(pill, 4.0, 4.0);
				aPainter.setFont(font);
				aPainter.setPen(aPalette.color(QPalette::WindowText));
				aPainter.drawText(pill, Qt::AlignCenter, aBadge);
			}
			aPainter.setClipping(false);
			aPainter.setBrush(Qt::NoBrush);
			aPainter.setPen(QPen(aPalette.color(QPalette::Mid), 1.0));
			aPainter.drawRoundedRect(area.adjusted(0.5, 0.5, -0.5, -0.5), 5.0, 5.0);
			aPainter.restore();
		}

		/// A library row: the item's picture, its title and how much it holds.
		class media_delegate final : public QStyledItemDelegate
		{
		public:
			media_delegate(const preview_cache& aPictures, QObject* aParent)
				: QStyledItemDelegate(aParent)
				, Pictures(aPictures)
			{ }
			QSize sizeHint(const QStyleOptionViewItem& aOption, const QModelIndex&) const override
			{
				// Width follows the list, so a long title elides instead of widening it.
				return { 1, aOption.fontMetrics.height() * 2 + 18 };
			}
			void paint(QPainter* aPainter, const QStyleOptionViewItem& aOption,
					   const QModelIndex& aIndex) const override
			{
				auto opt = aOption;
				initStyleOption(&opt, aIndex);
				opt.text.clear();
				const auto* style = opt.widget ? opt.widget->style() : QApplication::style();
				style->drawControl(QStyle::CE_ItemViewItem, &opt, aPainter, opt.widget);
				const auto* model = dynamic_cast<const media_model*>(aIndex.model());
				const auto* item  = model ? model->at(aIndex.row()) : nullptr;
				if (!item) {
					return;
				}
				aPainter->save();
				aPainter->setClipRect(opt.rect);
				const bool   selected = (opt.state & QStyle::State_Selected) != 0;
				const QColor ink      = opt.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
				const QColor quiet    = selected ? ink : opt.palette.color(QPalette::PlaceholderText);
				const int    tileH    = opt.rect.height() - 12;
				const QRect  tile(opt.rect.left() + 6, opt.rect.top() + 6, tileH * 16 / 9, tileH);
				paint_tile(*aPainter, tile, Pictures.find(item->PlaybackUri, poster_time(*item)), opt.palette,
						   !item->PlaybackUri.empty(), { }, opt.font);
				const int   lineH = opt.fontMetrics.height();
				const QRect text(tile.right() + 10, tile.center().y() - lineH, opt.rect.right() - tile.right() - 16, lineH);
				aPainter->setFont(opt.font);
				aPainter->setPen(ink);
				aPainter->drawText(text, Qt::AlignLeft | Qt::AlignVCenter,
								   opt.fontMetrics.elidedText(q(item->Title), Qt::ElideRight, text.width()));
				aPainter->setPen(quiet);
				const auto meta = q(timecode(item->DurationMs)) + " · " + QString::number(item->CueCount) + (item->CueCount == 1 ? " caption" : " captions");
				aPainter->drawText(text.translated(0, lineH + 1), Qt::AlignLeft | Qt::AlignVCenter,
								   opt.fontMetrics.elidedText(meta, Qt::ElideRight, text.width()));
				aPainter->restore();
			}

		private:
			const preview_cache& Pictures;
		};

		/// A result row: the moment's picture with its timecode, the source title and the words around the match.
		class hit_delegate final : public QStyledItemDelegate
		{
		public:
			hit_delegate(const preview_cache& aPictures, QObject* aParent)
				: QStyledItemDelegate(aParent)
				, Pictures(aPictures)
			{ }
			QSize sizeHint(const QStyleOptionViewItem& aOption, const QModelIndex&) const override
			{
				// Width follows the list, so a narrow window wraps the excerpt instead of panning sideways.
				return { 1, aOption.fontMetrics.height() * 4 + 22 };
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
				const bool   selected = (opt.state & QStyle::State_Selected) != 0;
				const QColor ink      = opt.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
				const QColor quiet    = selected ? ink : opt.palette.color(QPalette::PlaceholderText);
				const auto   content  = opt.rect.adjusted(10, 10, -12, -10);
				const int    lineH    = opt.fontMetrics.height();
				// The picture carries the timecode, as a video thumbnail does.
				const int   tileW = std::clamp(opt.rect.width() / 3, 88, 136);
				const QRect tile(content.left(), content.top(), tileW, tileW * 9 / 16);
				paint_tile(*aPainter, tile, Pictures.find(hit->PlaybackUri, hit->StartMs), opt.palette,
						   !hit->PlaybackUri.empty(), q(timecode(hit->StartMs)), opt.font);
				const QRect text(tile.right() + 12, content.top() - 2, content.right() - tile.right() - 12, content.height() + 4);
				const auto  badge = hit->MatchClass == match_class::exact
					? QString{ }
					: q(match_class_name(hit->MatchClass)) + ": " + q(hit->MatchedTerm) + " · ";
				aPainter->setFont(opt.font);
				aPainter->setPen(quiet);
				aPainter->drawText(QRect(text.left(), text.top(), text.width(), lineH), Qt::AlignLeft | Qt::AlignVCenter,
								   opt.fontMetrics.elidedText(badge + q(hit->Title), Qt::ElideRight, text.width()));
				// The excerpt starts just before the match, so the matched words are always in view.
				const std::string_view spoken(hit->Text);
				const auto             begin   = static_cast<std::size_t>(std::clamp<std::int64_t>(hit->MatchBegin, 0, static_cast<std::int64_t>(spoken.size())));
				const auto             end     = static_cast<std::size_t>(std::clamp<std::int64_t>(hit->MatchEnd, static_cast<std::int64_t>(begin), static_cast<std::int64_t>(spoken.size())));
				const auto             full    = q(spoken);
				const auto             before  = q(spoken.substr(0, begin)).size();
				const auto             matched = q(spoken.substr(begin, end - begin)).size();
				auto                   start   = std::max<qsizetype>(0, before - 48);
				if (start > 0) {
					if (const auto space = full.indexOf(' ', start); space >= 0 && space < before) {
						start = space + 1;
					}
				}
				auto      excerpt = full.mid(start, 420);
				qsizetype shift{ };
				if (start > 0) {
					excerpt.prepend("… ");
					shift = 2;
				}
				if (start + 420 < full.size()) {
					excerpt.append(" …");
				}
				excerpt.replace('\n', ' ');
				QTextLayout layout(excerpt, opt.font);
				QTextOption wrap;
				wrap.setWrapMode(QTextOption::WordWrap);
				layout.setTextOption(wrap);
				if (matched > 0) {
					QTextLayout::FormatRange emphasis;
					emphasis.start  = static_cast<int>(before - start + shift);
					emphasis.length = static_cast<int>(matched);
					emphasis.format.setFontWeight(QFont::Bold);
					if (!selected) {
						auto wash = opt.palette.color(QPalette::Highlight);
						wash.setAlpha(64);
						emphasis.format.setBackground(wash);
					}
					layout.setFormats({ emphasis });
				}
				const auto ellipsis = opt.fontMetrics.horizontalAdvance(QStringLiteral(" …"));
				const int  maxLines = std::max(1, (text.height() - lineH - 2) / lineH);
				double     y{ };
				QTextLine  last;
				layout.beginLayout();
				for (int row = 0; row < maxLines; ++row) {
					auto line = layout.createLine();
					if (!line.isValid()) {
						break;
					}
					line.setLineWidth(row + 1 == maxLines ? std::max(20, text.width() - ellipsis) : text.width());
					line.setPosition({ 0.0, y });
					y += line.height();
					last = line;
				}
				layout.endLayout();
				aPainter->setPen(ink);
				const QPointF origin(text.left(), text.top() + lineH + 3);
				layout.draw(aPainter, origin);
				if (last.isValid() && last.textStart() + last.textLength() < excerpt.size()) {
					aPainter->drawText(QPointF(origin.x() + last.naturalTextWidth(), origin.y() + last.y() + last.ascent()), QStringLiteral(" …"));
				}
				if (!selected) {
					aPainter->setPen(opt.palette.color(QPalette::Mid));
					aPainter->drawLine(opt.rect.left() + 10, opt.rect.bottom(), opt.rect.right() - 12, opt.rect.bottom());
				}
				aPainter->restore();
			}

		private:
			const preview_cache& Pictures;
		};

		/// The selected moment as a picture; pressing it plays from there.
		class moment_preview final : public QAbstractButton
		{
		public:
			explicit moment_preview(QWidget* aParent)
				: QAbstractButton(aParent)
			{
				setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
				setFixedHeight(180);
				setCursor(Qt::PointingHandCursor);
				setFocusPolicy(Qt::StrongFocus);
			}
			void set_picture(QPixmap aPicture)
			{
				Picture = std::move(aPicture);
				update();
			}
			void set_badge(QString aBadge)
			{
				Badge = std::move(aBadge);
				update();
			}
			bool has_picture() const
			{
				return !Picture.isNull();
			}
			QSize sizeHint() const override
			{
				return { 320, 180 };
			}
			QSize minimumSizeHint() const override
			{
				return { 128, 72 };
			}

		protected:
			void resizeEvent(QResizeEvent* aEvent) override
			{
				QAbstractButton::resizeEvent(aEvent);
				// As tall as 16:9 needs at this width, up to a limit that leaves the transcript most of the pane.
				if (const int tall = std::clamp(width() * 9 / 16, 72, 270); tall != height()) {
					setFixedHeight(tall);
				}
			}
			void paintEvent(QPaintEvent*) override
			{
				QPainter painter(this);
				// Keep 16:9 inside whatever room the pane gives.
				const int   tileW = std::min(width(), height() * 16 / 9);
				const QRect tile((width() - tileW) / 2, 0, tileW, tileW * 9 / 16);
				paint_tile(painter, tile, Picture.isNull() ? nullptr : &Picture, palette(), true, Badge, font());
				painter.setRenderHint(QPainter::Antialiasing, true);
				if (!Picture.isNull()) {
					// A play disc says the picture is a control; it firms up under the pointer or focus.
					const QPointF mid  = QRectF(tile).center();
					auto          disc = palette().color(QPalette::Window);
					disc.setAlpha(underMouse() || hasFocus() ? 240 : 190);
					painter.setPen(Qt::NoPen);
					painter.setBrush(disc);
					painter.drawEllipse(mid, 22.0, 22.0);
					QPainterPath play;
					play.moveTo(mid.x() - 6.0, mid.y() - 9.0);
					play.lineTo(mid.x() + 10.0, mid.y());
					play.lineTo(mid.x() - 6.0, mid.y() + 9.0);
					play.closeSubpath();
					painter.setBrush(palette().color(QPalette::WindowText));
					painter.drawPath(play);
				}
				if (hasFocus()) {
					painter.setBrush(Qt::NoBrush);
					painter.setPen(QPen(palette().color(QPalette::Highlight), 2.0));
					painter.drawRoundedRect(QRectF(tile).adjusted(1.0, 1.0, -1.0, -1.0), 5.0, 5.0);
				}
			}
			void enterEvent(QEnterEvent* aEvent) override
			{
				QAbstractButton::enterEvent(aEvent);
				update();
			}
			void leaveEvent(QEvent* aEvent) override
			{
				QAbstractButton::leaveEvent(aEvent);
				update();
			}

		private:
			QPixmap Picture;
			QString Badge;
		};
		QLabel* label(QString aText, QWidget* aParent, bool aHeading = false)
		{
			auto* result = new QLabel(std::move(aText), aParent);
			result->setTextFormat(Qt::PlainText);
			if (aHeading) {
				style_heading(result);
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
		preview_cache             Pictures;
		moment_preview*           Preview{ };
		std::string               PreviewUri;
		QTimer*                   PreviewTimer{ };
		QTimer*                   HintTimer{ };
		QStackedWidget*           ContextStack{ };
		QLabel*                   ContextHint{ };
		QWidget*                  ScopeRow{ };
		QWidget*                  SourcePages{ };
		QWidget*                  LibraryPages{ };
		QWidget*                  ContextPages{ };
		QWidget*                  EmptyActions{ };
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
		bool                      ThemeApplied{ };
		QActionGroup*             ThemeActions{ };
		QPointer<settings_window> SettingsWindow;
		QPointer<chess_study>     ChessWindow;
		QPointer<imports_window>  ImportsWindow;
		quiet_button*             Imports;
		quiet_button *            ReviewImports, *FirstImport;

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
			auto* searchRow = new QHBoxLayout;
			Query           = new query_field(root);
			Query->setObjectName("search");
			Query->setAccessibleName("Search spoken words");
			Query->setPlaceholderText("Search the words spoken in your media…");
			Query->setClearButtonEnabled(true);
			Query->setMaxLength(512);
			Query->setMinimumHeight(38);
			Query->setTextMargins(8, 0, 4, 0);
			Mode = new QComboBox(root);
			Mode->setObjectName("searchMode");
			Mode->setAccessibleName("Search matching mode");
			Mode->addItems({ "All words", "Exact phrase", "Any word" });
			enable_row_accessibility(Mode->view());
			auto* search = new quiet_button("Search", root);
			search->setAccessibleName("Run search");
			search->set_emphasized(true);
			search->setMinimumHeight(38);
			search->setMinimumWidth(88);
			searchRow->addWidget(Query, 1);
			searchRow->addWidget(Mode);
			searchRow->addWidget(search);
			rootLayout->addLayout(searchRow);
			rootLayout->addSpacing(4);
			auto* splitter = new QSplitter(Qt::Horizontal, root);
			rootLayout->addWidget(splitter, 1);
			auto* left       = new QWidget(splitter);
			auto* leftLayout = new QVBoxLayout(left);
			leftLayout->setContentsMargins(0, 6, 10, 0);
			auto* libraryHeader = new QHBoxLayout;
			LibraryLabel        = label("Library", left, true);
			auto* add           = new quiet_button("Import…", left);
			add->setObjectName("importFiles");
			add->setToolTip("Import caption files, or media with its captions beside it");
			libraryHeader->addWidget(LibraryLabel, 1);
			libraryHeader->addWidget(add);
			leftLayout->addLayout(libraryHeader);
			auto* sources       = new QHBoxLayout;
			auto* youtubeButton = new quiet_button("YouTube…", left);
			youtubeButton->setObjectName("libraryYouTube");
			auto* chessButton = new quiet_button("Chess study…", left);
			chessButton->setObjectName("libraryChess");
			sources->addWidget(youtubeButton);
			sources->addWidget(chessButton);
			leftLayout->addLayout(sources);
			// Source controls appear once a YouTube source has been imported.
			SourceScopes = new QComboBox(left);
			SourceScopes->setObjectName("sourceScopes");
			SourceScopes->setAccessibleName("Retained YouTube source scope");
			SourceScopes->addItem("All sources", QString{ });
			SourceScopes->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
			SourceScopes->setMinimumContentsLength(12);
			enable_row_accessibility(SourceScopes->view());
			SourceScopes->hide();
			leftLayout->addWidget(SourceScopes);
			SourcePages           = new QWidget(left);
			auto* collectionPages = new QHBoxLayout(SourcePages);
			collectionPages->setContentsMargins(0, 0, 0, 0);
			PreviousCollections = new quiet_button("Previous sources", SourcePages);
			NextCollections     = new quiet_button("More sources", SourcePages);
			collectionPages->addWidget(PreviousCollections);
			collectionPages->addWidget(NextCollections);
			leftLayout->addWidget(SourcePages);
			PreviousCollections->setEnabled(false);
			NextCollections->setEnabled(false);
			SourcePages->hide();
			QObject::connect(
				SourceScopes, qOverload<int>(&QComboBox::currentIndexChanged), Window, [this] {
					SourceScope = SourceScopes->currentData().toString().toStdString();
					Scope       = 0;
					show_scope(SourceScope.empty() ? QString{ } : SourceScopes->currentText());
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
					SourceScopes->setVisible(SourceScopes->count() > 1);
					SourcePages->setVisible(PreviousCollections->isEnabled() || NextCollections->isEnabled());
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
			Library->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
			Library->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
			Library->setResizeMode(QListView::Adjust);
			Library->setItemDelegate(new media_delegate(Pictures, Library));
			leftLayout->addWidget(Library, 1);
			// Paging appears only for a library longer than one page.
			LibraryPages  = new QWidget(left);
			auto* pageRow = new QHBoxLayout(LibraryPages);
			pageRow->setContentsMargins(0, 0, 0, 0);
			PreviousLibrary = new quiet_button("Previous", LibraryPages);
			NextLibrary     = new quiet_button("Next", LibraryPages);
			pageRow->addWidget(PreviousLibrary);
			pageRow->addWidget(NextLibrary);
			leftLayout->addWidget(LibraryPages);
			LibraryPages->hide();
			auto* center       = new QWidget(splitter);
			auto* centerLayout = new QVBoxLayout(center);
			centerLayout->setContentsMargins(8, 6, 8, 0);
			auto* resultHeader = new QHBoxLayout;
			ResultLabel        = label("Search results", center, true);
			CaptionVariants    = new QCheckBox("&Include caption variants", center);
			CaptionVariants->setObjectName("captionVariants");
			CaptionVariants->setAccessibleName("Include caption variants");
			resultHeader->addWidget(ResultLabel, 1);
			resultHeader->addWidget(CaptionVariants);
			centerLayout->addLayout(resultHeader);
			update_variant_eligibility();
			// The scope line appears only while a search is narrowed to one item or source.
			ScopeRow          = new QWidget(center);
			auto* scopeLayout = new QHBoxLayout(ScopeRow);
			scopeLayout->setContentsMargins(0, 0, 0, 0);
			ScopeLabel = label("", ScopeRow);
			ScopeLabel->setObjectName("scope");
			ScopeLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
			style_muted(ScopeLabel);
			auto* all = new quiet_button("Search all media", ScopeRow);
			all->setObjectName("allMedia");
			scopeLayout->addWidget(ScopeLabel, 1);
			scopeLayout->addWidget(all);
			centerLayout->addWidget(ScopeRow);
			ScopeRow->hide();
			ResultStack       = new QStackedWidget(center);
			auto* emptyPage   = new QWidget(center);
			auto* emptyLayout = new QVBoxLayout(emptyPage);
			emptyLayout->addStretch(1);
			Empty = label("Your library starts with a transcript.", emptyPage);
			Empty->setObjectName("emptyState");
			Empty->setAlignment(Qt::AlignCenter);
			style_muted(Empty);
			Empty->setWordWrap(true);
			emptyLayout->addWidget(Empty);
			// An empty library offers the two ways in, right where the eye is.
			EmptyActions       = new QWidget(emptyPage);
			auto* emptyButtons = new QHBoxLayout(EmptyActions);
			FirstImport        = new quiet_button("Import files…", EmptyActions);
			ReviewImports      = new quiet_button(tr("View imports"), EmptyActions);
			ReviewImports->setObjectName("emptyViewImports");
			ReviewImports->set_emphasized(true);
			ReviewImports->hide();
			auto* importYoutube = new quiet_button("Import from YouTube…", EmptyActions);
			FirstImport->setObjectName("emptyImportFiles");
			importYoutube->setObjectName("emptyImportYoutube");
			FirstImport->set_emphasized(true);
			emptyButtons->addStretch(1);
			emptyButtons->addWidget(ReviewImports);
			emptyButtons->addWidget(FirstImport);
			emptyButtons->addWidget(importYoutube);
			emptyButtons->addStretch(1);
			emptyLayout->addWidget(EmptyActions);
			EmptyActions->hide();
			emptyLayout->addStretch(1);
			QObject::connect(FirstImport, &QPushButton::clicked, Window, [this] { import_files(); });
			QObject::connect(importYoutube, &QPushButton::clicked, Window, [this] { import_youtube(); });
			ResultStack->addWidget(emptyPage);
			Results = new QListView(center);
			Results->setObjectName("results");
			Results->setAccessibleName("Timestamped search results");
			Results->setModel(ResultModel);
			enable_row_accessibility(Results);
			Results->setItemDelegate(new hit_delegate(Pictures, Results));
			Results->setEditTriggers(QAbstractItemView::NoEditTriggers);
			Results->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
			Results->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
			Results->setResizeMode(QListView::Adjust);
			ResultStack->addWidget(Results);
			centerLayout->addWidget(ResultStack, 1);
			auto* right      = new QWidget(splitter);
			auto* rightOuter = new QVBoxLayout(right);
			rightOuter->setContentsMargins(10, 6, 0, 0);
			ContextStack = new QStackedWidget(right);
			ContextHint  = label("Select a result to see the moment\nand read around it.", right);
			ContextHint->setObjectName("contextHint");
			ContextHint->setAlignment(Qt::AlignCenter);
			ContextHint->setWordWrap(true);
			style_muted(ContextHint);
			ContextStack->addWidget(ContextHint);
			auto* moment      = new QWidget(right);
			auto* rightLayout = new QVBoxLayout(moment);
			rightLayout->setContentsMargins(0, 0, 0, 0);
			Preview = new moment_preview(moment);
			Preview->setObjectName("momentPreview");
			Preview->hide();
			rightLayout->addWidget(Preview);
			ContextTitle = label("Transcript", moment, true);
			ContextTitle->setObjectName("contextTitle");
			ContextTitle->setWordWrap(true);
			rightLayout->addWidget(ContextTitle);
			ContextMeta = label("", moment);
			ContextMeta->setWordWrap(true);
			style_muted(ContextMeta);
			rightLayout->addWidget(ContextMeta);
			auto* actions = new QHBoxLayout;
			Open          = new quiet_button("Open at time", moment);
			Open->setObjectName("openAtTime");
			ExportButton = new quiet_button("Export…", moment);
			ExportButton->setObjectName("exportTranscript");
			actions->addWidget(Open);
			actions->addWidget(ExportButton);
			actions->addStretch(1);
			rightLayout->addLayout(actions);
			Transcript = new QTableView(moment);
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
			Transcript->setShowGrid(false);
			rightLayout->addWidget(Transcript, 1);
			// Paging appears only when the transcript continues past what is loaded.
			ContextPages       = new QWidget(moment);
			auto* contextPages = new QHBoxLayout(ContextPages);
			contextPages->setContentsMargins(0, 0, 0, 0);
			Earlier = new quiet_button("Earlier", ContextPages);
			Later   = new quiet_button("Later", ContextPages);
			Earlier->setAccessibleName("Earlier transcript captions");
			Later->setAccessibleName("Later transcript captions");
			contextPages->addWidget(Earlier);
			contextPages->addWidget(Later);
			rightLayout->addWidget(ContextPages);
			ContextPages->hide();
			ContextStack->addWidget(moment);
			rightOuter->addWidget(ContextStack);
			PreviewTimer = new QTimer(Window);
			PreviewTimer->setSingleShot(true);
			PreviewTimer->setInterval(60);
			QObject::connect(PreviewTimer, &QTimer::timeout, Window, [this] { request_previews(); });
			// A selection change clears the transcript for an instant; the hint waits so the pane does not blink.
			HintTimer = new QTimer(Window);
			HintTimer->setSingleShot(true);
			HintTimer->setInterval(200);
			QObject::connect(HintTimer, &QTimer::timeout, Window, [this] { show_context(context_projection{ }); });
			QObject::connect(Results->verticalScrollBar(), &QScrollBar::valueChanged, PreviewTimer, qOverload<>(&QTimer::start));
			QObject::connect(Results->verticalScrollBar(), &QScrollBar::rangeChanged, PreviewTimer, qOverload<>(&QTimer::start));
			QObject::connect(Library->verticalScrollBar(), &QScrollBar::valueChanged, PreviewTimer, qOverload<>(&QTimer::start));
			QObject::connect(Library->verticalScrollBar(), &QScrollBar::rangeChanged, PreviewTimer, qOverload<>(&QTimer::start));
			QObject::connect(Transcript->selectionModel(), &QItemSelectionModel::currentRowChanged, Window, [this] {
				show_preview();
				PreviewTimer->start();
			});
			QObject::connect(Preview, &QAbstractButton::clicked, Window, [this] { open_selected(); });
			QObject::connect(&Host, &host::preview_changed, Window, [this](const preview_projection& aP) {
				QPixmap picture;
				if (!aP.Image.empty()) {
					picture.loadFromData(reinterpret_cast<const uchar*>(aP.Image.data()), static_cast<uint>(aP.Image.size()), "JPG");
				}
				Pictures.store({ aP.Uri, aP.Time }, std::move(picture));
				Results->viewport()->update();
				Library->viewport()->update();
				show_preview();
			});
			splitter->setSizes({ 270, 520, 420 });
			splitter->setCollapsible(0, false);
			splitter->setCollapsible(1, false);
			Window->setCentralWidget(root);

			Status = make_elided_label(tr("Opening library…"), Window);
			Status->setObjectName("status");
			Status->setAccessibleName("Application status");
			auto* statusPane = new QWidget(Window);
			auto* statusRow  = new QHBoxLayout(statusPane);
			statusRow->setContentsMargins(kPaneMargin, 0, 0, 0);
			statusRow->addWidget(Status);
			Window->statusBar()->addWidget(statusPane, 1);
			Progress = new QProgressBar(Window);
			Progress->setRange(0, 0);
			Progress->setMaximumWidth(90);
			Cancel = new QPushButton("Cancel", Window);
			Cancel->setObjectName("cancelOperation");
			Window->statusBar()->addPermanentWidget(Progress);
			Window->statusBar()->addPermanentWidget(Cancel);
			Imports = new quiet_button(tr("Imports"), Window);
			Imports->setObjectName("showImports");
			Imports->setAccessibleName(tr("View background imports"));
			Window->statusBar()->addPermanentWidget(Imports);
			Progress->hide();
			Cancel->hide();
			auto* file  = Window->menuBar()->addMenu("&File");
			auto* chess = file->addAction("Chess &study…");
			chess->setObjectName("chessStudyAction");
			QObject::connect(chessButton, &QPushButton::clicked, chess, &QAction::trigger);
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
			QObject::connect(youtubeButton, &QPushButton::clicked, YoutubeAction, &QAction::trigger);
			QObject::connect(YoutubeAction, &QAction::enabledChanged, youtubeButton, &QPushButton::setEnabled);
			QObject::connect(ImportAction, &QAction::enabledChanged, add, &QPushButton::setEnabled);
			auto* showQueue = file->addAction(tr("Show &Imports"));
			showQueue->setShortcut(QKeySequence("Ctrl+Shift+I"));
			showQueue->setObjectName("showImportsAction");
			QObject::connect(Imports, &QPushButton::clicked, showQueue, &QAction::trigger);
			QObject::connect(ReviewImports, &QPushButton::clicked, showQueue, &QAction::trigger);
			auto* storage = new QAction(Window);
			QObject::connect(showQueue, &QAction::triggered, Window, [this, storage] {
				if (!ImportsWindow) {
					ImportsWindow = new imports_window(Host, ImportAction, YoutubeAction, storage, Window);
					ImportsWindow->setAttribute(Qt::WA_DeleteOnClose);
				}
				ImportsWindow->show();
				ImportsWindow->raise();
				ImportsWindow->activateWindow();
			});
			QObject::connect(&Host, &host::imports_changed, Window, [this] { show_imports(); });
			show_imports();
			auto* resumeYoutube = file->addAction(tr("Resume captions by batch ID…"));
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
			// The same six themes the Settings window offers, one click away.
			auto* view      = Window->menuBar()->addMenu("&View");
			auto* themeMenu = view->addMenu("&Theme");
			ThemeActions    = new QActionGroup(Window);
			ThemeActions->setExclusive(true);
			for (const auto mode : all_theme_modes) {
				auto* choice = themeMenu->addAction(theme_mode_name(mode));
				choice->setCheckable(true);
				choice->setChecked(mode == theme_mode::system);
				choice->setData(q(theme_mode_id(mode)));
				choice->setObjectName("themeAction_" + q(theme_mode_id(mode)));
				ThemeActions->addAction(choice);
				if (mode == theme_mode::dark) {
					themeMenu->addSeparator();
				}
				QObject::connect(choice, &QAction::triggered, Window, [this, mode] { choose_theme(mode); });
			}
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
			QObject::connect(storage, &QAction::triggered, Window, [this, settings] {
				settings->trigger();
				if (SettingsWindow) {
					SettingsWindow->focus_chess_limit();
				}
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
				show_scope({ });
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
									 show_scope(q(media->Title));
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
			QWidget::setTabOrder(Query, Mode);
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
				LibraryPages->setVisible(PreviousLibrary->isEnabled() || NextLibrary->isEnabled());
				PreviewTimer->start();
				if (!aP.Error.empty()) {
					show_status(aP.Error);
				} else if (Status->text() == "Opening library…") {
					show_status("Library ready");
				}
				if (Query->text().isEmpty()) {
					show_idle();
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
				ResultLabel->setText(aP.Query.empty() ? "Search results" : countLabel);
				ResultLabel->setToolTip(aP.HasMore ? "More moments match. Refine the search to see them." : QString{ });
				ResultStack->setCurrentIndex(aP.Hits.empty() ? 0 : 1);
				if (!aP.Error.empty()) {
					Empty->setText(q(aP.Error));
					EmptyActions->hide();
					show_status(aP.Error);
				} else if (!aP.Query.empty() && aP.Hits.empty()) {
					Empty->setText("No matches for “" + q(aP.Query) + "”.\n\nTry fewer words or choose Any word.");
					EmptyActions->hide();
				} else if (aP.Query.empty()) {
					show_idle();
					if (!OperationError) {
						// The count of the last search no longer describes what is on screen.
						show_status("Library ready");
					}
				}
				PreviewTimer->start();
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
				if (!aP.Media.Id && aP.Error.empty() && Context.Media.Id) {
					// The host clears the context before it loads the next one; wait before showing the hint.
					HintTimer->start();
					return;
				}
				HintTimer->stop();
				show_context(aP);
			});
			QObject::connect(&Host, &host::operation_changed, Window,
							 [this](const operation_projection& aP) {
								 Progress->setRange(0, aP.Permille < 0 ? 0 : 1000);
								 if (aP.Permille >= 0) {
									 Progress->setValue(aP.Permille);
								 }

								 const bool importing = std::ranges::any_of(Host.imports().Jobs, [](const auto& aJob) { return aJob.State == import_state::running || aJob.State == import_state::stopping; });
								 Cancel->setVisible(aP.Busy && !importing);
								 Progress->setVisible(aP.Busy && !importing);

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
				const bool themeChanged    = !PreferencesReady || Preferences.Theme != aP.Values.Theme;
				const bool picturesChanged = !PreferencesReady || Preferences.YoutubeThumbnails != aP.Values.YoutubeThumbnails;
				Preferences                = aP.Values;
				PreferencesReady           = true;
				if (matchingChanged) {
					const QSignalBlocker blocker(Mode);
					Mode->setCurrentIndex(static_cast<int>(Preferences.SearchMode));
				}
				if (!Preferences.SearchAsYouType) {
					Debounce->stop();
				}
				if (themeChanged) {
					show_theme(theme_mode_from_id(Preferences.Theme));
				}
				if (picturesChanged) {
					// Thumbnails that could not be fetched before may be allowed now.
					Pictures.forget_missing();
					PreviewTimer->start();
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
		void show_theme(theme_mode aMode)
		{
			if (current_theme_mode() != aMode || !ThemeApplied) {
				apply_theme(aMode);
				ThemeApplied = true;
			}
			for (auto* choice : ThemeActions->actions()) {
				choice->setChecked(choice->data().toString() == q(theme_mode_id(aMode)));
			}
		}
		void choose_theme(theme_mode aMode)
		{
			const auto& stored = Host.settings();
			if (stored.Ready && !stored.Busy && stored.Writable) {
				auto next  = stored.Values;
				next.Theme = std::string(theme_mode_id(aMode));
				Host.save_settings(next);
				return;
			}
			// Preferences that cannot be written still get the theme for this session.
			show_theme(aMode);
		}
		void show_scope(const QString& aName)
		{
			ScopeLabel->setText(aName.isEmpty() ? QString{ } : "In " + aName);
			ScopeLabel->setToolTip(aName);
			ScopeRow->setVisible(!aName.isEmpty());
		}
		/// The centre of the window while nothing is being searched.
		void show_idle()
		{
			Empty->setText(LibraryTotal
							   ? "Search for a word or phrase.\n\nOr choose an item in the library to read its transcript."
							   : "Your library starts with a transcript.\n\nImport VTT or SRT captions, a media file with its "
								 "captions beside it, or a captioned YouTube video.");
			const auto& jobs       = Host.imports().Jobs;
			const bool  unfinished = !LibraryTotal && std::ranges::any_of(jobs, [](const auto& aJob) { return aJob.State != import_state::complete; });
			if (unfinished) {
				const bool limited  = std::ranges::any_of(jobs, [](const auto& aJob) { return aJob.Limited; });
				const bool chess    = std::ranges::any_of(jobs, [](const auto& aJob) { return aJob.Request.Chess; });
				auto       text     = limited ? tr("YouTube paused caption requests (HTTP 429).") : tr("No transcripts are ready yet.");
				const bool retrying = std::ranges::any_of(jobs, [](const auto& aJob) {
					return aJob.Limited && !aJob.Request.Retry.exhausted() && (aJob.State == import_state::running || aJob.State == import_state::queued);
				});
				text += "\n\n" + (retrying ? tr("Captions will retry automatically. Open Imports for details.") : tr("Open Imports to check progress or resume unfinished work."));
				if (chess) {
					text += "\n" + tr("Saved positions are available in Chess study.");
				}
				Empty->setText(text);
			}
			ReviewImports->setVisible(unfinished);
			FirstImport->setVisible(!unfinished);
			EmptyActions->setVisible(LibraryTotal == 0);
		}
		void show_context(const context_projection& aP)
		{
			Context = aP;
			CueModel->apply(aP.Cues);
			ContextStack->setCurrentIndex(aP.Media.Id ? 1 : 0);
			ContextHint->setText(aP.Error.empty() ? "Select a result to see the moment\nand read around it." : q(aP.Error));
			const auto title = aP.Media.Id ? q(aP.Media.Title) : QStringLiteral("Transcript");
			ContextTitle->setText(aP.Media.Provenance.SourceKind == "local_asr"
									  ? title + QStringLiteral(" — Local transcription")
									  : title);
			ContextTitle->setToolTip(aP.Media.Provenance.Engine.empty()
										 ? QString{ }
										 : q(aP.Media.Provenance.Engine + " · " + aP.Media.Provenance.Language));
			ContextMeta->setText(aP.Media.Id ? QString::number(aP.Media.CueCount) + " captions · " + q(timecode(aP.Media.DurationMs))
											 : QString{ });
			Open->setEnabled(aP.Media.Id && !aP.Media.PlaybackUri.empty());
			Open->setToolTip(
				aP.Media.PlaybackUri.empty()
					? "No video is linked to these captions. Import the media file with its captions beside it to play it."
					: "Open at the selected caption's timestamp");
			ExportButton->setEnabled(aP.Media.Id != 0);
			ExportAction->setEnabled(aP.Media.Id != 0);
			Earlier->setEnabled(!aP.Cues.empty() && aP.Cues.front().Ordinal > 0);
			Later->setEnabled(!aP.Cues.empty() && aP.Cues.back().Ordinal + 1 < aP.Media.CueCount);
			ContextPages->setVisible(Earlier->isEnabled() || Later->isEnabled());
			Transcript->resizeRowsToContents();
			for (int row = 0; row < CueModel->rowCount(); ++row) {
				if (CueModel->at(row)->Ordinal == aP.SelectedOrdinal) {
					Transcript->selectRow(row);
					Transcript->scrollTo(CueModel->index(row, 0), QAbstractItemView::PositionAtCenter);
					break;
				}
			}
			show_preview();
			PreviewTimer->start();
		}
		/// The moment the preview stands for: the selected caption, else the item's poster moment.
		milliseconds context_time() const
		{
			if (const auto* cue = CueModel->at(Transcript->currentIndex().row())) {
				return cue->StartMs;
			}
			return poster_time(Context.Media);
		}
		void show_preview()
		{
			const auto& uri      = Context.Media.PlaybackUri;
			const bool  playable = Context.Media.Id && !uri.empty();
			// Captions with no linked media have nothing to show; the transcript takes the room.
			Preview->setVisible(playable);
			if (!playable) {
				Preview->set_picture({ });
				PreviewUri.clear();
				return;
			}
			const auto time = context_time();
			if (const auto* picture = Pictures.find(uri, time)) {
				Preview->set_picture(*picture);
			} else if (PreviewUri != uri || Pictures.known(key_of(uri, time))) {
				// While the next frame of the same media loads, the last one stays.
				Preview->set_picture({ });
			}
			PreviewUri = uri;
			Preview->set_badge(q(timecode(time)));
			Preview->setToolTip("Play from " + q(timecode(time)));
			Preview->setAccessibleName("Play from " + q(timecode(time)));
		}
		void want(std::vector<preview_request>& aWanted, const std::string& aUri, milliseconds aTime) const
		{
			if (aUri.empty()) {
				return;
			}
			auto key = key_of(aUri, aTime);
			if (Pictures.known(key)) {
				return;
			}
			preview_request request{ std::move(key.first), key.second };
			if (std::find(aWanted.begin(), aWanted.end(), request) == aWanted.end()) {
				aWanted.push_back(std::move(request));
			}
		}
		/// Rows a list shows now, plus a couple below the fold.
		static std::pair<int, int> shown_rows(const QListView* aView, int aCount)
		{
			const auto first = aView->indexAt(QPoint(8, 8));
			const auto last  = aView->indexAt(QPoint(8, aView->viewport()->height() - 8));
			const int  from  = first.isValid() ? first.row() : 0;
			const int  to    = last.isValid() ? last.row() + 2 : from + 12;
			return { from, std::min(aCount, to + 1) };
		}
		/// Asks the host for the pictures on screen that are not known yet: the selected moment first.
		void request_previews()
		{
			std::vector<preview_request> wanted;
			if (Context.Media.Id) {
				want(wanted, Context.Media.PlaybackUri, context_time());
			}
			for (auto [row, end] = shown_rows(Results, ResultModel->rowCount()); row < end; ++row) {
				if (const auto* hit = ResultModel->at(row)) {
					want(wanted, hit->PlaybackUri, hit->StartMs);
				}
			}
			for (auto [row, end] = shown_rows(Library, MediaModel->rowCount()); row < end; ++row) {
				if (const auto* item = MediaModel->at(row)) {
					want(wanted, item->PlaybackUri, poster_time(*item));
				}
			}
			if (!wanted.empty()) {
				Host.load_previews(std::move(wanted));
			}
		}
		void show_imports()
		{
			int running{ }, queued{ }, waiting{ }, attention{ };
			for (const auto& job : Host.imports().Jobs) {
				running += job.State == import_state::running || job.State == import_state::stopping;
				queued += job.State == import_state::queued;
				waiting += job.State == import_state::queued && job.waits_for_captions() && Host.imports().CaptionRetryAt;
				attention += job.resumable();
			}
			QStringList parts{ tr("Imports") };
			if (running) {
				parts << tr("1 running");
			}
			if (queued > waiting) {
				parts << tr("%1 queued").arg(queued - waiting);
			}
			if (waiting) {
				parts << tr("%1 waiting").arg(waiting);
			}
			if (attention) {
				parts << tr("%1 to review").arg(attention);
			}
			if (!Host.imports().Warning.empty()) {
				parts << tr("History warning");
			}
			if (!LibraryTotal && Query->text().isEmpty() && !EmptyActions->isHidden()) {
				show_idle();
			}
			Imports->setText(parts.join("  ·  "));
			Imports->set_emphasized(running || queued || attention || !Host.imports().Warning.empty());
			Imports->setToolTip(tr("View progress, review problems or resume unfinished imports"));
		}
		void show_status(const std::string& aMessage)
		{
			auto full   = q(aMessage);
			auto single = full;
			single.replace('\n', " · ");
			if (Status->text() == single.left(350)) {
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
																		   "*.mp3 *.wav *.m4a *.mov *.m4v);;All files (*)");
			std::vector<std::string> paths;
			for (const auto& file : files) {
				paths.push_back(file.toStdString());
			}
			bool chess = false;
			if (std::any_of(files.begin(), files.end(), [](const QString& aName) {
					const auto ext = aName.section('.', -1).toLower();
					return ext == "mp4" || ext == "mkv" || ext == "webm" || ext == "mov" || ext == "m4v";
				})) {
				QMessageBox options(QMessageBox::Question, "Import media", "Import the selected files?", QMessageBox::Ok | QMessageBox::Cancel, Window);
				options.setObjectName("mediaImportOptions");
				options.button(QMessageBox::Ok)->setText("Import");
				options.setInformativeText("Scan each video from start to finish for chess positions. Captions are optional.");
				auto* check = new QCheckBox("Chess content · Index board positions", &options);
				check->setObjectName("localChess");
				options.setCheckBox(check);
				if (options.exec() != QMessageBox::Ok) {
					return;
				}
				chess = check->isChecked();
			}
			Host.import_files(std::move(paths), chess);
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
