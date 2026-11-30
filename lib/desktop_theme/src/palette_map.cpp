// SPDX-License-Identifier: MIT
// Raw theme data → common palette (THEMING_PLAN.md §9.2) and the derivation
// rules for missing roles (§9.3).

#include "internal.h"

#include <algorithm>
#include <initializer_list>

namespace desktop_theme {
namespace detail {

namespace {

constexpr Group kGroups[] = {Group::Active, Group::Inactive, Group::Disabled};

std::string lower_group(Group g) { return lower(group_name(g)); }

}  // namespace

// ---------------------------------------------------------------------------
// Qt

void map_qt(const QtThemeData& qt, Palette& p) {
    const std::string prefix = qt.version == 5 ? "qt5." : "qt6.";
    for (Group g : kGroups)
        for (int r = 0; r < kQtRoleCount; ++r) {
            const auto& c = qt.colors[static_cast<int>(g)][r];
            if (!c) continue;
            p.set(g, static_cast<Role>(r), *c, qt.uses_default ? Origin::Default : Origin::Theme,
                  prefix + lower_group(g) + "." + role_name(static_cast<Role>(r)));
        }
}

// ---------------------------------------------------------------------------
// GTK3

namespace {

// A descriptor: container nodes, then the widget's own nodes, outside in. States
// are added per group: Inactive → :backdrop on every node (GTK sets it on all
// widgets of an unfocused window), Disabled → :disabled on the widget's nodes
// (GTK propagates insensitivity to children, not to the containers). The matcher
// adds :dir(ltr) to every node.
std::string descriptor(std::initializer_list<const char*> containers, std::initializer_list<const char*> widget,
                       Group g) {
    std::string out;
    auto add = [&](const char* node, bool is_widget) {
        if (!out.empty()) out += " > ";
        out += node;
        if (g == Group::Inactive) out += ":backdrop";
        if (g == Group::Disabled && is_widget) out += ":disabled";
    };
    for (const char* n : containers) add(n, false);
    for (const char* n : widget) add(n, true);
    return out;
}

class Gtk3Mapper {
public:
    Gtk3Mapper(Gtk3ThemeData& d, Palette& p) : d_(d), p_(p) {}

    // Try widget lookups, then defines, in order; the first resolved value wins.
    struct Src {
        enum class Kind { Widget, Define } kind;
        std::string a;     // descriptor or define name
        std::string prop;  // widget property
    };

    void set(Group g, Role r, const std::vector<Src>& srcs) {
        for (const Src& s : srcs) {
            if (s.kind == Src::Kind::Widget) {
                const auto c = computed(s.a, s.prop);
                if (c.value) {
                    // GTK's initial values and a built-in theme's fixed table: toolkit defaults.
                    const bool deflt = c.initial || c.from.rfind("builtin[", 0) == 0;
                    p_.set(g, r, *c.value, deflt ? Origin::Default : Origin::Theme,
                           "gtk3.widget[" + s.a + "]." + s.prop + " ← " + c.from);
                    return;
                }
            } else if (auto v = d_.color(s.a)) {
                p_.set(g, r, *v, d_.builtin ? Origin::Default : Origin::Theme, "gtk3.@" + s.a);
                return;
            }
        }
    }

private:
    Gtk3ThemeData::Computed computed(const std::string& desc, const std::string& prop) {
        const std::string key = desc + "|" + prop;
        for (const auto& kv : d_.computed)
            if (kv.first == key) return kv.second;
        auto c = d_.widget_color(desc, prop);
        d_.computed.emplace_back(key, c);
        return c;
    }

    Gtk3ThemeData& d_;
    Palette& p_;
};

using Src = Gtk3Mapper::Src;

Src W(const std::string& desc, const char* prop) { return Src{Src::Kind::Widget, desc, prop}; }
Src D(const char* name) { return Src{Src::Kind::Define, name, ""}; }

}  // namespace

void map_gtk3(Gtk3ThemeData& d, Palette& p) {
    Gtk3Mapper m(d, p);
    const char* bg = "background-color";
    const char* fg = "color";
    for (Group g : kGroups) {
        const bool act = g == Group::Active, ina = g == Group::Inactive;
        auto pick = [&](const char* active, const char* inactive, const char* disabled) {
            return act ? active : ina ? inactive : disabled;
        };
        // The widget paths of real GTK 3.24 widgets (tools/oracle, §16 V7): a window
        // with a vertical box; text view and scrollbar inside a scrolled window; a
        // classic (non-overlay) scrollbar, as FLTK draws one; a popup menu window.
        const char* W0 = "window.background";
        const char* BOX = "box.vertical";
        const char* SW = "scrolledwindow";
        const std::string win = descriptor({}, {W0}, g);
        const std::string tv = descriptor({W0, BOX, SW}, {"textview.view", "text"}, g);
        const std::string sel = descriptor({W0, BOX, SW}, {"textview.view", "text", "selection:focus"}, g);
        const std::string tvsel = descriptor({W0, BOX, SW}, {"textview.view", "text:selected"}, g);
        const std::string button = descriptor({W0, BOX}, {"button.text-button"}, g);
        const std::string button_focus = descriptor({W0, BOX}, {"button.text-button:focus"}, g);
        const std::string link = descriptor({W0, BOX}, {"label", "link:link"}, g);
        const std::string visited = descriptor({W0, BOX}, {"label", "link:visited"}, g);
        const std::string tip = descriptor({}, {"tooltip.background"}, g);
        const std::string tip_label = descriptor({"tooltip.background", "box.horizontal"}, {"label"}, g);
        const std::string menu = descriptor({"window.background.popup"}, {"menu"}, g);
        const std::string menuitem = descriptor({"window.background.popup"}, {"menu", "menuitem"}, g);
        const std::string menuhover = descriptor({"window.background.popup"}, {"menu", "menuitem:hover"}, g);
        const std::string menubar = descriptor({W0, BOX}, {"menubar"}, g);
        const std::string menubar_item = descriptor({W0, BOX}, {"menubar", "menuitem"}, g);
        const std::string trough =
            descriptor({W0, BOX, SW}, {"scrollbar.vertical.right", "contents", "trough"}, g);
        const std::string slider =
            descriptor({W0, BOX, SW}, {"scrollbar.vertical.right", "contents", "trough", "slider"}, g);

        m.set(g, Role::Window, {W(win, bg), D(pick("theme_bg_color", "theme_unfocused_bg_color", "insensitive_bg_color")),
                                D(pick("bg_color", "theme_bg_color", "theme_bg_color"))});
        m.set(g, Role::WindowText,
              {W(win, fg), D(pick("theme_fg_color", "theme_unfocused_fg_color", "insensitive_fg_color")),
               D(pick("fg_color", "theme_fg_color", "unfocused_insensitive_color"))});
        m.set(g, Role::Base, {W(tv, bg), D(pick("theme_base_color", "theme_unfocused_base_color", "insensitive_base_color")),
                              D(pick("base_color", "theme_base_color", "theme_base_color"))});
        m.set(g, Role::Text, {W(tv, fg), D(pick("theme_text_color", "theme_unfocused_text_color", "insensitive_fg_color")),
                              D(pick("text_color", "theme_text_color", "unfocused_insensitive_color"))});
        m.set(g, Role::Button, {W(button, bg)});
        m.set(g, Role::ButtonText, {W(button, fg)});
        m.set(g, Role::Highlight,
              {W(sel, bg), W(tvsel, bg),
               D(pick("theme_selected_bg_color", "theme_unfocused_selected_bg_color", "theme_selected_bg_color")),
               D("selected_bg_color")});
        m.set(g, Role::HighlightedText,
              {W(sel, fg), W(tvsel, fg),
               D(pick("theme_selected_fg_color", "theme_unfocused_selected_fg_color", "theme_selected_fg_color")),
               D("selected_fg_color")});
        m.set(g, Role::Link, {W(link, fg), D("link_color")});
        m.set(g, Role::LinkVisited, {W(visited, fg), D("visited_link_color")});
        m.set(g, Role::ToolTipBase, {W(tip, bg), D("theme_tooltip_bg_color"), D("tooltip_bg_color")});
        m.set(g, Role::ToolTipText, {W(tip_label, fg), D("theme_tooltip_fg_color"), D("tooltip_fg_color")});
        m.set(g, Role::Accent, {D("accent_bg_color"), D("accent_color")});
        m.set(g, Role::Menu, {W(menu, bg)});
        m.set(g, Role::MenuText, {W(menuitem, fg)});
        m.set(g, Role::MenuHighlight, {W(menuhover, bg)});
        m.set(g, Role::MenuHighlightedText, {W(menuhover, fg)});
        m.set(g, Role::MenuBar, {W(menubar, bg)});
        m.set(g, Role::MenuBarText, {W(menubar_item, fg)});
        m.set(g, Role::Border, {W(button, "border-color"), D("borders_color"), D("border_color")});
        m.set(g, Role::Focus, {W(button_focus, "outline-color"), D("focus_color")});
        m.set(g, Role::ScrollbarTrough, {W(trough, bg)});
        m.set(g, Role::ScrollbarSlider, {W(slider, bg)});
        m.set(g, Role::TooltipBorder, {W(tip, "border-color")});
    }
}

// ---------------------------------------------------------------------------
// GTK2

void map_gtk2(const Gtk2ThemeData& d, Palette& p) {
    auto style = [&](const char* key) -> const Gtk2Style* {
        auto it = d.class_styles.find(key);
        return it == d.class_styles.end() ? nullptr : &it->second;
    };
    auto set = [&](Group g, Role r, const char* key, Gtk2Kind k, Gtk2State s) {
        const Gtk2Style* st = style(key);
        if (!st || p.has(g, r)) return;
        const auto& v = st->color(k, s);
        if (v && v->value)
            p.set(g, r, *v->value, v->builtin ? Origin::Default : Origin::Theme,
                  std::string("gtk2.class[") + key + "]." + gtk2_kind_name(k) + "[" + gtk2_state_name(s) + "]");
    };
    auto prop = [&](Group g, Role r, const char* key, const char* name) {
        const Gtk2Style* st = style(key);
        if (!st || p.has(g, r)) return;
        auto it = st->properties.find(name);
        if (it != st->properties.end() && it->second.value)
            p.set(g, r, *it->second.value, it->second.builtin ? Origin::Default : Origin::Theme, std::string("gtk2.class[") + key + "]." + name);
    };
    using K = Gtk2Kind;
    using S = Gtk2State;
    for (Group g : kGroups) {
        const S n = g == Group::Disabled ? S::Insensitive : S::Normal;
        set(g, Role::Window, "GtkWindow", K::Bg, n);
        set(g, Role::WindowText, "GtkWindow", K::Fg, n);
        set(g, Role::Base, "GtkTextView", K::Base, n);
        set(g, Role::Text, "GtkTextView", K::Text, n);
        set(g, Role::Button, "GtkButton", K::Bg, n);
        set(g, Role::ButtonText, "GtkButton", K::Fg, n);
        if (g == Group::Disabled) continue;  // the rest: copied / derived for Disabled
        const S selected = g == Group::Inactive ? S::Active : S::Selected;  // GTK2's unfocused selection
        set(g, Role::Highlight, "GtkTextView", K::Base, selected);
        set(g, Role::HighlightedText, "GtkTextView", K::Text, selected);
        prop(g, Role::AlternateBase, "GtkTreeView", "GtkTreeView::odd-row-color");
        prop(g, Role::Link, "GtkWindow", "GtkWidget::link-color");
        prop(g, Role::LinkVisited, "GtkWindow", "GtkWidget::visited-link-color");
        set(g, Role::ToolTipBase, "gtk-tooltip", K::Bg, S::Normal);
        set(g, Role::ToolTipText, "gtk-tooltip.GtkLabel", K::Fg, S::Normal);
        set(g, Role::Menu, "GtkMenu", K::Bg, S::Normal);
        set(g, Role::MenuText, "GtkMenuItem", K::Fg, S::Normal);
        set(g, Role::MenuHighlight, "GtkMenuItem", K::Bg, S::Prelight);
        set(g, Role::MenuHighlightedText, "GtkMenuItem", K::Fg, S::Prelight);
        set(g, Role::MenuBar, "GtkMenuBar", K::Bg, S::Normal);
        set(g, Role::MenuBarText, "GtkMenuBar.GtkMenuItem", K::Fg, S::Normal);
        set(g, Role::ScrollbarTrough, "GtkScrollbar", K::Bg, S::Active);
        set(g, Role::ScrollbarSlider, "GtkScrollbar", K::Bg, S::Normal);
    }
    // GTK2's own bevel colors (gtkstyle.c): light = shade(1.3, bg), dark = shade(0.7, bg),
    // mid = their average; from the button's bg (else the window's).
    for (Group g : kGroups) {
        auto base = p.get(g, Role::Button);
        if (!base) base = p.get(g, Role::Window);
        if (!base) continue;
        const Rgbd b = to_rgbd(*base);
        const Rgbd l = gtk2_shade(b, 1.3), dk = gtk2_shade(b, 0.7);
        const Rgbd mid = gtk2_average(l, dk);
        const std::string from = "gtk2 bevel rule from " + std::string(p.has(g, Role::Button) ? "Button" : "Window");
        if (!p.has(g, Role::Light)) p.set(g, Role::Light, to_rgba(l), Origin::Derived, from + " (shade 1.3)");
        if (!p.has(g, Role::Dark)) p.set(g, Role::Dark, to_rgba(dk), Origin::Derived, from + " (shade 0.7)");
        if (!p.has(g, Role::Mid)) p.set(g, Role::Mid, to_rgba(mid), Origin::Derived, from + " (average)");
        if (!p.has(g, Role::Shadow)) p.set(g, Role::Shadow, Rgba(0, 0, 0), Origin::Derived, "gtk2 bevel rule");
        if (!p.has(g, Role::Border)) p.set(g, Role::Border, to_rgba(dk), Origin::Derived, "gtk2: Border ← Dark");
    }
}

// ---------------------------------------------------------------------------
// Built-in tables

void map_builtin(const BuiltinTable& t, Palette& p) {
    for (Group g : kGroups)
        for (int r = 0; r < kRoleCount; ++r) {
            const auto& e = t.palette[static_cast<int>(g)][r];
            if (!e.set) continue;
            p.set(g, static_cast<Role>(r),
                  Rgba(static_cast<std::uint8_t>(e.rgba >> 24), static_cast<std::uint8_t>(e.rgba >> 16),
                       static_cast<std::uint8_t>(e.rgba >> 8), static_cast<std::uint8_t>(e.rgba)),
                  Origin::Default, std::string("builtin[") + t.name + "]");
        }
}

// ---------------------------------------------------------------------------
// Derivation (§9.3)

namespace {

class Deriver {
public:
    Deriver(Palette& p, QtVariant v) : p_(p), v_(v) {}

    void derive_group(Group g) {
        auto has = [&](Role r) { return p_.has(g, r); };
        auto get = [&](Role r) { return *p_.get(g, r); };
        auto set = [&](Role r, Rgba c, const std::string& from) {
            if (!has(r)) p_.set(g, r, c, Origin::Derived, from);
        };
        // §9.2 fallbacks: Button ← Window, ButtonText ← WindowText.
        if (has(Role::Window)) set(Role::Button, get(Role::Window), "Button ← Window");
        if (has(Role::WindowText)) set(Role::ButtonText, get(Role::WindowText), "ButtonText ← WindowText");
        // Rule 2: from Button (Qt's qt_palette_from_color / setColorGroup).
        if (has(Role::Button)) {
            const Rgba b = get(Role::Button);
            set(Role::Light, qt_lighter(b, 150, v_), "Light ← lighter(Button, 150)");
            set(Role::Mid, qt_darker(b, 150, v_), "Mid ← darker(Button, 150)");
            set(Role::Dark, qt_darker(b, 200, v_), "Dark ← darker(Button, 200)");
            set(Role::Shadow, Rgba(0, 0, 0), "Shadow ← black");
            if (has(Role::Light)) set(Role::Midlight, qt_mix(b, get(Role::Light)), "Midlight ← mix(Button, Light)");
        }
        // Rule 3.
        if (has(Role::Base) && has(Role::Button))
            set(Role::AlternateBase, qt_mix(get(Role::Base), get(Role::Button)), "AlternateBase ← mix(Base, Button)");
        // Rule 4.
        if (has(Role::Text)) {
            Rgba ph = get(Role::Text);
            ph.a = 0x80;
            set(Role::PlaceholderText, ph, "PlaceholderText ← Text with alpha 0x80");
        }
        // Rule 5.
        if (has(Role::Window)) {
            const bool dark = qt_hsv_value(get(Role::Window)) <= 128;
            set(Role::BrightText, dark ? Rgba(255, 255, 255) : Rgba(0, 0, 0),
                dark ? "BrightText ← white (dark Window)" : "BrightText ← black (light Window)");
        }
        // Rule 6 (not Qt's rule, D12).
        if (has(Role::Highlight)) set(Role::Link, get(Role::Highlight), "Link ← Highlight");
        if (has(Role::Link) && has(Role::Text))
            set(Role::LinkVisited, blend(get(Role::Link), get(Role::Text), 0.3), "LinkVisited ← mix(Link, Text, 0.3)");
        // Rule 8.
        if (has(Role::Highlight)) set(Role::Accent, get(Role::Highlight), "Accent ← Highlight");
        // Rule 9: extra roles (§9.2).
        auto copy = [&](Role to, Role from) {
            if (has(from)) set(to, get(from), std::string(role_name(to)) + " ← " + role_name(from));
        };
        copy(Role::Menu, Role::Window);
        copy(Role::MenuText, Role::WindowText);
        copy(Role::MenuHighlight, Role::Highlight);
        copy(Role::MenuHighlightedText, Role::HighlightedText);
        copy(Role::MenuBar, Role::Window);
        copy(Role::MenuBarText, Role::WindowText);
        copy(Role::Border, Role::Mid);
        copy(Role::Focus, Role::Highlight);
        copy(Role::ScrollbarTrough, Role::Mid);
        copy(Role::ScrollbarSlider, Role::Button);
        copy(Role::TooltipBorder, Role::Dark);
    }

    // Rule 7 (not Qt's rule, D12): disabled text = 50 % blend of the Active text
    // with its Active background.
    void disabled_text() {
        const std::pair<Role, Role> pairs[] = {{Role::WindowText, Role::Window},
                                              {Role::Text, Role::Base},
                                              {Role::ButtonText, Role::Button},
                                              {Role::HighlightedText, Role::Highlight},
                                              {Role::MenuText, Role::Menu},
                                              {Role::MenuBarText, Role::MenuBar}};
        for (const auto& [fg, bgr] : pairs) {
            if (p_.has(Group::Disabled, fg)) continue;
            const auto f = p_.get(Group::Active, fg), b = p_.get(Group::Active, bgr);
            if (!f || !b) continue;
            p_.set(Group::Disabled, fg, blend(*f, *b, 0.5), Origin::Derived,
                   std::string("Disabled ") + role_name(fg) + " ← mix(Active " + role_name(fg) + ", Active " +
                       role_name(bgr) + ", 0.5)");
        }
        if (!p_.has(Group::Disabled, Role::PlaceholderText) && p_.has(Group::Disabled, Role::Text)) {
            Rgba ph = *p_.get(Group::Disabled, Role::Text);
            ph.a = 0x80;
            p_.set(Group::Disabled, Role::PlaceholderText, ph, Origin::Derived,
                   "Disabled PlaceholderText ← Disabled Text with alpha 0x80");
        }
    }

    // Unset roles of `g` ← Active (rule 1 for Inactive; background and other
    // roles for Disabled).
    void copy_from_active(Group g) {
        for (int r = 0; r < kRoleCount; ++r) {
            const Role role = static_cast<Role>(r);
            if (p_.has(g, role) || !p_.has(Group::Active, role)) continue;
            p_.set(g, role, *p_.get(Group::Active, role), Origin::Derived,
                   std::string(group_name(g)) + " " + role_name(role) + " ← Active");
        }
    }

    // Rule 10 (D14): contrast check (Active and Inactive; PlaceholderText exempt).
    // Only derived foregrounds are fixed, and only when the theme does not use the
    // same color combination itself for a pair whose colors it defines.
    void contrast(Group g, std::vector<std::string>& warnings) {
        const std::pair<Role, Role> pairs[] = {
            {Role::WindowText, Role::Window},     {Role::Text, Role::Base},
            {Role::ButtonText, Role::Button},     {Role::HighlightedText, Role::Highlight},
            {Role::ToolTipText, Role::ToolTipBase}, {Role::MenuText, Role::Menu},
            {Role::MenuHighlightedText, Role::MenuHighlight}, {Role::MenuBarText, Role::MenuBar}};
        auto opaque = [](Rgba f, Rgba b) {
            const Rgba bo = flatten(b, Rgba(255, 255, 255));
            return std::make_pair(flatten(f, bo), bo);
        };
        std::vector<std::pair<Rgba, Rgba>> theme_combos;
        for (const auto& [fg, bgr] : pairs) {
            const auto f = p_.get(g, fg), b = p_.get(g, bgr);
            if (f && b && p_.entry(g, fg).origin != Origin::Derived && p_.entry(g, bgr).origin != Origin::Derived)
                theme_combos.push_back(opaque(*f, *b));
        }
        for (const auto& [fg, bgr] : pairs) {
            const auto f = p_.get(g, fg), b = p_.get(g, bgr);
            if (!f || !b) continue;
            if (p_.entry(g, fg).origin != Origin::Derived) continue;  // theme / fixed-table colors are kept
            const auto [fo, bo] = opaque(*f, *b);
            if (contrast_ratio(fo, bo) >= 3.0) continue;
            if (std::find(theme_combos.begin(), theme_combos.end(), std::make_pair(fo, bo)) != theme_combos.end())
                continue;  // the theme uses this combination itself
            const Rgba white(255, 255, 255), black(0, 0, 0);
            const Rgba repl = contrast_ratio(white, bo) >= contrast_ratio(black, bo) ? white : black;
            warnings.push_back(std::string("palette: low contrast ") + group_name(g) + " " + role_name(fg) + " " +
                               to_hex_rgb(fo) + " on " + role_name(bgr) + " " + to_hex_rgb(bo) + ", replaced by " +
                               to_hex_rgb(repl));
            p_.set(g, fg, repl, Origin::Derived,
                   std::string("contrast fix (was ") + to_hex(*f) + " from " + p_.entry(g, fg).from + ")");
        }
    }

private:
    Palette& p_;
    QtVariant v_;
};

}  // namespace

void derive(Palette& p, QtVariant variant, std::vector<std::string>& warnings) {
    Deriver d(p, variant);
    d.derive_group(Group::Active);
    d.derive_group(Group::Inactive);  // from the theme's own Inactive values, if any
    d.copy_from_active(Group::Inactive);
    d.derive_group(Group::Disabled);
    d.disabled_text();
    d.copy_from_active(Group::Disabled);
    d.contrast(Group::Active, warnings);
    d.contrast(Group::Inactive, warnings);
}

}  // namespace detail
}  // namespace desktop_theme
