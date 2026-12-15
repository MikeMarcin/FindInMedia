#ifndef FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_APPEARANCE_HPP
#define FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_APPEARANCE_HPP

#include <QColor>
#include <QPalette>
#include <QString>
#include <array>
#include <cstdint>
#include <string_view>

namespace fim::qt {

	/// \brief The theme a person chooses; the two system modes follow the desktop's light or dark appearance.
	enum class theme_mode : std::uint8_t {
		system,
		light,
		dark,
		high_contrast_system,
		high_contrast_light,
		high_contrast_dark,
	};

	/// \brief The concrete palette a theme mode resolves to.
	enum class theme_variant : std::uint8_t {
		light,
		dark,
		high_contrast_light,
		high_contrast_dark,
	};

	/// \brief Every theme mode in the order the theme picker and the View menu present them.
	inline constexpr std::array<theme_mode, 6> all_theme_modes = {
		theme_mode::system,
		theme_mode::light,
		theme_mode::dark,
		theme_mode::high_contrast_system,
		theme_mode::high_contrast_light,
		theme_mode::high_contrast_dark,
	};

	/// \brief Semantic colours of one theme variant; the QPalette and all custom painting derive from these.
	struct theme_colors
	{
		QColor Surface; ///< Window chrome behind panes and cards.
		QColor Text; ///< Text on the surface.
		QColor Base; ///< Lists, tables and text fields.
		QColor BaseText; ///< Text on the base.
		QColor AlternateBase; ///< Alternate rows and quiet insets on the base.
		QColor Selection; ///< Selected rows and the selected-tile border.
		QColor Accent; ///< Links, the current mode marker and primary emphasis.
		QColor Positive; ///< A good move or a successful check.
		QColor Caution; ///< Something that needs attention before acting.
		QColor Negative; ///< A mistake or a failed check.
		QColor Masthead; ///< The ink strip that holds the search field.
		QColor MastheadText; ///< Text on the masthead.
		QColor Trim; ///< Highlighter yellow on ink: the search button and the marks on a recording's timeline.
		QColor Marker; ///< The highlighter's wash behind words that match, always under ordinary text.
	};

	/// \brief The theme as it reads on the masthead: ink as the surface, highlighter yellow as the accent.
	[[nodiscard]] theme_colors masthead_colors(const theme_colors& aColors);

	/// \brief Stable settings id of a theme mode, e.g. "high_contrast_dark".
	[[nodiscard]] std::string_view theme_mode_id(theme_mode aMode);

	/// \brief Theme mode for a settings id; unknown ids resolve to theme_mode::system.
	[[nodiscard]] theme_mode theme_mode_from_id(std::string_view aId);

	/// \brief Display name of a theme mode, e.g. "High contrast dark".
	[[nodiscard]] QString theme_mode_name(theme_mode aMode);

	/// \brief True when the mode follows the desktop's light or dark appearance.
	[[nodiscard]] bool follows_system(theme_mode aMode);

	/// \brief Resolve a mode against the desktop appearance.
	[[nodiscard]] theme_variant resolve_theme_variant(theme_mode aMode, bool aSystemIsDark);

	/// \brief Built-in colours of a variant.
	[[nodiscard]] const theme_colors& builtin_theme_colors(theme_variant aVariant);

	/// \brief Total QPalette for a variant: every role and group is set, so no stale system colour shows through.
	[[nodiscard]] QPalette derive_palette(const theme_colors& aColors);

	/// \brief WCAG contrast ratio between two opaque colours, 1.0 to 21.0.
	[[nodiscard]] double contrast_ratio(const QColor& aFirst, const QColor& aSecond);

	/// \brief Straight sRGB blend from aGround towards aInk; aAmount 0.0 returns aGround.
	[[nodiscard]] QColor blend(const QColor& aGround, const QColor& aInk, double aAmount);

	/// \brief True when the desktop currently asks for a dark appearance.
	[[nodiscard]] bool system_is_dark();

	/// \brief Apply a theme to the whole application, popups and dialogs included, and keep following the desktop for system modes.
	void apply_theme(theme_mode aMode);

	/// \brief The theme mode last applied; theme_mode::system before any call.
	[[nodiscard]] theme_mode current_theme_mode();

	/// \brief Colours of the variant currently in effect.
	[[nodiscard]] const theme_colors& current_theme_colors();

} // namespace fim::qt

#endif // FIM_SRC_ADAPTERS_QT_INCLUDE_FIM_APPEARANCE_HPP
