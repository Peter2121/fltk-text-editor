// SPDX-License-Identifier: MIT
//
// Checks qt_lighter / qt_darker bit-exactly against real Qt 5.15.19 and 6.11.2
// (THEMING_PLAN.md, Appendix A.8): FNV-1a 64-bit checksum of the r,g,b bytes of
// the result for every opaque color 0x000000…0xffffff.

#include "desktop_theme/color.h"

#include <cstdint>
#include <cstdio>

using namespace desktop_theme;

namespace {

struct Case {
    char kind;  // 'L' = lighter, 'D' = darker
    int factor;
    std::uint64_t qt5, qt6;
};

const Case kCases[] = {
    {'L', 150, 0x59d8f691e3f76bafull, 0xf81f97a8e9049dc7ull},
    {'L', 110, 0xb3b16688aaf5cc89ull, 0xe055ca8f6c15d2e9ull},
    {'D', 130, 0x1d9a32f965f8531bull, 0x1d9a32f965f8531bull},
    {'D', 135, 0x980b936bf7dab6ebull, 0x980b936bf7dab6ebull},
    {'D', 140, 0x648f7a1bbefd429bull, 0x648f7a1bbefd429bull},
    {'D', 150, 0x2c975405bad61d7bull, 0x2c975405bad61d7bull},
    {'D', 200, 0xcb0aef04546b3143ull, 0xa9a6fbcda5d01b86ull},
};

std::uint64_t checksum(char kind, int factor, QtVariant v) {
    std::uint64_t h = 1469598103934665603ull;
    for (std::uint32_t rgb = 0; rgb < (1u << 24); ++rgb) {
        const Rgba c((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
        const Rgba d = kind == 'L' ? qt_lighter(c, factor, v) : qt_darker(c, factor, v);
        for (std::uint8_t x : {d.r, d.g, d.b}) {
            h ^= x;
            h *= 1099511628211ull;
        }
    }
    return h;
}

}  // namespace

int main() {
    int failures = 0;
    for (const Case& c : kCases) {
        const std::uint64_t s5 = checksum(c.kind, c.factor, QtVariant::Qt5);
        const std::uint64_t s6 = checksum(c.kind, c.factor, QtVariant::Qt6);
        const bool ok5 = s5 == c.qt5, ok6 = s6 == c.qt6;
        std::printf("%s(%d)  Qt5 %016llx %s   Qt6 %016llx %s\n", c.kind == 'L' ? "lighter" : "darker",
                    c.factor, static_cast<unsigned long long>(s5), ok5 ? "ok" : "MISMATCH",
                    static_cast<unsigned long long>(s6), ok6 ? "ok" : "MISMATCH");
        failures += !ok5 + !ok6;
    }
    // qt_mix and the HSV value test.
    if (qt_mix(Rgba(10, 20, 31, 255), Rgba(11, 20, 0, 0)) != Rgba(10, 20, 15, 127)) {
        std::printf("qt_mix MISMATCH\n");
        ++failures;
    }
    if (qt_hsv_value(Rgba(12, 200, 129)) != 200) {
        std::printf("qt_hsv_value MISMATCH\n");
        ++failures;
    }
    std::printf("%s\n", failures ? "FAILED" : "all Qt arithmetic checks passed");
    return failures ? 1 : 0;
}
