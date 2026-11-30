// SPDX-License-Identifier: MIT
//
// builtin_table — developer tool for tools/oracle/gen_builtin.sh (THEMING_PLAN.md §9.4,
// D11). Turns an oracle's output into C source for src/builtin_tables.inc.
//
//   builtin_table gtk3 NAME IDENT < gtk3_oracle-output
//   builtin_table gtk2 NAME IDENT < gtk2_oracle-output
//       → "static const BuiltinTable::Raw kRaw_IDENT[]" (every "KEY = #rrggbbaa|unset"
//         line, in order) and "static const BuiltinTable kTable_IDENT" with the
//         finished palette that the current mapping code (§9.2, §9.3) makes from it.
//   builtin_table qt < qt6_palette_oracle-output
//       → "static const std::uint32_t kQtDefaultPalette[3][22]"
//
// Lines starting with '#' are skipped. Derivation warnings go to stderr.

#include "internal.h"

#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

using namespace desktop_theme;
using namespace desktop_theme::detail;

namespace {

struct Line {
    std::string key;
    bool set = false;
    std::uint32_t rgba = 0;
};

bool parse_hex(const std::string& v, std::uint32_t& out) {
    if (v.size() != 9 || v[0] != '#') return false;
    out = 0;
    for (std::size_t i = 1; i < 9; ++i) {
        const char c = v[i];
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (d < 0) return false;
        out = out << 4 | static_cast<std::uint32_t>(d);
    }
    return true;
}

std::vector<Line> read_lines() {
    std::vector<Line> out;
    for (std::string s; std::getline(std::cin, s);) {
        if (s.empty() || s[0] == '#') continue;
        const auto eq = s.find(" = ");
        if (eq == std::string::npos) {
            std::fprintf(stderr, "builtin_table: bad line: %s\n", s.c_str());
            std::exit(1);
        }
        Line l;
        l.key = s.substr(0, eq);
        const std::string v = s.substr(eq + 3);
        if (v != "unset") {
            if (!parse_hex(v, l.rgba)) {
                std::fprintf(stderr, "builtin_table: bad value: %s\n", s.c_str());
                std::exit(1);
            }
            l.set = true;
        }
        if (l.key.find('"') != std::string::npos || l.key.find('\\') != std::string::npos) {
            std::fprintf(stderr, "builtin_table: unexpected character in key: %s\n", l.key.c_str());
            std::exit(1);
        }
        out.push_back(std::move(l));
    }
    return out;
}

std::string entry(bool set, std::uint32_t v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "{%s, 0x%08x}", set ? "true" : "false", set ? v : 0u);
    return buf;
}

int table(const std::string& toolkit, const std::string& name, const std::string& ident) {
    const std::vector<Line> lines = read_lines();
    std::vector<BuiltinTable::Raw> raw;
    for (const Line& l : lines) raw.push_back({l.key.c_str(), {l.set, l.rgba}});
    BuiltinTable t{};
    t.name = name.c_str();
    t.toolkit = toolkit.c_str();
    t.raw = raw.data();
    t.raw_count = raw.size();
    std::vector<std::string> warnings;
    const Palette p = palette_from_raw(t, warnings);
    for (const auto& w : warnings) std::fprintf(stderr, "builtin_table %s: %s\n", name.c_str(), w.c_str());

    std::printf("// %s: %zu raw values from %s_oracle\n", name.c_str(), raw.size(), toolkit.c_str());
    std::printf("static const BuiltinTable::Raw kRaw_%s[] = {\n", ident.c_str());
    for (const Line& l : lines) std::printf("    {\"%s\", %s},\n", l.key.c_str(), entry(l.set, l.rgba).c_str());
    std::printf("};\n");
    std::printf("static const BuiltinTable kTable_%s = {\n    \"%s\", \"%s\", kRaw_%s, %zu,\n    {\n", ident.c_str(),
                name.c_str(), toolkit.c_str(), ident.c_str(), raw.size());
    for (int g = 0; g < kGroupCount; ++g) {
        std::printf("        // %s\n        {", group_name(static_cast<Group>(g)));
        for (int r = 0; r < kRoleCount; ++r) {
            const auto v = p.get(static_cast<Group>(g), static_cast<Role>(r));
            const std::uint32_t u = v ? (std::uint32_t(v->r) << 24 | std::uint32_t(v->g) << 16 |
                                         std::uint32_t(v->b) << 8 | v->a)
                                      : 0u;
            std::printf("%s%s%s", r ? "," : "", r % 4 == 0 ? "\n         " : " ", entry(v.has_value(), u).c_str());
        }
        std::printf("},\n");
    }
    std::printf("    }};\n\n");
    return 0;
}

int qt() {
    const char* groups[] = {"active", "inactive", "disabled"};
    std::uint32_t pal[3][kQtRoleCount];
    bool seen[3][kQtRoleCount] = {};
    for (const Line& l : read_lines()) {
        for (int g = 0; g < 3; ++g)
            for (int r = 0; r < kQtRoleCount; ++r)
                if (l.key == std::string("qt6.") + groups[g] + "." + role_name(static_cast<Role>(r)) && l.set) {
                    pal[g][r] = l.rgba;
                    seen[g][r] = true;
                }
    }
    for (int g = 0; g < 3; ++g)
        for (int r = 0; r < kQtRoleCount; ++r)
            if (!seen[g][r]) {
                std::fprintf(stderr, "builtin_table: qt6.%s.%s missing\n", groups[g], role_name(static_cast<Role>(r)));
                return 1;
            }
    std::printf("static const std::uint32_t kQtDefaultPalette[3][%d] = {\n", kQtRoleCount);
    for (int g = 0; g < 3; ++g) {
        std::printf("    // %s\n    {", group_name(static_cast<Group>(g)));
        for (int r = 0; r < kQtRoleCount; ++r)
            std::printf("%s%s0x%08x", r ? "," : "", r % 7 == 0 ? (r ? "\n     " : "") : " ", pal[g][r]);
        std::printf("},\n");
    }
    std::printf("};\n\n");
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    const std::string kind = argc > 1 ? argv[1] : "";
    if ((kind == "gtk3" || kind == "gtk2") && argc == 4) return table(kind, argv[2], argv[3]);
    if (kind == "qt" && argc == 2) return qt();
    std::fprintf(stderr, "usage: builtin_table gtk3|gtk2 NAME IDENT < oracle-output\n"
                         "       builtin_table qt < qt6_palette_oracle-output\n");
    return 2;
}
