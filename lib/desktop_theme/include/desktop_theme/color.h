// desktop_theme — follow the desktop Qt / GTK color theme in FLTK applications.
// SPDX-License-Identifier: MIT
//
// Color type and color arithmetic. No FLTK dependency.

#ifndef DESKTOP_THEME_COLOR_H
#define DESKTOP_THEME_COLOR_H

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace desktop_theme {

// 8-bit RGBA color. Alpha is kept exactly as the theme gives it.
struct Rgba {
    std::uint8_t r = 0, g = 0, b = 0, a = 255;

    constexpr Rgba() = default;
    constexpr Rgba(std::uint8_t r_, std::uint8_t g_, std::uint8_t b_, std::uint8_t a_ = 255)
        : r(r_), g(g_), b(b_), a(a_) {}

    friend constexpr bool operator==(const Rgba& x, const Rgba& y) {
        return x.r == y.r && x.g == y.g && x.b == y.b && x.a == y.a;
    }
    friend constexpr bool operator!=(const Rgba& x, const Rgba& y) { return !(x == y); }
};

// "#rrggbbaa" (always 8 hex digits, lower case).
std::string to_hex(Rgba c);
// "#rrggbb" (alpha dropped).
std::string to_hex_rgb(Rgba c);

// Alpha-blend `c` over the opaque color `over`. The result is opaque.
Rgba flatten(Rgba c, Rgba over);

// Weighted blend a·(1−f) + b·f for every channel including alpha, rounded to nearest.
// `f` is clamped to [0, 1].
Rgba blend(Rgba a, Rgba b, double f);

// WCAG relative luminance (0…1) and contrast ratio (1…21). Alpha is ignored.
double relative_luminance(Rgba c);
double contrast_ratio(Rgba a, Rgba b);

// ---------------------------------------------------------------------------
// Qt color arithmetic, bit-exact (THEMING_PLAN.md, Appendix A).
// Qt5 computes the HSV conversions in double, Qt6 in float; the results differ
// by at most one step for a small fraction of colors (Appendix A.7).
enum class QtVariant { Qt5, Qt6 };

// QColor::lighter(factor) / QColor::darker(factor). Alpha is preserved.
Rgba qt_lighter(Rgba c, int factor = 150, QtVariant v = QtVariant::Qt6);
Rgba qt_darker(Rgba c, int factor = 200, QtVariant v = QtVariant::Qt6);
// qt_mix_colors(): per-channel (a + b) / 2, truncated, alpha included.
Rgba qt_mix(Rgba a, Rgba b);
// The 8-bit HSV value QColor::getHsv() reports (used by Qt's "v > 128" tests).
int qt_hsv_value(Rgba c);

}  // namespace desktop_theme

#endif
