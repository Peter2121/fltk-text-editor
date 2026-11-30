// SPDX-License-Identifier: MIT
// Qt reader: qt5ct / qt6ct config and color scheme (THEMING_PLAN.md §6).
//
// Reproduces what qt5ct 1.9 and qt6ct 0.11 do (checked in their sources and by
// running Qt 5.15.19 / 6.11.2, V2).

#include "internal.h"

#include <cctype>

namespace desktop_theme {
namespace detail {

namespace {

// Qt5CT::resolvePath / Qt6CT::resolvePath: every '~' becomes $HOME, then every
// "$NAME/" with NAME matching [A-Z_]+ has "$NAME" replaced by the variable.
std::string resolve_path(const Context& ctx, const std::string& path) {
    std::string tmp;
    for (char c : path) {
        if (c == '~')
            tmp += ctx.home();
        else
            tmp += c;
    }
    if (tmp.find('$') == std::string::npos) return tmp;
    std::string out;
    for (std::size_t i = 0; i < tmp.size(); ++i) {
        if (tmp[i] == '$') {
            std::size_t j = i + 1;
            while (j < tmp.size() && (std::isupper(static_cast<unsigned char>(tmp[j])) || tmp[j] == '_')) ++j;
            if (j > i + 1 && j < tmp.size() && tmp[j] == '/') {
                const std::string name = tmp.substr(i + 1, j - i - 1);
                // qgetenv: unset → empty. (Context::env treats empty as unset too.)
                if (auto v = ctx.env(name.c_str())) out += *v;
                i = j - 1;  // keep the '/'
                continue;
            }
        }
        out += tmp[i];
    }
    return out;
}

const char* kGroupKeys[3] = {"active_colors", "inactive_colors", "disabled_colors"};

}  // namespace

QtThemeData read_qt(Context& ctx, int version) {
    QtThemeData q;
    q.version = version;
    const std::string name = version == 5 ? "qt5ct" : "qt6ct";
    q.config_path = path_join(ctx.config_home(), name + "/" + name + ".conf");
    fill_qt_default(q);

    std::string text;
    if (!ctx.read_file(q.config_path, text)) {
        q.reason = "config file not found: " + q.config_path;
        return q;
    }
    q.config_found = true;
    const IniFile ini = parse_ini(text);

    if (auto v = ini.raw("Appearance", "custom_palette")) q.custom_palette = qsettings_bool(*v, false);
    if (auto v = ini.raw("Appearance", "style"))
        if (auto s = qsettings_string(*v)) q.style = *s;
    if (auto v = ini.raw("Appearance", "color_scheme_path"))
        if (auto s = qsettings_string(*v)) q.scheme_path_raw = *s;
    if (ini.raw("Appearance", "active_colors") || ini.raw("Appearance", "inactive_colors") ||
        ini.raw("Appearance", "disabled_colors")) {
        q.inline_colors_present = true;
        ctx.note(name + ": [Appearance] *_colors= entries in " + q.config_path +
                 " are ignored (as " + name + " does)");
    }

    if (!q.custom_palette) {
        q.reason = "custom_palette is false";
        return q;
    }
    if (q.scheme_path_raw.empty()) {
        q.reason = "color_scheme_path is empty";
        return q;
    }
    q.scheme_path = resolve_path(ctx, q.scheme_path_raw);
    std::string scheme;
    if (!ctx.read_file(q.scheme_path, scheme)) {
        q.reason = "color scheme file not found: " + q.scheme_path;
        return q;
    }
    q.scheme_found = true;
    const IniFile sini = parse_ini(scheme);

    std::array<std::vector<Rgba>, 3> lists;
    for (int g = 0; g < 3; ++g) {
        auto raw = sini.raw("ColorScheme", kGroupKeys[g]);
        if (!raw) continue;
        auto items = qsettings_list(*raw);
        if (!items) continue;
        for (const std::string& item : *items) {
            q.raw_text[g].push_back(item);
            auto c = parse_qcolor(item);
            if (!c) {
                ctx.warn(name + ": invalid color '" + item + "' in " + q.scheme_path + " (" + kGroupKeys[g] +
                         "), used as opaque black like an invalid QColor");
                c = Rgba(0, 0, 0, 255);
            }
            lists[g].push_back(*c);
        }
        q.raw[g] = lists[g];
    }

    const std::size_t roles = version == 5 ? 21 : 22;
    const std::size_t highlight = static_cast<std::size_t>(Role::Highlight);
    if (version == 6) {
        // qt6ct: a 21-entry group gets Accent = its own Highlight.
        for (auto& l : lists)
            if (l.size() == 21) l.push_back(l[highlight]);
    }
    const auto n0 = lists[0].size(), n1 = lists[1].size(), n2 = lists[2].size();
    bool accepted = false;
    bool placeholder_rule = false;
    if (n0 >= roles && n1 >= roles && n2 >= roles) {
        accepted = true;
    } else if (version == 5 && n0 == 20 && n1 == 20 && n2 == 20) {
        accepted = true;  // qt5ct "old format": PlaceholderText from the active Text
        placeholder_rule = true;
    }
    if (!accepted) {
        q.reason = "color scheme rejected: entry counts " + std::to_string(q.raw_text[0].size()) + "/" +
                   std::to_string(q.raw_text[1].size()) + "/" + std::to_string(q.raw_text[2].size()) +
                   " (active/inactive/disabled), " + name + " needs " +
                   (version == 5 ? "21 (or exactly 20)" : "22 (or exactly 21)") + " in every group";
        return q;
    }

    q.accepted = true;
    q.uses_default = false;
    q.reason.clear();
    for (int g = 0; g < 3; ++g) {
        for (std::size_t r = 0; r < static_cast<std::size_t>(kQtRoleCount); ++r)
            q.colors[g][r] = r < lists[g].size() && r < roles ? std::optional<Rgba>(lists[g][r]) : std::nullopt;
    }
    if (placeholder_rule) {
        Rgba ph = lists[0][static_cast<std::size_t>(Role::Text)];
        ph.a = 128;
        for (int g = 0; g < 3; ++g) q.colors[g][static_cast<std::size_t>(Role::PlaceholderText)] = ph;
    }
    return q;
}

}  // namespace detail
}  // namespace desktop_theme
