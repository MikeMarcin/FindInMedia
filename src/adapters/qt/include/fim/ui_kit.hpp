#ifndef FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_UI_KIT_HPP
#define FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_UI_KIT_HPP

#include <QComboBox>
#include <QFrame>
#include <QHeaderView>
#include <QLineEdit>
#include <QPushButton>
#include <QStatusBar>
#include <QString>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QWidget>
#include <functional>
#include <vector>

class QAbstractItemView;
class QAbstractScrollArea;
class QHBoxLayout;
class QLabel;
class QPainter;
class QVBoxLayout;

namespace fim::qt {

	/// \brief Spacing shared by settings pages and workspace panes.
	inline constexpr int kCardInset  = 16;
	inline constexpr int kRowInset   = 10;
	inline constexpr int kCardGap    = 12;
	inline constexpr int kRowHeight  = 32;
	inline constexpr int kPaneMargin = 20;
	inline constexpr int kPaneGap    = 10; ///< Room either side of a splitter handle.

	/// \brief Give a label the one large line a page gets: what is being shown. 1.55x the interface font, demi-bold.
	void style_display(QLabel* aLabel);

	/// \brief Size the one field a window is about up from the interface font, 1.15x.
	void style_lead(QLineEdit* aField);

	/// \brief Give a label the page-title treatment: 1.25x the interface font, demi-bold.
	void style_page_title(QLabel* aLabel);

	/// \brief Give a label the section-heading treatment: interface font, demi-bold.
	void style_heading(QLabel* aLabel);

	/// \brief Draw a label in the theme's muted ink, for status lines and secondary text.
	void style_muted(QLabel* aLabel);

	/// \brief One-pixel horizontal rule in the theme's hairline colour.
	[[nodiscard]] QFrame* make_hairline(QWidget* aParent);

	/// \brief Label that elides in the middle when narrow and keeps the full text in its tooltip.
	[[nodiscard]] QLabel* make_elided_label(const QString& aText, QWidget* aParent);

	/// \brief Inset a line edit's text from its frame so it does not touch the left edge.
	void pad_text(QLineEdit* aEdit);

	/// \brief Muted, centred hint shown inside a list or table while it has no rows. Returns the label so its text can follow the state.
	[[nodiscard]] QLabel* make_empty_hint(QAbstractItemView* aView, const QString& aText);

	/// \brief Item data read by detail_delegate beside Qt::DisplayRole.
	enum detail_role : int {
		kDetailRole   = Qt::UserRole + 40, ///< Muted second line.
		kTrailingRole = Qt::UserRole + 41, ///< Short state drawn at the trailing edge of the first line.
		kToneRole     = Qt::UserRole + 42, ///< row_tone of the trailing state, as int.
		kAsideRole    = Qt::UserRole + 43, ///< Muted text at the trailing edge of the second line.
	};

	/// \brief How a row's trailing state should read. The words always say it too.
	enum class row_tone : int {
		plain,
		good,
		bad,
		quiet,
	};

	/// \brief Paint the ground of a list row: a rounded wash with a bar when selected, a faint one under the pointer, a ring with focus.
	/// Returns the colour the row's text lands on.
	QColor paint_row_ground(QPainter* aPainter, const QStyleOptionViewItem& aOption);

	/// \brief Take the frame off a list or table so its rows sit on the page itself.
	void style_flush(QAbstractItemView* aView);

	/// \brief Give a reading or writing area rounded corners and a quiet edge, like a sheet of paper.
	/// Call it after the view's own palette and frame are set. The edge takes the accent while the view has focus.
	void style_paper(QAbstractScrollArea* aView);

	/// \brief Two-line row: a label with an optional trailing state, and a muted detail line. Long text elides.
	class detail_delegate final : public QStyledItemDelegate
	{
	public:
		using QStyledItemDelegate::QStyledItemDelegate;

		[[nodiscard]] QSize sizeHint(const QStyleOptionViewItem& aOption, const QModelIndex& aIndex) const override;
		void                paint(QPainter* aPainter, const QStyleOptionViewItem& aOption, const QModelIndex& aIndex) const override;
	};

	/// \brief The strip across the top of the window. Its children take the masthead palette and follow theme changes.
	class masthead final : public QWidget
	{
	public:
		explicit masthead(QWidget* aParent = nullptr);

	protected:
		bool event(QEvent* aEvent) override;
		bool eventFilter(QObject* aWatched, QEvent* aEvent) override;
		void paintEvent(QPaintEvent* aEvent) override;

	private:
		void follow_theme();
	};

	/// \brief Column titles as muted text alone, without the native bevels and separators.
	class quiet_header final : public QHeaderView
	{
	public:
		explicit quiet_header(QWidget* aParent = nullptr);

	protected:
		void  paintSection(QPainter* aPainter, const QRect& aRect, int aLogicalIndex) const override;
		QSize sectionSizeFromContents(int aLogicalIndex) const override;
	};

	/// \brief Status bar without the native panel line. Messages start at the page margin.
	class quiet_status_bar final : public QStatusBar
	{
	public:
		explicit quiet_status_bar(QWidget* aParent = nullptr);

	protected:
		void paintEvent(QPaintEvent* aEvent) override;
	};

	/// \brief Drop-down menu with the same face as quiet_button. For fixed choices only, not editable ones.
	class quiet_combo final : public QComboBox
	{
	public:
		explicit quiet_combo(QWidget* aParent = nullptr);

		[[nodiscard]] QSize sizeHint() const override;
		[[nodiscard]] QSize minimumSizeHint() const override;

	protected:
		void paintEvent(QPaintEvent* aEvent) override;
	};

	/// \brief One-line text field with the kit's rounded outline, which turns to the accent while it has focus.
	class quiet_field final : public QLineEdit
	{
	public:
		explicit quiet_field(QWidget* aParent = nullptr);
		explicit quiet_field(const QString& aText, QWidget* aParent = nullptr);

		[[nodiscard]] QSize sizeHint() const override;
		[[nodiscard]] QSize minimumSizeHint() const override;

	protected:
		void paintEvent(QPaintEvent* aEvent) override;
	};

	/// \brief Button with a soft face and no bezel, painted from palette roles. High-contrast themes give it an outline.
	class quiet_button : public QPushButton
	{
	public:
		/// \brief Construct a quiet button with a visible label.
		explicit quiet_button(const QString& aText, QWidget* aParent = nullptr);

		/// \brief Draw the button in the accent colour, for the one primary action of a row.
		void                set_emphasized(bool aEmphasized);
		[[nodiscard]] QSize sizeHint() const override;
		[[nodiscard]] QSize minimumSizeHint() const override;

	protected:
		void paintEvent(QPaintEvent* aEvent) override;

	private:
		bool Emphasized = false;
	};

	/// \brief Flat navigation tab bound to a checkable QAction; the checked tab carries an accent underline.
	class nav_tab_button final : public QToolButton
	{
	public:
		using QToolButton::QToolButton;

		[[nodiscard]] QSize sizeHint() const override;
		[[nodiscard]] QSize minimumSizeHint() const override;

	protected:
		void paintEvent(QPaintEvent* aEvent) override;
	};

	/// \brief Small "i" mark whose explanation shows on hover and on keyboard focus.
	class info_glyph final : public QWidget
	{
	public:
		/// \brief Construct a glyph explaining aSubject with aExplanation.
		info_glyph(const QString& aSubject, const QString& aExplanation, QWidget* aParent = nullptr);

		[[nodiscard]] QSize sizeHint() const override;

	protected:
		void paintEvent(QPaintEvent* aEvent) override;
		void focusInEvent(QFocusEvent* aEvent) override;
	};

	/// \brief Titled group of one-line settings rows: header strip, hairline, then label-left / control-right rows.
	class settings_card final : public QFrame
	{
	public:
		/// \brief Construct a card titled aTitle; aObjectName must end in "Card".
		settings_card(const QString& aObjectName, const QString& aTitle, QWidget* aParent = nullptr);

		/// \brief Add a right-aligned flat action to the header strip.
		void add_header_button(QPushButton* aButton);

		/// \brief Add a row: label, optional info glyph, then the control on the right. Returns the row label.
		QLabel* add_row(const QString& aLabel, QWidget* aControl, const QString& aInfo = { });

		/// \brief Add a row whose value is muted text beside the label, with an optional trailing action and info glyph.
		QLabel* add_value_row(const QString& aLabel, const QString& aValue, QWidget* aTrailing = nullptr, const QString& aInfo = { });

		/// \brief Add a widget spanning the card's full width, such as a tile strip.
		void add_wide(QWidget* aWidget);

		/// \brief The card's title, for search indexing.
		[[nodiscard]] const QString& title() const { return Title; }

		/// \brief One labelled row and the widget a search result should focus.
		struct row_entry
		{
			QString  Label;
			QWidget* Target = nullptr;
		};

		/// \brief Every labelled row added so far, in order.
		[[nodiscard]] const std::vector<row_entry>& rows() const { return Rows; }

	protected:
		void paintEvent(QPaintEvent* aEvent) override;

	private:
		void add_separator_if_needed();

		QString                Title;
		QWidget*               Header       = nullptr;
		QHBoxLayout*           HeaderLayout = nullptr;
		QVBoxLayout*           Body         = nullptr;
		std::vector<row_entry> Rows;
		int                    RowCount = 0;
	};

	/// \brief One painted, selectable tile of a tile_strip.
	struct strip_tile
	{
		QString                                      Id;
		QString                                      Name;
		QString                                      Caption;
		std::function<void(QPainter&, const QRect&)> Paint;
	};

	/// \brief Row of painted preview tiles that act as one radio control: click or Left/Right then Return to choose.
	class tile_strip final : public QWidget
	{
	public:
		/// \brief Construct a strip whose tiles preview at aTileSize.
		tile_strip(const QString& aAccessibleName, QSize aTileSize, QWidget* aParent = nullptr);

		/// \brief Replace the tiles; keeps the selection when its id survives.
		void set_tiles(std::vector<strip_tile> aTiles);

		/// \brief Mark the tile with aId as chosen without invoking the callback.
		void set_selected(const QString& aId);

		/// \brief Id of the chosen tile, empty when none.
		[[nodiscard]] QString selected() const;

		/// \brief Register the callback invoked when a person chooses a tile.
		void set_on_chosen(std::function<void(const QString&)> aCallback);

		[[nodiscard]] QSize sizeHint() const override;
		[[nodiscard]] QSize minimumSizeHint() const override;
		[[nodiscard]] bool  hasHeightForWidth() const override { return true; }
		[[nodiscard]] int   heightForWidth(int aWidth) const override;

	protected:
		void paintEvent(QPaintEvent* aEvent) override;
		void mousePressEvent(QMouseEvent* aEvent) override;
		void keyPressEvent(QKeyEvent* aEvent) override;

	private:
		[[nodiscard]] int   columns_for(int aWidth) const;
		[[nodiscard]] QRect tile_rect(int aIndex, int aWidth) const;
		void                choose(int aIndex);

		std::vector<strip_tile>             Tiles;
		QSize                               TileSize;
		int                                 Selected = -1;
		int                                 Focused  = 0;
		std::function<void(const QString&)> OnChosen;
	};

} // namespace fim::qt

#endif // FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_UI_KIT_HPP
