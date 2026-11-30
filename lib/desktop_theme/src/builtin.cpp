// SPDX-License-Identifier: MIT
// Built-in fixed tables (THEMING_PLAN.md §9.4, D11).

#include "internal.h"

namespace desktop_theme {
namespace detail {

#include "builtin_tables.inc"

namespace {

constexpr char kGtk2DefaultTable[] = "gtk2-default";

const char* const kKinds[] = {"fg", "bg", "base", "text"};
const char* const kStates[] = {"NORMAL", "ACTIVE", "PRELIGHT", "SELECTED", "INSENSITIVE"};

// "gtk2.class[Target].rest" → (Target, rest); false for other keys.
bool split_gtk2_key(std::string_view key, std::string& target, std::string& rest) {
    const std::string_view prefix = "gtk2.class[";
    if (key.substr(0, prefix.size()) != prefix) return false;
    const auto close = key.find("].", prefix.size());
    if (close == std::string_view::npos) return false;
    target = std::string(key.substr(prefix.size(), close - prefix.size()));
    rest = std::string(key.substr(close + 2));
    return true;
}

// Stores one raw GTK2 value in a style ("bg[NORMAL]" or "Class::prop").
void put_gtk2(Gtk2Style& s, const std::string& rest, const Gtk2Value& v) {
    if (rest.find("::") != std::string::npos) {
        s.properties[rest] = v;
        return;
    }
    for (int k = 0; k < 4; ++k)
        for (int st = 0; st < 5; ++st)
            if (rest == std::string(kKinds[k]) + "[" + kStates[st] + "]") s.colors[k][st] = v;
}

}  // namespace

Rgba builtin_rgba(std::uint32_t v) {
    return Rgba(static_cast<std::uint8_t>(v >> 24), static_cast<std::uint8_t>(v >> 16),
                static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v));
}

const BuiltinTable* builtin_table(std::string_view name) {
    for (const BuiltinTable* t : kBuiltinTables)
        if (t && name == t->name) return t;
    return nullptr;
}

std::vector<const BuiltinTable*> builtin_tables() {
    std::vector<const BuiltinTable*> out;
    for (const BuiltinTable* t : kBuiltinTables)
        if (t) out.push_back(t);
    return out;
}

bool is_gtk3_builtin_theme(std::string_view name) {
    // GTK 3.24 compiles these themes in (resource:///org/gtk/libgtk/theme/<name>/gtk.css;
    // Adwaita also has gtk-dark.css).
    return name == "Adwaita" || name == "HighContrast" || name == "HighContrastInverse";
}

void fill_gtk3_builtin(const BuiltinTable& t, Gtk3ThemeData& d) {
    const std::string from = std::string("builtin[") + t.name + "]";
    for (std::size_t i = 0; i < t.raw_count; ++i) {
        const std::string key = t.raw[i].key;
        const std::optional<Rgba> v =
            t.raw[i].value.set ? std::optional<Rgba>(builtin_rgba(t.raw[i].value.rgba)) : std::nullopt;
        if (key.rfind("gtk3.@", 0) == 0) {
            Gtk3Define def;
            def.name = key.substr(6);
            def.text = "(GTK built-in theme)";
            def.value = v;
            def.file = from;
            d.defines.push_back(std::move(def));
        } else if (key.rfind("gtk3.widget[", 0) == 0) {
            // gtk3.widget[descriptor].property → "descriptor|property"
            const auto close = key.rfind("].");
            if (close == std::string::npos) continue;
            const std::string desc = key.substr(12, close - 12), prop = key.substr(close + 2);
            Gtk3ThemeData::Computed c;
            c.value = v;
            c.from = from;
            d.computed.emplace_back(desc + "|" + prop, c);
        }
    }
}

Gtk2Style gtk2_default_style(std::string_view target) {
    Gtk2Style s;
    s.name = std::string(target);
    const BuiltinTable* t = builtin_table(kGtk2DefaultTable);
    if (!t) return s;
    std::string tg, rest;
    for (std::size_t i = 0; i < t->raw_count; ++i) {
        if (!t->raw[i].value.set || !split_gtk2_key(t->raw[i].key, tg, rest) || tg != target) continue;
        Gtk2Value v;
        v.text = "(GTK2 built-in style)";
        v.value = builtin_rgba(t->raw[i].value.rgba);
        v.file = std::string("builtin[") + kGtk2DefaultTable + "]";
        v.builtin = true;
        put_gtk2(s, rest, v);
    }
    return s;
}

void fill_gtk2_builtin(const BuiltinTable& t, Gtk2ThemeData& d) {
    std::string tg, rest;
    for (std::size_t i = 0; i < t.raw_count; ++i)
        if (split_gtk2_key(t.raw[i].key, tg, rest) && !d.class_styles.count(tg))
            d.class_styles[tg] = gtk2_default_style(tg);
}

Palette palette_from_raw(const BuiltinTable& t, std::vector<std::string>& warnings) {
    Palette p;
    if (std::string_view(t.toolkit) == "gtk3") {
        Gtk3ThemeData d;
        d.builtin = true;
        d.builtin_table = t.name;
        fill_gtk3_builtin(t, d);
        map_gtk3(d, p);
    } else {
        Gtk2ThemeData d;
        std::string tg, rest;
        for (std::size_t i = 0; i < t.raw_count; ++i) {
            if (!t.raw[i].value.set || !split_gtk2_key(t.raw[i].key, tg, rest)) continue;
            Gtk2Value v;
            v.value = builtin_rgba(t.raw[i].value.rgba);
            put_gtk2(d.class_styles[tg], rest, v);
        }
        map_gtk2(d, p);
    }
    derive(p, QtVariant::Qt6, warnings);
    return p;
}

void fill_qt_default(QtThemeData& qt) {
    for (int g = 0; g < 3; ++g)
        for (int r = 0; r < kQtRoleCount; ++r) {
            if (r == static_cast<int>(Role::Accent) && qt.version == 5) {
                qt.colors[g][r].reset();  // Qt5 has no Accent role
                continue;
            }
            qt.colors[g][r] = builtin_rgba(kQtDefaultPalette[g][r]);
        }
    qt.uses_default = true;
}

}  // namespace detail
}  // namespace desktop_theme
