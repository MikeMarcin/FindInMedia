#include "fim/ui_kit.hpp"
#include "fim/appearance.hpp"

#include <QFocusEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace fim::qt {

	namespace {

		constexpr int    kLabelColumnWidth = 190;
		constexpr int    kTileGap          = 14;
		constexpr int    kTileNameGap      = 6;
		constexpr int    kTileRowGap       = 12;
		constexpr double kCornerRadius     = 6.0;
		constexpr double kChipRadius       = 4.0;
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

	} // namespace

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
		return { text.width() + 24, std::max(text.height() + 10, 26) };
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
		const QRectF    face   = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
		const bool      active = isEnabled();

		QColor fill   = Qt::transparent;
		QColor border = pal.color(QPalette::Mid);
		QColor text   = pal.color(active ? QPalette::Active : QPalette::Disabled, QPalette::ButtonText);
		if (Emphasized && active) {
			fill   = pal.color(QPalette::Accent);
			border = fill;
			text   = contrast_ratio(ground, fill) >= contrast_ratio(ink, fill) ? ground : ink;
			if (isDown()) {
				fill = blend(fill, ink, 0.18);
			} else if (underMouse()) {
				fill = blend(fill, ink, 0.08);
			}
		} else if (active && isDown()) {
			fill = blend(ground, ink, 0.14);
		} else if (active && (underMouse() || isChecked())) {
			fill = blend(ground, ink, 0.07);
		}

		painter.setPen(QPen(border, 1.0));
		painter.setBrush(fill);
		painter.drawRoundedRect(face, kChipRadius, kChipRadius);
		if (hasFocus()) {
			painter.setPen(QPen(pal.color(QPalette::Accent), 1.5));
			painter.setBrush(Qt::NoBrush);
			painter.drawRoundedRect(face.adjusted(1.5, 1.5, -1.5, -1.5), kChipRadius - 1.0, kChipRadius - 1.0);
		}
		painter.setPen(text);
		painter.drawText(rect(), Qt::AlignCenter | Qt::TextShowMnemonic, this->text());
	}

	// ---- nav_tab_button ----

	QSize nav_tab_button::sizeHint() const
	{
		// Measured in the checked weight so choosing a tab never shifts its neighbours.
		const QSize text = QFontMetrics(demi_bold(font())).size(Qt::TextShowMnemonic, this->text());
		return { text.width() + 28, text.height() + 20 };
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
