// SPDX-License-Identifier: MIT
//
// theme_dump — print everything desktop_theme loads (core only, no display).
//
//   theme_dump [--mode MODE] [--env-var NAME] [--all] [--key KEY]... [--keys-from FILE]
//              [--queries gtk3|gtk2]
//
//   --mode MODE        auto, qt, qt5, qt6, gtk, gtk2, gtk3 or none (wins over the variable)
//   --env-var NAME     environment variable that selects the mode
//                      (default FLTK_DESKTOP_THEME; "" disables it)
//   --all              also read the sources the mode allows but does not use
//   --key KEY          print only these lookup keys ("KEY = #rrggbbaa" or "KEY = unset")
//   --keys-from FILE   the same, one key per line ("-" = stdin)
//   --queries gtk3     print the GTK3 queries the library made, for gtk3_oracle:
//                      "@name" per named color, "descriptor|property" per widget lookup
//   --queries gtk2     print "@name" per GTK2 symbolic color, for gtk2_oracle

#include "desktop_theme/theme.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    desktop_theme::Options opt;
    std::vector<std::string> keys;
    std::string queries;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto value = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "theme_dump: %s needs a value\n", a.c_str());
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "--mode") {
            const std::string v = value();
            auto m = desktop_theme::parse_mode(v);
            if (!m) {
                std::fprintf(stderr, "theme_dump: unknown mode '%s'\n", v.c_str());
                return 2;
            }
            opt.mode = *m;
        } else if (a == "--env-var") {
            opt.env_var = value();
        } else if (a == "--all") {
            opt.load_all_sources = true;
        } else if (a == "--key") {
            keys.push_back(value());
        } else if (a == "--keys-from") {
            const std::string f = value();
            std::ifstream file;
            if (f != "-") file.open(f);
            std::istream& in = f == "-" ? std::cin : file;
            if (!in) {
                std::fprintf(stderr, "theme_dump: cannot read %s\n", f.c_str());
                return 2;
            }
            for (std::string line; std::getline(in, line);)
                if (!line.empty()) keys.push_back(line);
        } else if (a == "--queries") {
            queries = value();
            if (queries != "gtk3" && queries != "gtk2") {
                std::fprintf(stderr, "theme_dump: --queries needs gtk3 or gtk2\n");
                return 2;
            }
        } else if (a == "-h" || a == "--help") {
            std::puts("usage: theme_dump [--mode MODE] [--env-var NAME] [--all] [--key KEY]... "
                      "[--keys-from FILE] [--queries gtk3|gtk2]");
            return 0;
        } else {
            std::fprintf(stderr, "theme_dump: unknown argument '%s'\n", a.c_str());
            return 2;
        }
    }
    const desktop_theme::ThemeData d = desktop_theme::load(opt);
    if (queries == "gtk3") {
        if (!d.gtk3) return 1;
        std::set<std::string> names;
        for (const auto& def : d.gtk3->defines)
            if (names.insert(def.name).second) std::cout << "@" << def.name << "\n";
        for (const auto& kv : d.gtk3->computed) std::cout << kv.first << "\n";
        return 0;
    }
    if (queries == "gtk2") {
        if (!d.gtk2) return 1;
        for (const auto& kv : d.gtk2->symbolic) std::cout << "@" << kv.first << "\n";
        return 0;
    }
    if (keys.empty()) {
        desktop_theme::dump(d, std::cout);
        return 0;
    }
    for (const auto& k : keys) {
        const auto v = d.lookup(k);
        std::cout << k << " = " << (v ? desktop_theme::to_hex(*v) : std::string("unset")) << "\n";
    }
    return 0;
}
