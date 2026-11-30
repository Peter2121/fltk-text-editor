// SPDX-License-Identifier: MIT
//
// Color helpers and Qt color arithmetic.
//
// The Qt arithmetic is written from the specification in THEMING_PLAN.md,
// Appendix A (no Qt code is copied). It must be compiled without floating-point
// contraction (FMA) and without excess precision, otherwise results are not
// bit-exact with Qt; the CMake file sets -ffp-contract=off for this file.

#include "desktop_theme/color.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace desktop_theme {

std::string to_hex(Rgba c) {
    char buf[10];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x%02x", c.r, c.g, c.b, c.a);
    return buf;
}

std::string to_hex_rgb(Rgba c) {
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x", c.r, c.g, c.b);
    return buf;
}

static std::uint8_t round_u8(double x) {
    if (x <= 0.0) return 0;
    if (x >= 255.0) return 255;
    return static_cast<std::uint8_t>(std::lround(x));
}

Rgba flatten(Rgba c, Rgba over) {
    const double a = c.a / 255.0;
    return Rgba(round_u8(c.r * a + over.r * (1.0 - a)),
                round_u8(c.g * a + over.g * (1.0 - a)),
                round_u8(c.b * a + over.b * (1.0 - a)), 255);
}

Rgba blend(Rgba a, Rgba b, double f) {
    f = std::clamp(f, 0.0, 1.0);
    auto ch = [f](std::uint8_t x, std::uint8_t y) { return round_u8(x * (1.0 - f) + y * f); };
    return Rgba(ch(a.r, b.r), ch(a.g, b.g), ch(a.b, b.b), ch(a.a, b.a));
}

static double linear_channel(std::uint8_t v) {
    const double c = v / 255.0;
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

double relative_luminance(Rgba c) {
    return 0.2126 * linear_channel(c.r) + 0.7152 * linear_channel(c.g) + 0.0722 * linear_channel(c.b);
}

double contrast_ratio(Rgba a, Rgba b) {
    double la = relative_luminance(a), lb = relative_luminance(b);
    if (la < lb) std::swap(la, lb);
    return (la + 0.05) / (lb + 0.05);
}

// ---------------------------------------------------------------------------
// Qt arithmetic (Appendix A)

namespace {

constexpr unsigned kMax16 = 65535;
constexpr unsigned kHueUndefined = 65535;

struct Hsv16 {
    unsigned h, s, v;  // h: 0…35999 (36000 possible), 65535 = undefined
};

// A.1: 16 → 8 bit, identical in Qt5 and Qt6.
inline unsigned div257(unsigned x) {
    x += 128;
    return (x - (x >> 8)) >> 8;
}

// A.1: qRound for non-negative values, evaluated in the precision of F.
template <class F>
inline unsigned qround(F x) {
    return static_cast<unsigned>(static_cast<int>(x + F(0.5)));
}

// A.2, Qt6 variant (float).
Hsv16 to_hsv_qt6(unsigned r, unsigned g, unsigned b) {
    const unsigned mx = std::max({r, g, b});
    const unsigned mn = std::min({r, g, b});
    Hsv16 o{kHueUndefined, 0, mx};
    if (mx == mn) return o;
    const float chroma = static_cast<float>(mx - mn);
    o.s = qround<float>((chroma / static_cast<float>(mx)) * static_cast<float>(kMax16));
    float hue;
    const int ir = static_cast<int>(r), ig = static_cast<int>(g), ib = static_cast<int>(b);
    if (mx == r) {
        hue = 0.0f + static_cast<float>(ig - ib) / chroma;
        if (hue < 0.0f) hue += 6.0f;
    } else if (mx == g) {
        hue = 2.0f + static_cast<float>(ib - ir) / chroma;
    } else {
        hue = 4.0f + static_cast<float>(ir - ig) / chroma;
    }
    o.h = qround<float>(hue * 6000.0f);
    return o;
}

// A.2, Qt5 variant (double).
Hsv16 to_hsv_qt5(unsigned r16, unsigned g16, unsigned b16) {
    const double r = r16 / 65535.0, g = g16 / 65535.0, b = b16 / 65535.0;
    const double mx = std::max({r, g, b});
    const double mn = std::min({r, g, b});
    const double delta = mx - mn;
    Hsv16 o{kHueUndefined, 0, qround<double>(mx * 65535.0)};
    if (std::fabs(delta) <= 0.000000000001) return o;
    o.s = qround<double>((delta / mx) * 65535.0);
    double hue;
    if (r == mx) {
        hue = (g - b) / delta;
    } else if (g == mx) {
        hue = 2.0 + (b - r) / delta;
    } else {
        hue = 4.0 + (r - g) / delta;
    }
    hue *= 60.0;
    if (hue < 0.0) hue += 360.0;
    o.h = qround<double>(hue * 100.0);
    return o;
}

// A.3, both variants (F = float for Qt6, double for Qt5).
template <class F>
void to_rgb(const Hsv16& c, unsigned& r, unsigned& g, unsigned& b) {
    if (c.s == 0 || c.h == kHueUndefined) {
        r = g = b = c.v;
        return;
    }
    const F h = c.h == 36000 ? F(0) : static_cast<F>(c.h) / F(6000);
    const F s = static_cast<F>(c.s) / static_cast<F>(kMax16);
    const F v = static_cast<F>(c.v) / static_cast<F>(kMax16);
    const int i = static_cast<int>(h);
    const F f = h - static_cast<F>(i);
    const F p = v * (F(1) - s);
    const F M = static_cast<F>(kMax16);
    if (i & 1) {
        const F q = v * (F(1) - (s * f));
        switch (i) {
        case 1: r = qround<F>(q * M); g = qround<F>(v * M); b = qround<F>(p * M); break;
        case 3: r = qround<F>(p * M); g = qround<F>(q * M); b = qround<F>(v * M); break;
        default: r = qround<F>(v * M); g = qround<F>(p * M); b = qround<F>(q * M); break;  // 5
        }
    } else {
        const F t = v * (F(1) - (s * (F(1) - f)));
        switch (i) {
        case 0: r = qround<F>(v * M); g = qround<F>(t * M); b = qround<F>(p * M); break;
        case 2: r = qround<F>(p * M); g = qround<F>(v * M); b = qround<F>(t * M); break;
        default: r = qround<F>(t * M); g = qround<F>(p * M); b = qround<F>(v * M); break;  // 4
        }
    }
}

Hsv16 to_hsv(Rgba c, QtVariant var) {
    const unsigned r = c.r * 257u, g = c.g * 257u, b = c.b * 257u;
    return var == QtVariant::Qt5 ? to_hsv_qt5(r, g, b) : to_hsv_qt6(r, g, b);
}

Rgba from_hsv(const Hsv16& h, std::uint8_t alpha, QtVariant var) {
    unsigned r, g, b;
    if (var == QtVariant::Qt5)
        to_rgb<double>(h, r, g, b);
    else
        to_rgb<float>(h, r, g, b);
    return Rgba(static_cast<std::uint8_t>(div257(r)), static_cast<std::uint8_t>(div257(g)),
                static_cast<std::uint8_t>(div257(b)), alpha);
}

}  // namespace

Rgba qt_lighter(Rgba c, int factor, QtVariant var) {
    if (factor <= 0) return c;
    if (factor < 100) return qt_darker(c, 10000 / factor, var);
    Hsv16 h = to_hsv(c, var);
    long long s = h.s;
    unsigned long long v = (static_cast<unsigned long long>(factor) * h.v) / 100u;
    if (v > kMax16) {
        s -= static_cast<long long>(v - kMax16);  // overflow desaturates toward white
        if (s < 0) s = 0;
        v = kMax16;
    }
    h.s = static_cast<unsigned>(s);
    h.v = static_cast<unsigned>(v);
    return from_hsv(h, c.a, var);
}

Rgba qt_darker(Rgba c, int factor, QtVariant var) {
    if (factor <= 0) return c;
    if (factor < 100) return qt_lighter(c, 10000 / factor, var);
    Hsv16 h = to_hsv(c, var);
    h.v = (h.v * 100u) / static_cast<unsigned>(factor);
    return from_hsv(h, c.a, var);
}

Rgba qt_mix(Rgba a, Rgba b) {
    return Rgba(static_cast<std::uint8_t>((a.r + b.r) / 2), static_cast<std::uint8_t>((a.g + b.g) / 2),
                static_cast<std::uint8_t>((a.b + b.b) / 2), static_cast<std::uint8_t>((a.a + b.a) / 2));
}

int qt_hsv_value(Rgba c) {
    // getHsv(): value = div257(max channel × 257) = the max 8-bit channel.
    return std::max({c.r, c.g, c.b});
}

}  // namespace desktop_theme
