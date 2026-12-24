#include "fim/ui_kit.hpp"
#include "fim/appearance.hpp"

#include <QAbstractItemModel>
#include <QAbstractItemView>
#include <QApplication>
#include <QFocusEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidgetItem>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QTextDocument>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace fim::qt {

	namespace {

		constexpr int    kLabelColumnWidth = 190;
		constexpr int    kComboLead        = 12; ///< Room before a combo's text.
		constexpr int    kComboTrail       = 26; ///< Room after it, for the chevron.
		constexpr int    kMenuMarkWidth    = 14;
		constexpr int    kTileGap          = 14;
		constexpr int    kTileNameGap      = 6;
		constexpr int    kTileRowGap       = 12;
		constexpr double kCornerRadius     = 8.0;
		constexpr double kChipRadius       = 6.0;
		constexpr int    kControlHeight    = 28;
		constexpr double kCaptionScale     = 0.85;

		QFont demi_bold(QFont aFont)
		{
			aFont.setWeight(QFont::DemiBold);
			return aFont;
		}

		QFont caption_font(QFont aFont)
		{
			aFont.setPointSizeF(aFont.pointSizeF() * kCaptionScale);
			return aFont;
		}

		class elided_label final : public QLabel
		{
		public:
			elided_label(const QString& aText, QWidget* aParent)
				: QLabel(aText, aParent)
			{
				setTextFormat(Qt::PlainText);
				setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
				setMinimumWidth(60);
			}

		protected:
			void paintEvent(QPaintEvent* /*aEvent*/) override
			{
				QPainter      painter(this);
				const QString shown = fontMetrics().elidedText(text(), Qt::ElideMiddle, width());
				setToolTip(shown == text() ? QString() : text());
				painter.setPen(palette().color(foregroundRole()));
				painter.drawText(rect(), static_cast<int>(alignment().toInt()) | static_cast<int>(Qt::TextSingleLine), shown);
			}
		};

		/// Black on white and white on black leave soft fills with nothing to be soft against, so those themes outline.
		bool needs_outline(const QPalette& aPalette)
		{
			return contrast_ratio(aPalette.color(QPalette::Window), aPalette.color(QPalette::WindowText)) > 19.0;
		}

		/// Ink thin enough to tint whatever is underneath: a page, a card header or the masthead.
		QColor tint(QColor aInk, double aStrength)
		{
			aInk.setAlphaF(static_cast<float>(aStrength));
			return aInk;
		}

		void paint_face(QPainter& aPainter, const QRectF& aRect, const QColor& aFill, const QColor& aBorder, double aBorderWidth = 1.0)
		{
			const double inset = aBorder.alpha() == 0 ? 0.0 : aBorderWidth / 2.0;
			aPainter.setPen(aBorder.alpha() == 0 ? QPen(Qt::NoPen) : QPen(aBorder, aBorderWidth));
			aPainter.setBrush(aFill);
			aPainter.drawRoundedRect(aRect.adjusted(inset, inset, -inset, -inset), kChipRadius, kChipRadius);
		}

		void paint_chevron(QPainter& aPainter, const QPointF& aTip, const QColor& aInk)
		{
			aPainter.setPen(QPen(aInk, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
			aPainter.drawPolyline(QPolygonF({ aTip + QPointF(-4.0, -4.0), aTip, aTip + QPointF(4.0, -4.0) }));
		}

		/// A status ink that stays readable on the row it lands on.
		QColor tone_ink(int aTone, const QColor& aInk, const QColor& aQuiet, const QColor& aGround)
		{
			const auto&  theme = current_theme_colors();
			const QColor ink   = aTone == static_cast<int>(row_tone::good) ? theme.Positive
				: aTone == static_cast<int>(row_tone::bad)                 ? theme.Negative
				: aTone == static_cast<int>(row_tone::quiet)               ? aQuiet
																		   : aInk;
			return contrast_ratio(ink, aGround) >= 4.5 ? ink : aInk;
		}

		constexpr int kDetailInsetX = 12;
		constexpr int kDetailInsetY = 7;
		constexpr int kDetailGap    = 2;

		// Follows the viewport and the row count, so a view never has to remember to toggle its own hint.
		class empty_hint final : public QLabel
		{
		public:
			empty_hint(QAbstractItemView* aView, const QString& aText)
				: QLabel(aText, aView->viewport())
				, View(aView)
			{
				setTextFormat(Qt::PlainText);
				setWordWrap(true);
				setAlignment(Qt::AlignCenter);
				setMargin(kCardGap);
				setAttribute(Qt::WA_TransparentForMouseEvents, true);
				style_muted(this);
				aView->viewport()->installEventFilter(this);
				const auto* model  = aView->model();
				const auto  follow = [this]() { sync(); };
				connect(model, &QAbstractItemModel::modelReset, this, follow);
				connect(model, &QAbstractItemModel::rowsInserted, this, follow);
				connect(model, &QAbstractItemModel::rowsRemoved, this, follow);
				sync();
			}

		protected:
			bool eventFilter(QObject* aWatched, QEvent* aEvent) override
			{
				if (aEvent->type() == QEvent::Resize) {
					sync();
				}
				return QLabel::eventFilter(aWatched, aEvent);
			}

		private:
			void sync()
			{
				setGeometry(View->viewport()->rect());
				setVisible(View->model()->rowCount() == 0);
			}

			QAbstractItemView* View;
		};

	} // namespace

	void pad_text(QLineEdit* aEdit)
	{
		aEdit->setTextMargins(6, 0, 6, 0);
	}

	QLabel* make_empty_hint(QAbstractItemView* aView, const QString& aText)
	{
		return new empty_hint(aView, aText);
	}

	void style_flush(QAbstractItemView* aView)
	{
		aView->setFrameShape(QFrame::NoFrame);
		aView->viewport()->setBackgroundRole(QPalette::Window);
	}

	void style_paper(QAbstractScrollArea* aView)
	{
		// The viewport stays clear so the sheet painted on the view itself shows through, corners included.
		class sheet_painter final : public QObject
		{
		public:
			explicit sheet_painter(QAbstractScrollArea* aArea)
				: QObject(aArea)
				, Area(aArea)
			{
				aArea->installEventFilter(this);
			}

			bool eventFilter(QObject* aWatched, QEvent* aEvent) override
			{
				if (aWatched == Area && aEvent->type() == QEvent::Paint) {
					QPainter painter(Area);
					painter.setRenderHint(QPainter::Antialiasing, true);
					const auto&  pal     = Area->palette();
					const bool   focused = Area->hasFocus();
					const QColor edge    = focused ? pal.color(QPalette::Accent) : blend(pal.color(QPalette::Window), pal.color(QPalette::WindowText), needs_outline(pal) ? 1.0 : 0.1);
					paint_face(painter, Area->rect(), pal.color(QPalette::Base), edge, focused ? 1.5 : 1.0);
				} else if (aEvent->type() == QEvent::FocusIn || aEvent->type() == QEvent::FocusOut) {
					Area->update();
				}
				return QObject::eventFilter(aWatched, aEvent);
			}

		private:
			QAbstractScrollArea* Area;
		};
		aView->setFrameShape(QFrame::NoFrame);
		aView->setAttribute(Qt::WA_MacShowFocusRect, false);
		aView->viewport()->setAutoFillBackground(false);
		new sheet_painter(aView);
	}

	QSize detail_delegate::sizeHint(const QStyleOptionViewItem& aOption, const QModelIndex& aIndex) const
	{
		const int  line   = aOption.fontMetrics.height();
		const bool detail = !aIndex.data(kDetailRole).toString().isEmpty();
		return { 1, (2 * kDetailInsetY) + line + (detail ? kDetailGap + line : 0) };
	}

	QColor paint_row_ground(QPainter* aPainter, const QStyleOptionViewItem& aOption)
	{
		const auto&  palette  = aOption.palette;
		const bool   selected = aOption.state.testFlag(QStyle::State_Selected);
		const bool   hovered  = aOption.state.testFlag(QStyle::State_MouseOver);
		const auto   group    = aOption.state.testFlag(QStyle::State_Enabled) ? QPalette::Active : QPalette::Disabled;
		const auto*  view     = qobject_cast<const QAbstractItemView*>(aOption.widget);
		const QColor page     = palette.color(group, view != nullptr ? view->viewport()->backgroundRole() : QPalette::Window);
		const QColor accent   = palette.color(group, QPalette::Accent);
		const QColor ground   = selected ? palette.color(group, QPalette::Highlight) : hovered ? blend(page, palette.color(group, QPalette::WindowText), 0.05)
																							   : page;
		const QRectF face     = QRectF(aOption.rect).adjusted(0.0, 1.0, 0.0, -1.0);
		aPainter->setRenderHint(QPainter::Antialiasing, true);
		if (selected || hovered) {
			// Tables fill the whole selected cell before asking for the row; put the page back behind the round corners.
			aPainter->fillRect(aOption.rect, page);
			aPainter->setPen(Qt::NoPen);
			aPainter->setBrush(ground);
			aPainter->drawRoundedRect(face, kChipRadius, kChipRadius);
		}
		if (selected) {
			// The wash is pale on purpose; the bar is what marks the row for anyone who cannot see the wash.
			aPainter->setBrush(accent);
			aPainter->drawRoundedRect(QRectF(face.left() + 3.0, face.top() + 8.0, 3.0, face.height() - 16.0), 1.5, 1.5);
		}
		if (aOption.state.testFlag(QStyle::State_HasFocus)) {
			aPainter->setPen(QPen(accent, 1.5));
			aPainter->setBrush(Qt::NoBrush);
			aPainter->drawRoundedRect(face.adjusted(0.75, 0.75, -0.75, -0.75), kChipRadius, kChipRadius);
		}
		return ground;
	}

	void detail_delegate::paint(QPainter* aPainter, const QStyleOptionViewItem& aOption, const QModelIndex& aIndex) const
	{
		const auto&  palette  = aOption.palette;
		const bool   selected = aOption.state.testFlag(QStyle::State_Selected);
		const auto   group    = aOption.state.testFlag(QStyle::State_Enabled) ? QPalette::Active : QPalette::Disabled;
		const QColor ink      = palette.color(group, selected ? QPalette::HighlightedText : QPalette::WindowText);
		aPainter->save();
		aPainter->setClipRect(aOption.rect);
		const QColor ground = paint_row_ground(aPainter, aOption);
		const QColor quiet  = selected ? blend(ground, ink, 0.8) : palette.color(group, QPalette::PlaceholderText);

		const QRect   box    = aOption.rect.adjusted(kDetailInsetX, kDetailInsetY, -kDetailInsetX, -kDetailInsetY);
		const int     line   = aOption.fontMetrics.height();
		const QString detail = aIndex.data(kDetailRole).toString();
		const int     block  = line + (detail.isEmpty() ? 0 : kDetailGap + line);
		const QRect   first(box.left(), box.top() + ((box.height() - block) / 2), box.width(), line);
		const QRect   second = first.translated(0, line + kDetailGap);
		const auto    text   = [&](const QRect& aBox, Qt::Alignment aAlign, const QString& aText, const QColor& aInk) {
			aPainter->setPen(aInk);
			aPainter->drawText(aBox, static_cast<int>(Qt::AlignVCenter | aAlign) | Qt::TextSingleLine, aPainter->fontMetrics().elidedText(aText, Qt::ElideRight, aBox.width()));
		};
		const auto leftOf = [&](const QRect& aLine, int aReserved) {
			return QStyle::visualRect(aOption.direction, aLine, QRect(aLine.left(), aLine.top(), aLine.width() - aReserved, aLine.height()));
		};

		const auto trailing = aIndex.data(kTrailingRole).toString();
		aPainter->setFont(aOption.font);
		const int reserved = trailing.isEmpty() ? 0 : aOption.fontMetrics.horizontalAdvance(trailing) + kDetailInsetX;
		if (!trailing.isEmpty()) {
			text(first, Qt::AlignTrailing, trailing, tone_ink(aIndex.data(kToneRole).toInt(), ink, quiet, ground));
		}
		aPainter->setFont(detail.isEmpty() ? aOption.font : demi_bold(aOption.font));
		text(leftOf(first, reserved), Qt::AlignLeading, aIndex.data().toString(), ink);
		aPainter->setFont(aOption.font);
		if (!detail.isEmpty()) {
			const auto aside = aIndex.data(kAsideRole).toString();
			const int  room  = aside.isEmpty() ? 0 : aOption.fontMetrics.horizontalAdvance(aside) + kDetailInsetX;
			text(leftOf(second, room), Qt::AlignLeading, detail, quiet);
			if (!aside.isEmpty()) {
				text(second, Qt::AlignTrailing, aside, quiet);
			}
		}
		aPainter->restore();
	}

	void style_display(QLabel* aLabel)
	{
		QFont font = aLabel->font();
		font.setPointSizeF(font.pointSizeF() * 1.55);
		font.setWeight(QFont::DemiBold);
		aLabel->setFont(font);
		aLabel->setTextFormat(Qt::PlainText);
	}

	void style_lead(QLineEdit* aField)
	{
		QFont font = aField->font();
		font.setPointSizeF(font.pointSizeF() * 1.15);
		aField->setFont(font);
	}

	void style_page_title(QLabel* aLabel)
	{
		QFont font = aLabel->font();
		font.setPointSizeF(font.pointSizeF() * 1.25);
		font.setWeight(QFont::DemiBold);
		aLabel->setFont(font);
		aLabel->setTextFormat(Qt::PlainText);
	}

	void style_heading(QLabel* aLabel)
	{
		aLabel->setFont(demi_bold(aLabel->font()));
		aLabel->setTextFormat(Qt::PlainText);
	}

	void style_muted(QLabel* aLabel)
	{
		aLabel->setForegroundRole(QPalette::PlaceholderText);
	}

	QFrame* make_hairline(QWidget* aParent)
	{
		auto* line = new QFrame(aParent);
		line->setFrameShape(QFrame::HLine);
		line->setFrameShadow(QFrame::Plain);
		line->setForegroundRole(QPalette::Mid);
		line->setFixedHeight(1);
		return line;
	}

	QLabel* make_elided_label(const QString& aText, QWidget* aParent)
	{
		return new elided_label(aText, aParent);
	}

	// ---- quiet_button ----

	quiet_button::quiet_button(const QString& aText, QWidget* aParent)
		: QPushButton(aText, aParent)
	{
		setAttribute(Qt::WA_Hover, true);
		// macOS lays push buttons out by their native bezel; this face is painted, so use the widget rect.
		setAttribute(Qt::WA_LayoutUsesWidgetRect, true);
	}

	void quiet_button::set_emphasized(bool aEmphasized)
	{
		Emphasized = aEmphasized;
		update();
	}

	QSize quiet_button::sizeHint() const
	{
		const QSize text = fontMetrics().size(Qt::TextShowMnemonic, this->text());
		return { text.width() + 24 + (menu() != nullptr ? kMenuMarkWidth : 0), std::max(text.height() + 10, kControlHeight) };
	}

	QSize quiet_button::minimumSizeHint() const
	{
		return sizeHint();
	}

	void quiet_button::paintEvent(QPaintEvent* /*aEvent*/)
	{
		QPainter painter(this);
		painter.setRenderHint(QPainter::Antialiasing, true);
		const QPalette& pal    = palette();
		const QColor    ground = pal.color(QPalette::Window);
		const QColor    ink    = pal.color(QPalette::WindowText);
		const bool      active = isEnabled();
		const bool      firm   = needs_outline(pal);

		QColor fill   = tint(ink, !active ? 0.035 : isDown() ? 0.2
								 : underMouse()              ? 0.13
															 : 0.075);
		QColor border = firm ? pal.color(QPalette::Mid) : QColor(Qt::transparent);
		QColor text   = pal.color(active ? QPalette::Active : QPalette::Disabled, QPalette::ButtonText);
		if (Emphasized && active) {
			fill   = pal.color(QPalette::Accent);
			border = Qt::transparent;
			text   = contrast_ratio(ground, fill) >= contrast_ratio(ink, fill) ? ground : ink;
			fill   = blend(fill, ink, isDown() ? 0.18 : underMouse() ? 0.08
																	 : 0.0);
		} else if (active && isChecked()) {
			fill = tint(pal.color(QPalette::Accent), 0.22);
		}

		paint_face(painter, rect(), fill, border);
		if (hasFocus()) {
			// Inset from an emphasized face, so the ring still shows when it shares the accent.
			painter.setPen(QPen(Emphasized && active ? text : pal.color(QPalette::Accent),
								1.5));
			painter.setBrush(Qt::NoBrush);
			painter.drawRoundedRect(QRectF(rect()).adjusted(2.0, 2.0, -2.0, -2.0), kChipRadius - 1.5, kChipRadius - 1.5);
		}
		painter.setPen(text);
		if (menu() == nullptr) {
			painter.drawText(rect(), Qt::AlignCenter | Qt::TextShowMnemonic, this->text());
			return;
		}
		// A small chevron says the button opens a list rather than acting at once.
		painter.drawText(rect().adjusted(0, 0, -kMenuMarkWidth, 0), Qt::AlignCenter | Qt::TextShowMnemonic, this->text());
		paint_chevron(painter, QPointF(width() - 15.0, (height() / 2.0) + 2.0), text);
	}

	// ---- quiet_header ----

	quiet_header::quiet_header(QWidget* aParent)
		: QHeaderView(Qt::Horizontal, aParent)
	{
		setHighlightSections(false);
		setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
		viewport()->setBackgroundRole(QPalette::Window);
	}

	void quiet_header::paintSection(QPainter* aPainter, const QRect& aRect, int aLogicalIndex) const
	{
		const auto own   = model()->headerData(aLogicalIndex, orientation(), Qt::TextAlignmentRole);
		const auto align = own.isValid() ? Qt::Alignment(own.toInt()) : defaultAlignment();
		const auto text  = model()->headerData(aLogicalIndex, orientation(), Qt::DisplayRole).toString();
		const auto box   = aRect.adjusted(4, 0, -4, 0);
		aPainter->setPen(palette().color(QPalette::PlaceholderText));
		aPainter->drawText(box, static_cast<int>(align) | Qt::TextSingleLine, aPainter->fontMetrics().elidedText(text, Qt::ElideRight, box.width()));
	}

	QSize quiet_header::sectionSizeFromContents(int aLogicalIndex) const
	{
		// Room for the whole label and a clear gap before the next column, now that no line divides them.
		const auto text = model()->headerData(aLogicalIndex, orientation(), Qt::DisplayRole).toString();
		const auto size = QHeaderView::sectionSizeFromContents(aLogicalIndex);
		return { std::max(size.width(), fontMetrics().horizontalAdvance(text) + 8) + 12, size.height() };
	}

	// ---- quiet_status_bar ----

	quiet_status_bar::quiet_status_bar(QWidget* aParent)
		: QStatusBar(aParent)
	{
		setSizeGripEnabled(false);
		setContentsMargins(0, 0, kPaneMargin, 0);
	}

	void quiet_status_bar::paintEvent(QPaintEvent* /*aEvent*/)
	{
		if (currentMessage().isEmpty()) {
			return;
		}
		// Permanent widgets keep the trailing end; a message uses what they leave.
		int free = width() - kPaneMargin;
		for (const auto* child : findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
			if (child->isVisible()) {
				free = std::min(free, child->x() - kCardGap);
			}
		}
		const QRect box(kPaneMargin, 0, std::max(0, free - kPaneMargin), height());
		QPainter    painter(this);
		painter.setPen(palette().color(QPalette::WindowText));
		painter.drawText(box, static_cast<int>(Qt::AlignVCenter | Qt::AlignLeft) | Qt::TextSingleLine, fontMetrics().elidedText(currentMessage(), Qt::ElideRight, box.width()));
	}

	// ---- quiet_combo ----

	quiet_combo::quiet_combo(QWidget* aParent)
		: QComboBox(aParent)
	{
		setAttribute(Qt::WA_Hover, true);
		setAttribute(Qt::WA_LayoutUsesWidgetRect, true);
	}

	QSize quiet_combo::sizeHint() const
	{
		int width = QComboBox::sizeHint().width();
		if (sizeAdjustPolicy() != AdjustToMinimumContentsLengthWithIcon) {
			// The style leaves room for its own frame, which is narrower than the insets painted here.
			for (int row = 0; row < count(); ++row) {
				width = std::max(width, fontMetrics().horizontalAdvance(itemText(row)) + kComboLead + kComboTrail + 2);
			}
		}
		return { width, std::max(fontMetrics().height() + 10, kControlHeight) };
	}

	QSize quiet_combo::minimumSizeHint() const
	{
		return { QComboBox::minimumSizeHint().width(), sizeHint().height() };
	}

	void quiet_combo::paintEvent(QPaintEvent* /*aEvent*/)
	{
		QPainter painter(this);
		painter.setRenderHint(QPainter::Antialiasing, true);
		const QPalette& pal    = palette();
		const QColor    ink    = pal.color(QPalette::WindowText);
		const bool      active = isEnabled();
		const QColor    text   = pal.color(active ? QPalette::Active : QPalette::Disabled, QPalette::ButtonText);
		paint_face(painter, rect(), tint(ink, !active ? 0.035 : underMouse() ? 0.13
																			 : 0.075),
				   needs_outline(pal) ? pal.color(QPalette::Mid) : QColor(Qt::transparent));
		if (hasFocus()) {
			painter.setPen(QPen(pal.color(QPalette::Accent), 1.5));
			painter.setBrush(Qt::NoBrush);
			painter.drawRoundedRect(QRectF(rect()).adjusted(2.0, 2.0, -2.0, -2.0), kChipRadius - 1.5, kChipRadius - 1.5);
		}
		const QRect words = QStyle::visualRect(layoutDirection(), rect(), rect().adjusted(kComboLead, 0, -kComboTrail, 0));
		painter.setPen(text);
		painter.drawText(words, static_cast<int>(Qt::AlignVCenter | Qt::AlignLeading) | Qt::TextSingleLine, fontMetrics().elidedText(currentText(), Qt::ElideRight, words.width()));
		paint_chevron(painter, QPointF(layoutDirection() == Qt::RightToLeft ? 14.0 : width() - 14.0, (height() / 2.0) + 2.0), text);
	}

	// ---- quiet_field ----

	quiet_field::quiet_field(QWidget* aParent)
		: quiet_field({ }, aParent)
	{
	}

	quiet_field::quiet_field(const QString& aText, QWidget* aParent)
		: QLineEdit(aText, aParent)
	{
		setFrame(false);
		setAttribute(Qt::WA_MacShowFocusRect, false);
		setAttribute(Qt::WA_LayoutUsesWidgetRect, true);
		pad_text(this);
		// The style fills the whole rectangle with Base; clear, it leaves the rounded face painted underneath.
		QPalette clear;
		clear.setColor(QPalette::Base, Qt::transparent);
		setPalette(clear);
	}

	QSize quiet_field::sizeHint() const
	{
		return { QLineEdit::sizeHint().width(), std::max(fontMetrics().height() + 10, kControlHeight) };
	}

	QSize quiet_field::minimumSizeHint() const
	{
		return { QLineEdit::minimumSizeHint().width(), sizeHint().height() };
	}

	void quiet_field::paintEvent(QPaintEvent* aEvent)
	{
		{
			QPainter painter(this);
			painter.setRenderHint(QPainter::Antialiasing, true);
			const QPalette pal = QApplication::palette();
			paint_face(painter, rect(), isEnabled() ? pal.color(QPalette::Base) : pal.color(QPalette::Window), pal.color(hasFocus() ? QPalette::Accent : QPalette::Mid), hasFocus() ? 1.5 : 1.0);
		}
		QLineEdit::paintEvent(aEvent);
	}

	// ---- masthead ----

	masthead::masthead(QWidget* aParent)
		: QWidget(aParent)
	{
		follow_theme();
	}

	void masthead::follow_theme()
	{
		setPalette(derive_palette(masthead_colors(current_theme_colors())));
		// A field is a piece of the page set into the strip, so its text stays in the page's ink.
		for (auto* field : findChildren<QLineEdit*>()) {
			auto page = QApplication::palette();
			page.setColor(QPalette::Base, Qt::transparent);
			field->setPalette(page);
		}
	}

	bool masthead::event(QEvent* aEvent)
	{
		if (aEvent->type() == QEvent::Polish) {
			window()->installEventFilter(this);
			follow_theme();
		}
		return QWidget::event(aEvent);
	}

	bool masthead::eventFilter(QObject* aWatched, QEvent* aEvent)
	{
		// This widget's own palette is explicit, so a theme change reaches the window but stops short of here.
		if (aEvent->type() == QEvent::PaletteChange || aEvent->type() == QEvent::ApplicationPaletteChange) {
			follow_theme();
		}
		return QWidget::eventFilter(aWatched, aEvent);
	}

	void masthead::paintEvent(QPaintEvent* /*aEvent*/)
	{
		QPainter painter(this);
		painter.fillRect(rect(), palette().color(QPalette::Window));
		if (needs_outline(palette())) {
			painter.fillRect(QRect(0, height() - 1, width(), 1), palette().color(QPalette::WindowText));
		}
	}

	// ---- nav_tab_button ----

	QSize nav_tab_button::sizeHint() const
	{
		// Measured in the checked weight so choosing a tab never shifts its neighbours.
		const QSize text = QFontMetrics(demi_bold(font())).size(Qt::TextShowMnemonic, this->text());
		return { text.width() + 28, text.height() + 26 };
	}

	QSize nav_tab_button::minimumSizeHint() const
	{
		return sizeHint();
	}

	void nav_tab_button::paintEvent(QPaintEvent* /*aEvent*/)
	{
		QPainter painter(this);
		painter.setRenderHint(QPainter::Antialiasing, true);
		const QPalette& pal     = palette();
		const QColor    ground  = pal.color(backgroundRole());
		const QColor    ink     = pal.color(QPalette::WindowText);
		const bool      checked = isChecked();
		const QRectF    face    = QRectF(rect()).adjusted(2.0, 5.0, -2.0, -5.0);

		if (isDown()) {
			painter.setPen(Qt::NoPen);
			painter.setBrush(blend(ground, ink, 0.12));
			painter.drawRoundedRect(face, kChipRadius, kChipRadius);
		} else if (underMouse() && !checked) {
			painter.setPen(Qt::NoPen);
			painter.setBrush(blend(ground, ink, 0.06));
			painter.drawRoundedRect(face, kChipRadius, kChipRadius);
		}

		const QFont textFont = checked ? demi_bold(font()) : font();
		painter.setFont(textFont);
		painter.setPen(checked || underMouse() ? ink : pal.color(QPalette::PlaceholderText));
		painter.drawText(rect(), Qt::AlignCenter | Qt::TextShowMnemonic, this->text());

		if (checked) {
			const int    textWidth = QFontMetrics(textFont).size(Qt::TextShowMnemonic, this->text()).width();
			const QRectF marker((static_cast<double>(width()) - static_cast<double>(textWidth)) / 2.0, static_cast<double>(height()) - 3.0, static_cast<double>(textWidth), 3.0);
			painter.setPen(Qt::NoPen);
			painter.setBrush(pal.color(QPalette::Accent));
			painter.drawRoundedRect(marker, 1.5, 1.5);
		}
		if (hasFocus()) {
			painter.setPen(QPen(pal.color(QPalette::Accent), 1.5));
			painter.setBrush(Qt::NoBrush);
			painter.drawRoundedRect(face.adjusted(1.0, 1.0, -1.0, -1.0), kChipRadius, kChipRadius);
		}
	}

	// ---- info_glyph ----

	info_glyph::info_glyph(const QString& aSubject, const QString& aExplanation, QWidget* aParent)
		: QWidget(aParent)
	{
		setFocusPolicy(Qt::TabFocus);
		setToolTip(aExplanation);
		setAccessibleName(tr("About %1").arg(aSubject));
		setAccessibleDescription(aExplanation);
		setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
	}

	QSize info_glyph::sizeHint() const
	{
		return { 18, 18 };
	}

	void info_glyph::paintEvent(QPaintEvent* /*aEvent*/)
	{
		QPainter painter(this);
		painter.setRenderHint(QPainter::Antialiasing, true);
		const QColor ink = palette().color(hasFocus() ? QPalette::Accent : QPalette::PlaceholderText);
		const QRectF circle(2.5, 2.5, 13.0, 13.0);
		painter.setPen(QPen(ink, 1.2));
		painter.setBrush(Qt::NoBrush);
		painter.drawEllipse(circle);
		QFont glyph = font();
		glyph.setPixelSize(10);
		glyph.setWeight(QFont::DemiBold);
		painter.setFont(glyph);
		painter.drawText(circle, Qt::AlignCenter, QStringLiteral("i"));
	}

	void info_glyph::focusInEvent(QFocusEvent* aEvent)
	{
		QWidget::focusInEvent(aEvent);
		update();
		// Qt hides tooltips on a focus change, so show this one on the next event-loop turn.
		QTimer::singleShot(0, this, [this]() {
			if (hasFocus()) {
				QToolTip::showText(mapToGlobal(QPoint(width() + 4, 0)), toolTip(), this);
			}
		});
	}

	// ---- settings_card ----

	settings_card::settings_card(const QString& aObjectName, const QString& aTitle, QWidget* aParent)
		: QFrame(aParent)
		, Title(aTitle)
	{
		setObjectName(aObjectName);
		setFrameShape(QFrame::NoFrame);
		auto* outer = new QVBoxLayout(this);
		outer->setContentsMargins(1, 1, 1, 1);
		outer->setSpacing(0);

		Header       = new QWidget(this);
		HeaderLayout = new QHBoxLayout(Header);
		HeaderLayout->setContentsMargins(kCardInset, kRowInset, kCardInset, kRowInset);
		HeaderLayout->setSpacing(6);
		auto* title = new QLabel(aTitle, Header);
		style_heading(title);
		HeaderLayout->addWidget(title);
		HeaderLayout->addStretch(1);
		Header->setMinimumHeight(kRowHeight + 8);
		outer->addWidget(Header);
		outer->addWidget(make_hairline(this));

		auto* body = new QWidget(this);
		Body       = new QVBoxLayout(body);
		Body->setContentsMargins(kCardInset, 5, kCardInset, 5);
		Body->setSpacing(0);
		outer->addWidget(body);
	}

	void settings_card::add_header_button(QPushButton* aButton)
	{
		aButton->setParent(Header);
		HeaderLayout->addWidget(aButton);
	}

	void settings_card::add_separator_if_needed()
	{
		if (RowCount > 0) {
			Body->addWidget(make_hairline(this));
		}
		++RowCount;
	}

	QLabel* settings_card::add_row(const QString& aLabel, QWidget* aControl, const QString& aInfo)
	{
		add_separator_if_needed();
		auto* row    = new QWidget(this);
		auto* layout = new QHBoxLayout(row);
		layout->setContentsMargins(0, 4, 0, 4);
		layout->setSpacing(4);
		row->setMinimumHeight(kRowHeight);

		auto* label = new QLabel(aLabel, row);
		label->setBuddy(aControl);
		layout->addWidget(label);
		QString plain = aLabel;
		plain.remove(QLatin1Char('&'));
		if (!aInfo.isEmpty()) {
			layout->addWidget(new info_glyph(plain, aInfo, row));
			if (aControl->accessibleDescription().isEmpty()) {
				aControl->setAccessibleDescription(aInfo);
			}
		}
		aControl->setParent(row);
		const bool grows = (aControl->sizePolicy().horizontalPolicy() & QSizePolicy::ExpandFlag) != 0;
		if (grows) {
			// A shared label column keeps the fields of one card on a common left edge.
			const int used = label->sizeHint().width() + (aInfo.isEmpty() ? 0 : 22);
			layout->addSpacing(std::max(12, kLabelColumnWidth - used));
			layout->addWidget(aControl, 1);
		} else {
			layout->addStretch(1);
			layout->addWidget(aControl);
		}
		Body->addWidget(row);
		Rows.push_back({ plain, aControl });
		return label;
	}

	QLabel* settings_card::add_value_row(const QString& aLabel, const QString& aValue, QWidget* aTrailing, const QString& aInfo)
	{
		add_separator_if_needed();
		auto* row    = new QWidget(this);
		auto* layout = new QHBoxLayout(row);
		layout->setContentsMargins(0, 4, 0, 4);
		layout->setSpacing(12);
		row->setMinimumHeight(kRowHeight);

		auto* label = new QLabel(aLabel, row);
		layout->addWidget(label);
		if (!aInfo.isEmpty()) {
			layout->addWidget(new info_glyph(aLabel, aInfo, row));
		}
		auto* value = make_elided_label(aValue, row);
		style_muted(value);
		layout->addWidget(value, 1);
		if (aTrailing != nullptr) {
			aTrailing->setParent(row);
			layout->addWidget(aTrailing);
		}
		Body->addWidget(row);
		Rows.push_back({ aLabel, aTrailing != nullptr ? aTrailing : value });
		return value;
	}

	void settings_card::add_wide(QWidget* aWidget)
	{
		add_separator_if_needed();
		aWidget->setParent(this);
		auto* holder = new QWidget(this);
		auto* layout = new QVBoxLayout(holder);
		layout->setContentsMargins(0, 10, 0, 8);
		layout->addWidget(aWidget);
		Body->addWidget(holder);
	}

	void settings_card::paintEvent(QPaintEvent* /*aEvent*/)
	{
		QPainter painter(this);
		painter.setRenderHint(QPainter::Antialiasing, true);
		const QRectF outline = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
		QPainterPath shape;
		shape.addRoundedRect(outline, kCornerRadius, kCornerRadius);
		painter.save();
		painter.setClipPath(shape);
		painter.fillRect(QRect(0, 0, width(), Header->geometry().bottom() + 1), palette().color(QPalette::Light));
		painter.restore();
		painter.setPen(QPen(palette().color(QPalette::Mid), 1.0));
		painter.setBrush(Qt::NoBrush);
		painter.drawPath(shape);
	}

	// ---- tile_strip ----

	tile_strip::tile_strip(const QString& aAccessibleName, QSize aTileSize, QWidget* aParent)
		: QWidget(aParent)
		, TileSize(aTileSize)
	{
		setAccessibleName(aAccessibleName);
		setFocusPolicy(Qt::StrongFocus);
		QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Preferred);
		policy.setHeightForWidth(true);
		setSizePolicy(policy);
	}

	void tile_strip::set_tiles(std::vector<strip_tile> aTiles)
	{
		const QString keep = selected();
		Tiles              = std::move(aTiles);
		Selected           = -1;
		set_selected(keep);
		Focused = std::clamp(Focused, 0, std::max(0, static_cast<int>(Tiles.size()) - 1));
		updateGeometry();
		update();
	}

	void tile_strip::set_selected(const QString& aId)
	{
		const auto found = std::ranges::find(Tiles, aId, &strip_tile::Id);
		Selected         = found != Tiles.end() ? static_cast<int>(found - Tiles.begin()) : -1;
		if (Selected >= 0) {
			Focused = Selected;
			setAccessibleDescription(tr("Selected: %1").arg(Tiles[static_cast<std::size_t>(Selected)].Name));
		}
		update();
	}

	QString tile_strip::selected() const
	{
		return Selected >= 0 && Selected < static_cast<int>(Tiles.size()) ? Tiles[static_cast<std::size_t>(Selected)].Id : QString();
	}

	void tile_strip::set_on_chosen(std::function<void(const QString&)> aCallback)
	{
		OnChosen = std::move(aCallback);
	}

	int tile_strip::columns_for(int aWidth) const
	{
		const int fit = (aWidth + kTileGap) / (TileSize.width() + kTileGap);
		return std::clamp(fit, 1, std::max(1, static_cast<int>(Tiles.size())));
	}

	QRect tile_strip::tile_rect(int aIndex, int aWidth) const
	{
		const int columns    = columns_for(aWidth);
		const int nameHeight = QFontMetrics(demi_bold(font())).height();
		const int capHeight  = QFontMetrics(caption_font(font())).height();
		const int cellHeight = TileSize.height() + kTileNameGap + nameHeight + capHeight + kTileRowGap;
		return { (aIndex % columns) * (TileSize.width() + kTileGap) + 2, (aIndex / columns) * cellHeight + 2, TileSize.width(), TileSize.height() };
	}

	int tile_strip::heightForWidth(int aWidth) const
	{
		if (Tiles.empty()) {
			return 0;
		}
		const int columns    = columns_for(aWidth);
		const int rows       = (static_cast<int>(Tiles.size()) + columns - 1) / columns;
		const int nameHeight = QFontMetrics(demi_bold(font())).height();
		const int capHeight  = QFontMetrics(caption_font(font())).height();
		const int cellHeight = TileSize.height() + kTileNameGap + nameHeight + capHeight + kTileRowGap;
		return (rows * cellHeight) - kTileRowGap + 6;
	}

	QSize tile_strip::sizeHint() const
	{
		const int count = std::clamp(static_cast<int>(Tiles.size()), 1, 3);
		const int width = (count * TileSize.width()) + ((count - 1) * kTileGap) + 4;
		return { width, heightForWidth(width) };
	}

	QSize tile_strip::minimumSizeHint() const
	{
		return { TileSize.width() + 4, heightForWidth(TileSize.width() + 4) };
	}

	void tile_strip::paintEvent(QPaintEvent* /*aEvent*/)
	{
		QPainter painter(this);
		painter.setRenderHint(QPainter::Antialiasing, true);
		const QPalette& pal         = palette();
		const QFont     nameFont    = font();
		const QFont     captionFont = caption_font(font());
		const int       nameHeight  = QFontMetrics(demi_bold(font())).height();

		for (int index = 0; index < static_cast<int>(Tiles.size()); ++index) {
			const auto&  tile     = Tiles[static_cast<std::size_t>(index)];
			const QRect  frame    = tile_rect(index, width());
			const bool   selected = index == Selected;
			const QRectF outline  = QRectF(frame).adjusted(0.5, 0.5, -0.5, -0.5);

			QPainterPath shape;
			shape.addRoundedRect(outline, kCornerRadius, kCornerRadius);
			painter.save();
			painter.setClipPath(shape);
			if (tile.Paint) {
				tile.Paint(painter, frame);
			}
			painter.restore();

			painter.setBrush(Qt::NoBrush);
			painter.setPen(selected ? QPen(pal.color(QPalette::Accent), 2.0) : QPen(pal.color(QPalette::Mid), 1.0));
			painter.drawPath(shape);
			if (hasFocus() && index == Focused) {
				QPen ring(pal.color(QPalette::Accent), 1.0, Qt::DotLine);
				painter.setPen(ring);
				painter.drawRoundedRect(outline.adjusted(-2.0, -2.0, 2.0, 2.0), kCornerRadius + 2.0, kCornerRadius + 2.0);
			}

			const QRect nameRect(frame.left(), frame.bottom() + 1 + kTileNameGap, frame.width(), nameHeight);
			painter.setFont(selected ? demi_bold(nameFont) : nameFont);
			painter.setPen(pal.color(selected ? QPalette::Accent : QPalette::WindowText));
			painter.drawText(nameRect, Qt::AlignLeft | Qt::AlignVCenter, painter.fontMetrics().elidedText(tile.Name, Qt::ElideRight, nameRect.width()));

			const QRect captionRect(frame.left(), nameRect.bottom() + 1, frame.width(), QFontMetrics(captionFont).height());
			painter.setFont(captionFont);
			painter.setPen(pal.color(QPalette::PlaceholderText));
			painter.drawText(captionRect, Qt::AlignLeft | Qt::AlignVCenter, painter.fontMetrics().elidedText(tile.Caption, Qt::ElideRight, captionRect.width()));
		}
	}

	void tile_strip::choose(int aIndex)
	{
		if (aIndex < 0 || aIndex >= static_cast<int>(Tiles.size())) {
			return;
		}
		Focused = aIndex;
		if (aIndex == Selected) {
			update();
			return;
		}
		const QString id = Tiles[static_cast<std::size_t>(aIndex)].Id;
		set_selected(id);
		if (OnChosen) {
			OnChosen(id);
		}
	}

	void tile_strip::mousePressEvent(QMouseEvent* aEvent)
	{
		if (aEvent->button() != Qt::LeftButton) {
			QWidget::mousePressEvent(aEvent);
			return;
		}
		for (int index = 0; index < static_cast<int>(Tiles.size()); ++index) {
			// The name and caption under a tile belong to its hit area.
			const QRect frame = tile_rect(index, width());
			const QRect cell  = frame.adjusted(0, 0, 0, heightForWidth(width()) > 0 ? kTileNameGap + (2 * fontMetrics().height()) : 0);
			if (cell.contains(aEvent->position().toPoint())) {
				setFocus(Qt::MouseFocusReason);
				choose(index);
				return;
			}
		}
	}

	void tile_strip::keyPressEvent(QKeyEvent* aEvent)
	{
		const int count = static_cast<int>(Tiles.size());
		if (count == 0) {
			QWidget::keyPressEvent(aEvent);
			return;
		}
		switch (aEvent->key()) {
		case Qt::Key_Left:
		case Qt::Key_Up:
			Focused = (Focused + count - 1) % count;
			update();
			return;
		case Qt::Key_Right:
		case Qt::Key_Down:
			Focused = (Focused + 1) % count;
			update();
			return;
		case Qt::Key_Return:
		case Qt::Key_Enter:
		case Qt::Key_Space:
			choose(Focused);
			return;
		default:
			QWidget::keyPressEvent(aEvent);
		}
	}

} // namespace fim::qt
