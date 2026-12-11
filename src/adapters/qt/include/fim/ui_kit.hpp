#ifndef FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_UI_KIT_HPP
#define FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_UI_KIT_HPP

#include <QFrame>
#include <QPushButton>
#include <QString>
#include <QToolButton>
#include <QWidget>
#include <functional>
#include <vector>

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
	inline constexpr int kPaneMargin = 16;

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

	/// \brief Flat button with no bezel at rest and a soft face on hover and press, painted from palette roles.
	class quiet_button final : public QPushButton
	{
	public:
		/// \brief Construct a quiet button with a visible label.
		explicit quiet_button(const QString& aText, QWidget* aParent = nullptr);

		/// \brief Draw the button in the accent colour, for the one primary action of a row.
		void set_emphasized(bool aEmphasized);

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
