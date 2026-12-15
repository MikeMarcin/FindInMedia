#include "fim/appearance.hpp"

#include <QApplication>
#include <QGuiApplication>
#include <QStyleHints>

#include <algorithm>
#include <cmath>

namespace fim::qt {

	namespace {

		constexpr double kTextContrastFloor = 4.5;

		struct mode_entry
		{
			theme_mode       Mode;
			std::string_view Id;
			const char*      Name;
		};

		constexpr std::array<mode_entry, 6> kModes = { {
			{ theme_mode::system, "system", "System" },
			{ theme_mode::light, "light", "Light" },
			{ theme_mode::dark, "dark", "Dark" },
			{ theme_mode::high_contrast_system, "high_contrast_system", "High contrast system" },
			{ theme_mode::high_contrast_light, "high_contrast_light", "High contrast light" },
			{ theme_mode::high_contrast_dark, "high_contrast_dark", "High contrast dark" },
		} };

		const theme_colors& light_colors()
		{
			static const theme_colors colors{
				.Surface       = QColor(0xF4, 0xF5, 0xF8),
				.Text          = QColor(0x1C, 0x20, 0x30),
				.Base          = QColor(0xFF, 0xFF, 0xFF),
				.BaseText      = QColor(0x1C, 0x20, 0x30),
				.AlternateBase = QColor(0xF0, 0xF2, 0xF8),
				.Selection     = QColor(0xDD, 0xE4, 0xF6),
				.Accent        = QColor(0x2C, 0x42, 0x99),
				.Positive      = QColor(0x1A, 0x6E, 0x36),
				.Caution       = QColor(0x8A, 0x5A, 0x00),
				.Negative      = QColor(0xB3, 0x26, 0x1E),
				.Masthead      = QColor(0x1F, 0x2B, 0x57),
				.MastheadText  = QColor(0xF2, 0xF4, 0xFC),
				.Trim          = QColor(0xFF, 0xE2, 0x7A),
				.Marker        = QColor(0xFF, 0xE2, 0x7A),
			};
			return colors;
		}

		const theme_colors& dark_colors()
		{
			static const theme_colors colors{
				.Surface       = QColor(0x17, 0x1A, 0x23),
				.Text          = QColor(0xE6, 0xE8, 0xF0),
				.Base          = QColor(0x10, 0x12, 0x1A),
				.BaseText      = QColor(0xDD, 0xE0, 0xEA),
				.AlternateBase = QColor(0x1A, 0x1E, 0x29),
				.Selection     = QColor(0x2B, 0x37, 0x63),
				.Accent        = QColor(0xA9, 0xBA, 0xFF),
				.Positive      = QColor(0x6F, 0xCF, 0x8E),
				.Caution       = QColor(0xE0, 0xAC, 0x4B),
				.Negative      = QColor(0xF5, 0x8C, 0x84),
				.Masthead      = QColor(0x1D, 0x26, 0x48),
				.MastheadText  = QColor(0xE8, 0xEC, 0xFA),
				.Trim          = QColor(0xF2, 0xCF, 0x63),
				.Marker        = QColor(0x5C, 0x4D, 0x17),
			};
			return colors;
		}

		const theme_colors& high_contrast_light_colors()
		{
			static const theme_colors colors{
				.Surface       = QColor(0xFF, 0xFF, 0xFF),
				.Text          = QColor(0x00, 0x00, 0x00),
				.Base          = QColor(0xFF, 0xFF, 0xFF),
				.BaseText      = QColor(0x00, 0x00, 0x00),
				.AlternateBase = QColor(0xF2, 0xF2, 0xF2),
				.Selection     = QColor(0xCF, 0xE0, 0xFF),
				.Accent        = QColor(0x00, 0x33, 0xCC),
				.Positive      = QColor(0x00, 0x5A, 0x1E),
				.Caution       = QColor(0x6B, 0x41, 0x00),
				.Negative      = QColor(0xA4, 0x00, 0x1B),
				.Masthead      = QColor(0xFF, 0xFF, 0xFF),
				.MastheadText  = QColor(0x00, 0x00, 0x00),
				.Trim          = QColor(0x00, 0x33, 0xCC),
				.Marker        = QColor(0xFF, 0xE8, 0x77),
			};
			return colors;
		}

		const theme_colors& high_contrast_dark_colors()
		{
			static const theme_colors colors{
				.Surface       = QColor(0x00, 0x00, 0x00),
				.Text          = QColor(0xFF, 0xFF, 0xFF),
				.Base          = QColor(0x00, 0x00, 0x00),
				.BaseText      = QColor(0xFF, 0xFF, 0xFF),
				.AlternateBase = QColor(0x1A, 0x1A, 0x1A),
				.Selection     = QColor(0x00, 0x2D, 0x6C),
				.Accent        = QColor(0x66, 0xB2, 0xFF),
				.Positive      = QColor(0x5C, 0xFF, 0x8F),
				.Caution       = QColor(0xFF, 0xD1, 0x66),
				.Negative      = QColor(0xFF, 0x8A, 0x80),
				.Masthead      = QColor(0x00, 0x00, 0x00),
				.MastheadText  = QColor(0xFF, 0xFF, 0xFF),
				.Trim          = QColor(0x66, 0xB2, 0xFF),
				.Marker        = QColor(0x66, 0x52, 0x00),
			};
			return colors;
		}

		double linear_channel(int aChannel)
		{
			const double value = static_cast<double>(aChannel) / 255.0;
			return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
		}

		double relative_luminance(const QColor& aColor)
		{
			return (0.2126 * linear_channel(aColor.red())) + (0.7152 * linear_channel(aColor.green())) + (0.0722 * linear_channel(aColor.blue()));
		}

		/// Muted ink that still clears the text floor on every ground it is drawn on.
		QColor readable_muted_ink(const theme_colors& aColors)
		{
			const std::array<QColor, 3> grounds = { aColors.Base, aColors.AlternateBase, aColors.Surface };
			for (int step = 10; step <= 20; ++step) {
				const QColor candidate = blend(aColors.Base, aColors.Text, static_cast<double>(step) / 20.0);
				const bool   readable  = std::ranges::all_of(grounds, [&candidate](const QColor& aGround) {
					return contrast_ratio(candidate, aGround) >= kTextContrastFloor;
				});
				if (readable) {
					return candidate;
				}
			}
			return aColors.Text;
		}

		struct appearance_state
		{
			theme_mode    Mode           = theme_mode::system;
			theme_variant Variant        = theme_variant::light;
			bool          FollowerActive = false;
		};

		appearance_state& state()
		{
			static appearance_state instance;
			return instance;
		}

		void apply_variant(theme_variant aVariant)
		{
			state().Variant = aVariant;
			QApplication::setPalette(derive_palette(builtin_theme_colors(aVariant)));
		}

	} // namespace

	std::string_view theme_mode_id(theme_mode aMode)
	{
		const auto* found = std::ranges::find(kModes, aMode, &mode_entry::Mode);
		return found != kModes.end() ? found->Id : kModes.front().Id;
	}

	theme_mode theme_mode_from_id(std::string_view aId)
	{
		const auto* found = std::ranges::find(kModes, aId, &mode_entry::Id);
		return found != kModes.end() ? found->Mode : theme_mode::system;
	}

	QString theme_mode_name(theme_mode aMode)
	{
		const auto* found = std::ranges::find(kModes, aMode, &mode_entry::Mode);
		return QApplication::translate("fim::qt::appearance", found != kModes.end() ? found->Name : kModes.front().Name);
	}

	bool follows_system(theme_mode aMode)
	{
		return aMode == theme_mode::system || aMode == theme_mode::high_contrast_system;
	}

	theme_variant resolve_theme_variant(theme_mode aMode, bool aSystemIsDark)
	{
		switch (aMode) {
		case theme_mode::light:
			return theme_variant::light;
		case theme_mode::dark:
			return theme_variant::dark;
		case theme_mode::high_contrast_light:
			return theme_variant::high_contrast_light;
		case theme_mode::high_contrast_dark:
			return theme_variant::high_contrast_dark;
		case theme_mode::high_contrast_system:
			return aSystemIsDark ? theme_variant::high_contrast_dark : theme_variant::high_contrast_light;
		case theme_mode::system:
			break;
		}
		return aSystemIsDark ? theme_variant::dark : theme_variant::light;
	}

	const theme_colors& builtin_theme_colors(theme_variant aVariant)
	{
		switch (aVariant) {
		case theme_variant::dark:
			return dark_colors();
		case theme_variant::high_contrast_light:
			return high_contrast_light_colors();
		case theme_variant::high_contrast_dark:
			return high_contrast_dark_colors();
		case theme_variant::light:
			break;
		}
		return light_colors();
	}

	double contrast_ratio(const QColor& aFirst, const QColor& aSecond)
	{
		const double first  = relative_luminance(aFirst);
		const double second = relative_luminance(aSecond);
		return (std::max(first, second) + 0.05) / (std::min(first, second) + 0.05);
	}

	QColor blend(const QColor& aGround, const QColor& aInk, double aAmount)
	{
		const double amount = std::clamp(aAmount, 0.0, 1.0);
		const auto   mix    = [amount](int aFrom, int aTo) {
			return static_cast<int>(std::lround(static_cast<double>(aFrom) + ((static_cast<double>(aTo) - static_cast<double>(aFrom)) * amount)));
		};
		return { mix(aGround.red(), aInk.red()), mix(aGround.green(), aInk.green()), mix(aGround.blue(), aInk.blue()) };
	}

	theme_colors masthead_colors(const theme_colors& aColors)
	{
		theme_colors strip  = aColors;
		strip.Surface       = aColors.Masthead;
		strip.Text          = aColors.MastheadText;
		strip.Base          = aColors.Masthead;
		strip.BaseText      = aColors.MastheadText;
		strip.AlternateBase = aColors.Masthead;
		strip.Selection     = blend(aColors.Masthead, aColors.MastheadText, 0.2);
		strip.Accent        = aColors.Trim;
		return strip;
	}

	QPalette derive_palette(const theme_colors& aColors)
	{
		const QColor selectionText = contrast_ratio(aColors.BaseText, aColors.Selection) >= contrast_ratio(aColors.Base, aColors.Selection)
			? aColors.BaseText
			: aColors.Base;
		const QColor muted         = readable_muted_ink(aColors);
		const QColor hairline      = blend(aColors.Surface, aColors.Text, 0.18);

		QPalette palette;
		for (const auto group : { QPalette::Active, QPalette::Inactive, QPalette::Disabled }) {
			const bool   disabled   = group == QPalette::Disabled;
			const QColor text       = disabled ? blend(aColors.Surface, aColors.Text, 0.5) : aColors.Text;
			const QColor baseText   = disabled ? blend(aColors.Base, aColors.BaseText, 0.5) : aColors.BaseText;
			const QColor mutedText  = disabled ? blend(aColors.Base, muted, 0.6) : muted;
			const QColor accentText = disabled ? blend(aColors.Surface, aColors.Accent, 0.5) : aColors.Accent;

			palette.setColor(group, QPalette::Window, aColors.Surface);
			palette.setColor(group, QPalette::WindowText, text);
			palette.setColor(group, QPalette::Base, aColors.Base);
			palette.setColor(group, QPalette::Text, baseText);
			palette.setColor(group, QPalette::AlternateBase, aColors.AlternateBase);
			palette.setColor(group, QPalette::Highlight, disabled ? blend(aColors.Surface, aColors.Selection, 0.5) : aColors.Selection);
			palette.setColor(group, QPalette::HighlightedText, selectionText);
			palette.setColor(group, QPalette::Button, aColors.Surface);
			palette.setColor(group, QPalette::ButtonText, text);
			palette.setColor(group, QPalette::BrightText, aColors.Negative);
			palette.setColor(group, QPalette::Light, aColors.Surface.lighter(150));
			palette.setColor(group, QPalette::Midlight, aColors.Surface.lighter(115));
			palette.setColor(group, QPalette::Mid, hairline);
			palette.setColor(group, QPalette::Dark, blend(aColors.Surface, aColors.Text, 0.35));
			palette.setColor(group, QPalette::Shadow, aColors.Surface.darker(300));
			palette.setColor(group, QPalette::ToolTipBase, aColors.Surface);
			palette.setColor(group, QPalette::ToolTipText, aColors.Text);
			palette.setColor(group, QPalette::PlaceholderText, mutedText);
			palette.setColor(group, QPalette::Link, accentText);
			palette.setColor(group, QPalette::LinkVisited, accentText);
			palette.setColor(group, QPalette::Accent, accentText);
		}
		return palette;
	}

	bool system_is_dark()
	{
		return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
	}

	void apply_theme(theme_mode aMode)
	{
		auto& current = state();
		current.Mode  = aMode;
		auto* hints   = QGuiApplication::styleHints();
		if (!current.FollowerActive) {
			current.FollowerActive = true;
			// The desktop can switch appearance while a system mode is chosen; explicit modes ignore it.
			QObject::connect(hints, &QStyleHints::colorSchemeChanged, qApp, [](Qt::ColorScheme) {
				if (follows_system(state().Mode)) {
					apply_variant(resolve_theme_variant(state().Mode, system_is_dark()));
				}
			});
		}

		if (follows_system(aMode)) {
			hints->unsetColorScheme();
		} else {
			const auto variant = resolve_theme_variant(aMode, false);
			const bool dark    = variant == theme_variant::dark || variant == theme_variant::high_contrast_dark;
			// Native controls follow the scheme, so a light theme on a dark desktop gets light buttons and menus.
			hints->setColorScheme(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
		}
		apply_variant(resolve_theme_variant(aMode, system_is_dark()));
	}

	theme_mode current_theme_mode()
	{
		return state().Mode;
	}

	const theme_colors& current_theme_colors()
	{
		return builtin_theme_colors(state().Variant);
	}

} // namespace fim::qt
