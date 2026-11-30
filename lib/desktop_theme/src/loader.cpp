// SPDX-License-Identifier: MIT
// Mode resolution and orchestration (THEMING_PLAN.md §4), names, lookup, dump.

#include "internal.h"

#include <algorithm>
#include <iostream>

namespace desktop_theme {

// ---------------------------------------------------------------------------
// Names

namespace {
const char* const kModeNames[] = {"auto", "qt", "qt5", "qt6", "gtk", "gtk2", "gtk3", "none"};
const char* const kSourceNames[] = {"none", "qt5ct", "qt6ct", "qt-default-5", "qt-default-6",
                                    "gtk3", "gtk3-builtin", "gtk2", "gtk2-default"};
const char* const kGroupNames[] = {"Active", "Inactive", "Disabled"};
const char* const kRoleNames[] = {
    "WindowText", "Button", "Light", "Midlight", "Dark", "Mid", "Text", "BrightText", "ButtonText", "Base",
    "Window", "Shadow", "Highlight", "HighlightedText", "Link", "LinkVisited", "AlternateBase", "NoRole",
    "ToolTipBase", "ToolTipText", "PlaceholderText", "Accent", "Menu", "MenuText", "MenuHighlight",
    "MenuHighlightedText", "MenuBar", "MenuBarText", "Border", "Focus", "ScrollbarTrough", "ScrollbarSlider",
    "TooltipBorder"};
static_assert(sizeof(kRoleNames) / sizeof(kRoleNames[0]) == kRoleCount, "role names");
const char* const kOriginNames[] = {"theme", "derived", "default"};
}  // namespace

std::optional<Mode> parse_mode(std::string_view s) {
    const std::string v = detail::lower(detail::trim(s));
    if (v.empty()) return Mode::Auto;
    for (int i = 0; i < 8; ++i)
        if (v == kModeNames[i]) return static_cast<Mode>(i);
    return std::nullopt;
}

const char* mode_name(Mode m) { return kModeNames[static_cast<int>(m)]; }
const char* source_name(Source s) { return kSourceNames[static_cast<int>(s)]; }
const char* group_name(Group g) { return kGroupNames[static_cast<int>(g)]; }
const char* role_name(Role r) { return kRoleNames[static_cast<int>(r)]; }
const char* origin_name(Origin o) { return kOriginNames[static_cast<int>(o)]; }

std::optional<Group> parse_group(std::string_view s) {
    for (int i = 0; i < kGroupCount; ++i)
        if (detail::iequals(s, kGroupNames[i])) return static_cast<Group>(i);
    return std::nullopt;
}

std::optional<Role> parse_role(std::string_view s) {
    for (int i = 0; i < kRoleCount; ++i)
        if (detail::iequals(s, kRoleNames[i])) return static_cast<Role>(i);
    return std::nullopt;
}

// ---------------------------------------------------------------------------
// Loading

namespace detail {
namespace {

std::string base_name(const std::string& p) {
    const auto slash = p.find_last_of('/');
    std::string b = slash == std::string::npos ? p : p.substr(slash + 1);
    const auto dot = b.rfind(".conf");
    return dot == std::string::npos ? b : b.substr(0, dot);
}

class Loader {
public:
    Loader(const Options& o, ThemeData& d) : ctx_(o), d_(d) {}

    void run() {
        Mode mode = Mode::Auto;
        if (ctx_.options.mode) {
            mode = *ctx_.options.mode;
        } else if (!ctx_.options.env_var.empty()) {
            if (auto v = ctx_.env(ctx_.options.env_var.c_str())) {
                if (auto m = parse_mode(*v)) mode = *m;
                else ctx_.warn("unknown " + ctx_.options.env_var + " value '" + *v + "', using auto");
            }
        }
        d_.mode_requested = mode;
        d_.mode_effective = mode;

        switch (mode) {
        case Mode::None: break;
        case Mode::Qt5: forced_qt(5); break;
        case Mode::Qt6: forced_qt(6); break;
        case Mode::Qt: {
            const int v = qpa_version();
            if (v) {
                d_.mode_effective = v == 5 ? Mode::Qt5 : Mode::Qt6;
                forced_qt(v);
            } else {
                ctx_.note("qt: QT_QPA_PLATFORMTHEME is neither qt5ct nor qt6ct, using Qt's default palette (D4)");
                QtThemeData q;
                q.version = 6;
                q.reason = "QT_QPA_PLATFORMTHEME is neither qt5ct nor qt6ct";
                fill_qt_default(q);
                use_qt(std::move(q));
            }
            break;
        }
        case Mode::Gtk3: forced_gtk(true, false); break;
        case Mode::Gtk2: forced_gtk(false, true); break;
        case Mode::Gtk: forced_gtk(true, true); break;
        case Mode::Auto: auto_mode(); break;
        }
        if (ctx_.options.load_all_sources) load_all(mode);

        finish();
    }

private:
    int qpa_version() const {
        const auto qpa = ctx_.env("QT_QPA_PLATFORMTHEME");
        if (qpa && *qpa == "qt5ct") return 5;
        if (qpa && *qpa == "qt6ct") return 6;
        return 0;
    }

    void use_qt(QtThemeData q) {
        map_qt(q, d_.palette);
        if (q.accepted) {
            d_.source = q.version == 5 ? Source::Qt5ct : Source::Qt6ct;
            d_.theme_name = base_name(q.scheme_path);
        } else {
            d_.source = q.version == 5 ? Source::QtDefault5 : Source::QtDefault6;
            d_.theme_name = "Qt default (" + q.reason + ")";
        }
        scheme_style_ = q.style;
        variant_ = q.version == 5 ? QtVariant::Qt5 : QtVariant::Qt6;
        (q.version == 5 ? d_.qt5 : d_.qt6) = std::move(q);
    }

    void forced_qt(int version) {
        d_.mode_effective = version == 5 ? Mode::Qt5 : Mode::Qt6;
        use_qt(read_qt(ctx_, version));
    }

    // GTK "found" (§7, §8): a theme exists and window background/foreground resolve.
    bool try_gtk3() {
        auto g = read_gtk3(ctx_);
        if (!g) return false;
        // Not found: no configured theme (implicit Adwaita, §4.2), no CSS, or a built-in
        // theme whose fixed table is missing.
        if (!g->found) {
            d_.gtk3 = std::move(g);
            return false;
        }
        Palette p;
        if (g->builtin && g->user_css_changes == 0) {
            map_builtin(*builtin_table(g->builtin_table), p);
        } else if (g->builtin) {
            map_gtk3(*g, p);  // the table's values with the user's gtk.css on top (F4)
        } else {
            map_gtk3(*g, p);
            if (!p.has(Group::Active, Role::Window) || !p.has(Group::Active, Role::WindowText)) {
                ctx_.note("gtk3: theme " + g->theme_name + " found but its window colors do not resolve");
                d_.gtk3 = std::move(g);
                return false;
            }
        }
        d_.palette = p;
        d_.source = g->builtin ? Source::Gtk3Builtin : Source::Gtk3;
        d_.theme_name = g->builtin ? g->builtin_table : g->theme_name + (g->variant.empty() ? "" : ":" + g->variant);
        d_.mode_effective = Mode::Gtk3;
        d_.gtk3 = std::move(g);
        return true;
    }

    bool try_gtk2() {
        auto g = read_gtk2(ctx_);
        if (!g) return false;
        if (!g->found) {
            d_.gtk2 = std::move(g);
            return false;
        }
        Palette p;
        map_gtk2(*g, p);
        if (!p.has(Group::Active, Role::Window) || !p.has(Group::Active, Role::WindowText)) {
            ctx_.note("gtk2: theme " + g->theme_name + " found but its window colors do not resolve");
            d_.gtk2 = std::move(g);
            return false;
        }
        d_.palette = p;
        d_.source = Source::Gtk2;
        d_.theme_name = g->theme_name;
        d_.mode_effective = Mode::Gtk2;
        d_.gtk2 = std::move(g);
        return true;
    }

    void builtin_fallback(const char* table, Source s, Mode effective) {
        d_.mode_effective = effective;
        d_.source = s;
        d_.theme_name = table;
        if (const BuiltinTable* t = builtin_table(table)) {
            map_builtin(*t, d_.palette);
            if (s == Source::Gtk2Default && !d_.gtk2) {  // keep gtk2.class[…] lookups working
                d_.gtk2 = Gtk2ThemeData{};
                fill_gtk2_builtin(*t, *d_.gtk2);
            }
        } else {
            ctx_.warn(std::string("the fixed table '") + table +
                      "' has not been generated yet (tools/oracle/gen_builtin.sh, V4/V5); palette left empty");
        }
    }

    void forced_gtk(bool gtk3, bool gtk2) {
        if (gtk3 && try_gtk3()) return;
        if (gtk2 && try_gtk2()) return;
        if (gtk3) builtin_fallback("Adwaita", Source::Gtk3Builtin, Mode::Gtk3);
        else builtin_fallback("gtk2-default", Source::Gtk2Default, Mode::Gtk2);
    }

    bool try_auto_qt() {
        const int v = qpa_version();
        if (!v) return false;
        QtThemeData q = read_qt(ctx_, v);
        if (!q.accepted) {
            ctx_.note(std::string(v == 5 ? "qt5ct" : "qt6ct") + ": not used in auto mode: " + q.reason);
            (v == 5 ? d_.qt5 : d_.qt6) = std::move(q);
            return false;
        }
        d_.mode_effective = v == 5 ? Mode::Qt5 : Mode::Qt6;
        use_qt(std::move(q));
        return true;
    }

    void auto_mode() {
        const bool qt_first = ctx_.options.prefer_qt;
        if (qt_first && try_auto_qt()) return;
        if (try_gtk3()) return;
        if (try_gtk2()) return;
        if (!qt_first && try_auto_qt()) return;
        d_.mode_effective = Mode::None;
        d_.source = Source::None;
    }

    void load_all(Mode mode) {
        const bool qt = mode == Mode::Auto || mode == Mode::Qt;
        const bool gtk = mode == Mode::Auto || mode == Mode::Gtk;
        if ((qt || mode == Mode::Qt5) && !d_.qt5) d_.qt5 = read_qt(ctx_, 5);
        if ((qt || mode == Mode::Qt6) && !d_.qt6) d_.qt6 = read_qt(ctx_, 6);
        if ((gtk || mode == Mode::Gtk3) && !d_.gtk3) {
            d_.gtk3 = read_gtk3(ctx_);
            if (d_.gtk3 && !d_.gtk3->builtin) {
                Palette scratch;  // fills gtk3->computed for lookup/dump
                map_gtk3(*d_.gtk3, scratch);
            }
        }
        if ((gtk || mode == Mode::Gtk2) && !d_.gtk2) d_.gtk2 = read_gtk2(ctx_);
    }

    void finish() {
        if (d_.source != Source::None) {
            const bool qt5 = d_.source == Source::Qt5ct || d_.source == Source::QtDefault5;
            derive(d_.palette, qt5 ? QtVariant::Qt5 : variant_, ctx_.warnings);
        }
        switch (d_.source) {
        case Source::None: d_.scheme_hint.clear(); break;
        case Source::Qt5ct:
        case Source::Qt6ct:
        case Source::QtDefault5:
        case Source::QtDefault6:
            d_.scheme_hint = iequals(scheme_style_, "Windows") ? "base" : "gtk+";
            break;
        default: d_.scheme_hint = "gtk+"; break;
        }
        d_.files_read = ctx_.files_read;
        d_.warnings = ctx_.warnings;
        d_.notes = ctx_.notes;
    }

    Context ctx_;
    ThemeData& d_;
    std::string scheme_style_ = "Fusion";
    QtVariant variant_ = QtVariant::Qt6;
};

}  // namespace
}  // namespace detail

ThemeData load(const Options& options) {
    ThemeData d;
    detail::Loader(options, d).run();
    if (!options.env_var.empty()) {
        detail::Context ctx(options);
        const auto dbg = ctx.env((options.env_var + "_DEBUG").c_str());
        if (dbg && *dbg == "1") dump(d, std::cerr);
    }
    return d;
}

// ---------------------------------------------------------------------------
// Lookup / for_each / dump

namespace {

std::string lg(int g) { return detail::lower(kGroupNames[g]); }

std::string loc(const std::string& file, int line) {
    if (file.empty()) return std::string();
    return line > 0 ? file + ":" + std::to_string(line) : file;  // fixed tables have no lines
}

}  // namespace

void ThemeData::for_each(const Visitor& visit) const {
    for (const auto* q : {&qt5, &qt6}) {
        if (!*q) continue;
        const QtThemeData& t = **q;
        const std::string pre = t.version == 5 ? "qt5." : "qt6.";
        const Origin o = t.uses_default ? Origin::Default : Origin::Theme;
        const std::string from = t.uses_default ? "Qt default palette" : t.scheme_path;
        for (int g = 0; g < 3; ++g) {
            for (std::size_t i = 0; i < t.raw[g].size(); ++i)
                visit(pre + "raw." + lg(g) + "[" + std::to_string(i) + "]", t.raw[g][i], Origin::Theme,
                      t.scheme_path + " \"" + t.raw_text[g][i] + "\"");
            for (int r = 0; r < kQtRoleCount; ++r)
                if (t.colors[g][r]) visit(pre + lg(g) + "." + kRoleNames[r], *t.colors[g][r], o, from);
        }
    }
    if (gtk3) {
        const Gtk3ThemeData& t = *gtk3;
        std::vector<std::string> seen;
        for (auto it = t.defines.rbegin(); it != t.defines.rend(); ++it) {  // the winning definition only
            if (std::find(seen.begin(), seen.end(), it->name) != seen.end()) continue;
            seen.push_back(it->name);
        }
        for (const auto& name : std::vector<std::string>(seen.rbegin(), seen.rend())) {
            const auto v = t.color(name);
            const Gtk3Define* def = nullptr;
            for (const auto& d : t.defines)
                if (d.name == name && (!def || d.priority >= def->priority)) def = &d;
            if (v && def)
                visit("gtk3.@" + name, *v, def->line > 0 ? Origin::Theme : Origin::Default,
                      loc(def->file, def->line) + " " + def->text);
        }
        for (const auto& r : t.rules) {
            const std::string key = "gtk3.rule[" + r.selector + "]." + r.property;
            if (r.property == "background-image") {
                for (std::size_t i = 0; i < r.stops.size(); ++i)
                    if (r.stops[i])
                        visit(key + "[" + std::to_string(i) + "]", *r.stops[i], Origin::Theme, loc(r.file, r.line));
                if (r.value) visit(key + ".mid", *r.value, Origin::Theme, loc(r.file, r.line));
            } else if (r.value) {
                visit(key, *r.value, Origin::Theme, loc(r.file, r.line));
            }
        }
        for (const auto& kv : t.computed) {
            if (!kv.second.value) continue;
            const auto bar = kv.first.find('|');
            visit("gtk3.widget[" + kv.first.substr(0, bar) + "]." + kv.first.substr(bar + 1), *kv.second.value,
                  t.builtin || kv.second.initial ? Origin::Default : Origin::Theme, kv.second.from);
        }
    }
    if (gtk2) {
        const Gtk2ThemeData& t = *gtk2;
        for (const auto& kv : t.symbolic)
            if (kv.second.value) visit("gtk2.@" + kv.first, *kv.second.value, Origin::Theme, loc(kv.second.file, kv.second.line));
        auto style_colors = [&](const std::string& pre, const Gtk2Style& s) {
            for (int k = 0; k < 4; ++k)
                for (int st = 0; st < 5; ++st) {
                    const auto& v = s.colors[k][st];
                    if (v && v->value)
                        visit(pre + gtk2_kind_name(static_cast<Gtk2Kind>(k)) + "[" +
                                  gtk2_state_name(static_cast<Gtk2State>(st)) + "]",
                              *v->value, v->builtin ? Origin::Default : Origin::Theme, loc(v->file, v->line) + " " + v->text);
                }
            for (const auto& kv : s.properties)
                if (kv.second.value)
                    visit(pre + kv.first, *kv.second.value, kv.second.builtin ? Origin::Default : Origin::Theme, loc(kv.second.file, kv.second.line));
            for (const auto& kv : s.symbolic)
                if (kv.second.value)
                    visit(pre + "color[" + kv.first + "]", *kv.second.value, Origin::Theme,
                          loc(kv.second.file, kv.second.line));
        };
        for (const auto& kv : t.styles) style_colors("gtk2.style[" + kv.first + "].", kv.second);
        for (const auto& kv : t.class_styles)
            style_colors("gtk2.class[" + kv.first + "].", kv.second);
    }
    for (int g = 0; g < kGroupCount; ++g)
        for (int r = 0; r < kRoleCount; ++r) {
            const auto& e = palette.entry(static_cast<Group>(g), static_cast<Role>(r));
            if (e.color) visit("palette." + lg(g) + "." + kRoleNames[r], *e.color, e.origin, e.from);
        }
}

std::optional<Rgba> ThemeData::lookup(std::string_view key) const {
    // gtk3.widget[<descriptor>].<property> is computed on demand.
    const std::string_view wpre = "gtk3.widget[";
    if (gtk3 && key.substr(0, wpre.size()) == wpre) {
        const auto close = key.rfind("].");
        if (close != std::string_view::npos && close > wpre.size()) {
            const std::string_view desc = key.substr(wpre.size(), close - wpre.size()), prop = key.substr(close + 2);
            // Values already known (the palette's queries; a built-in theme's fixed table).
            const std::string ck = std::string(desc) + "|" + std::string(prop);
            for (const auto& kv : gtk3->computed)
                if (kv.first == ck) return kv.second.value;
            return gtk3->widget_color(desc, prop).value;
        }
    }
    std::optional<Rgba> found;
    for_each([&](const std::string& k, Rgba v, Origin, const std::string&) {
        if (k == key) found = v;  // the last one wins (e.g. a rule redefined later)
    });
    return found;
}

void dump(const ThemeData& d, std::ostream& out) {
    out << "desktop_theme\n";
    out << "mode: requested=" << mode_name(d.mode_requested) << " effective=" << mode_name(d.mode_effective) << "\n";
    out << "source: " << source_name(d.source) << "\n";
    out << "theme: " << d.theme_name << "\n";
    out << "scheme-hint: " << d.scheme_hint << "\n";
    out << "files-read:\n";
    for (const auto& f : d.files_read) out << "  " << f << "\n";
    out << "notes:\n";
    for (const auto& n : d.notes) out << "  " << n << "\n";
    out << "warnings:\n";
    for (const auto& w : d.warnings) out << "  " << w << "\n";
    out << "colors:\n";
    d.for_each([&](const std::string& key, Rgba v, Origin o, const std::string& from) {
        out << "  " << key << " = " << to_hex(v) << " (" << origin_name(o) << ")";
        if (!from.empty()) out << " [" << from << "]";
        out << "\n";
    });
}

}  // namespace desktop_theme
