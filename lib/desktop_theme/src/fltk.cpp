// SPDX-License-Identifier: MIT
// desktop_theme FLTK adapter (THEMING_PLAN.md §10). Written against FLTK 1.4.5; the
// widget default colors below were read from the installed library.

#include "desktop_theme/fltk.h"

#include <FL/Fl.H>
#include <FL/Fl_Browser_.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Check_Button.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Input_.H>
#include <FL/Fl_Light_Button.H>
#include <FL/Fl_Menu_.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Progress.H>
#include <FL/Fl_Round_Button.H>
#include <FL/Fl_Scrollbar.H>
#include <FL/Fl_Slider.H>
#include <FL/Fl_Tabs.H>
#include <FL/Fl_Text_Display.H>
#include <FL/Fl_Tooltip.H>
#include <FL/Fl_Tree.H>
#include <FL/Fl_Window.H>
#include <FL/Fl_Box.H>

#include <cctype>
#include <cstdlib>
#include <cstring>

namespace desktop_theme {

namespace detail {
bool x11_resource_set(const char* key1, const char* key2, bool window_class_key);  // fltk_x11.cpp
}

namespace {

// ---------------------------------------------------------------------------
// Colors

Rgba blend_over(Rgba c, Rgba over) { return c.a == 255 ? c : flatten(c, flatten(over, Rgba(255, 255, 255))); }

// The role a color is drawn on (for flattening); Window for backgrounds.
Role drawn_on(Role r) {
    switch (r) {
    case Role::WindowText:
    case Role::BrightText: return Role::Window;
    case Role::ButtonText:
    case Role::Focus: return Role::Button;
    case Role::Text:
    case Role::PlaceholderText:
    case Role::Link:
    case Role::LinkVisited: return Role::Base;
    case Role::HighlightedText: return Role::Highlight;
    case Role::ToolTipText: return Role::ToolTipBase;
    case Role::MenuText: return Role::Menu;
    case Role::MenuHighlightedText: return Role::MenuHighlight;
    case Role::MenuBarText: return Role::MenuBar;
    default: return Role::Window;
    }
}

bool is_text_role(Role r) { return drawn_on(r) != Role::Window || r == Role::WindowText || r == Role::BrightText; }

std::optional<Rgba> flat(const Palette& p, Group g, Role r, int depth = 0) {
    const auto c = p.get(g, r);
    if (!c) return std::nullopt;
    if (r == Role::Window || depth > 4) return blend_over(*c, Rgba(255, 255, 255));
    const auto under = flat(p, g, drawn_on(r), depth + 1);
    return blend_over(*c, under ? *under : Rgba(255, 255, 255));
}

Fl_Color fl_of(Rgba c) { return fl_rgb_color(c.r, c.g, c.b); }

// ---------------------------------------------------------------------------
// The user's own choices (§10.2.2 step 1)

struct UserOverrides {
    bool bg = false, fg = false, bg2 = false;  // -bg / -fg / -bg2 or X resources
    bool selection = false;                    // X resource Text.selectBackground
    bool scheme = false;                       // -scheme, FLTK_SCHEME or X resource fltk.scheme
};

struct State {
    bool active = false;  // a theme was applied by prepare() / apply_global()
    UserOverrides user;
    ApplyOptions options;
    Fl_Color highlight = FL_SELECTION_COLOR;
    bool background_set = false;
};

State& state() {
    static State s;
    return s;
}

// fl_match() from FLTK's Fl_arg.cxx: `a` is a prefix of `s`, at least `atleast` long.
bool fl_match(const char* a, const char* s, int atleast = 1) {
    const char* b = s;
    while (*a && (*a == *b || std::tolower(static_cast<unsigned char>(*a)) == *b)) {
        ++a;
        ++b;
    }
    return !*a && b >= s + atleast;
}

// Scans argv like Fl::args() / Fl::arg() (FLTK 1.4): stops at the first word that is
// not an FLTK option. Returns the -display value, if any.
const char* scan_args(int argc, char** argv, UserOverrides& u) {
    const char* display = nullptr;
    for (int i = 1; i < argc;) {
        const char* s = argv[i];
        if (!s) {
            ++i;
            continue;
        }
        if (s[0] != '-' || s[1] == '-' || !s[1]) break;  // not an option, "--" or "-"
        ++s;
        // Minimum lengths as in FLTK 1.4's option help: -i[conic] -k[bd] -nok[bd] -dn[d]
        // -nod[nd] -to[oltips] -not[ooltips] -g[eometry] -di[splay] -ti[tle] -na[me] …
        if (fl_match(s, "iconic") || fl_match(s, "kbd") || fl_match(s, "nokbd", 3) || fl_match(s, "dnd", 2) ||
            fl_match(s, "nodnd", 3) || fl_match(s, "tooltips", 2) || fl_match(s, "notooltips", 3)) {
            ++i;
            continue;
        }
        if (i >= argc - 1 || !argv[i + 1]) break;  // the rest need a value
        const char* v = argv[i + 1];
        if (fl_match(s, "geometry") || fl_match(s, "title", 2) || fl_match(s, "name", 2)) {
        } else if (fl_match(s, "display", 2)) {
            display = v;
        } else if (fl_match(s, "bg2", 3) || fl_match(s, "background2", 3)) {
            u.bg2 = true;
        } else if (fl_match(s, "bg", 2) || fl_match(s, "background", 2)) {
            u.bg = true;
        } else if (fl_match(s, "fg", 2) || fl_match(s, "foreground", 2)) {
            u.fg = true;
        } else if (fl_match(s, "scheme", 1)) {
            u.scheme = true;
        } else {
            break;
        }
        i += 2;
    }
    return display;
}

// X resources, read with the same keys as FLTK's Fl::get_system_colors() (X11 only).
void scan_x_resources(UserOverrides& u, bool colors, bool scheme) {
    using detail::x11_resource_set;
    if (colors) {
        if (x11_resource_set("Text", "background", false)) u.bg2 = true;
        if (x11_resource_set("fltk", "foreground", true)) u.fg = true;
        if (x11_resource_set("fltk", "background", true)) u.bg = true;
        if (x11_resource_set("Text", "selectBackground", false)) u.selection = true;
    }
    if (scheme && x11_resource_set("fltk", "scheme", false)) u.scheme = true;
}

void apply_colors(const ThemeData& t) {
    State& st = state();
    const Palette& p = t.palette;
    const Group a = Group::Active;
    auto rgb = [&](Group g, Role r) { return flat(p, g, r); };
    if (auto c = rgb(a, Role::Base); c && !st.user.bg2) Fl::background2(c->r, c->g, c->b);
    if (auto c = rgb(a, Role::WindowText); c && !st.user.fg) Fl::foreground(c->r, c->g, c->b);
    if (auto c = rgb(a, Role::Window); c && !st.user.bg) {
        Fl::background(c->r, c->g, c->b);
        st.background_set = true;
    }
    if (auto c = rgb(Group::Disabled, Role::WindowText)) Fl::set_color(FL_INACTIVE_COLOR, fl_of(*c));
    if (auto c = rgb(a, Role::ToolTipBase)) Fl_Tooltip::color(fl_of(*c));
    if (auto c = rgb(a, Role::ToolTipText)) Fl_Tooltip::textcolor(fl_of(*c));
    if (auto c = rgb(a, Role::Highlight)) {
        st.highlight = fl_of(*c);
        if (!st.user.selection) Fl::set_color(FL_SELECTION_COLOR, st.highlight);
    }
    st.active = true;
}

void redraw_windows() {
    for (Fl_Window* w = Fl::first_window(); w; w = Fl::next_window(w)) w->redraw();
}

// ---------------------------------------------------------------------------
// Widgets (§10.3)

class WidgetApplier {
public:
    WidgetApplier(const ThemeData& t, const WidgetOptions& o) : p_(t.palette), o_(o) {}

    void apply(Fl_Widget* w) {
        one(w);
        if (!o_.recursive) return;
        if (Fl_Group* g = w->as_group())
            for (int i = 0; i < g->children(); ++i) apply(g->child(i));
    }

private:
    // The value for `role`, or nullopt if the palette lacks it.
    std::optional<Fl_Color> c(Role r) const {
        const auto v = flat(p_, o_.group, r);
        return v ? std::optional<Fl_Color>(fl_of(*v)) : std::nullopt;
    }
    // Sets a property if it still holds FLTK's default (or always with override_custom).
    template <class Get, class Set>
    void set(Get get, Set set_fn, Fl_Color fltk_default, Role r) const {
        const auto v = c(r);
        if (!v) return;
        if (o_.override_custom || get() == fltk_default) set_fn(*v);
    }

#define DT_SET(obj, prop, def, role) \
    set([&] { return (obj)->prop(); }, [&](Fl_Color x) { (obj)->prop(x); }, (def), (role))

    void one(Fl_Widget* w) const {
        // FLTK 1.4.5 defaults (read from the library): FL_BACKGROUND2_COLOR (7) for text
        // areas, FL_BACKGROUND_COLOR (49) for the rest, FL_FOREGROUND_COLOR (0) for text,
        // FL_SELECTION_COLOR (15), the scrollbar trough FL_DARK2 (45), Fl_Light_Button's
        // light FL_YELLOW, the line-number background 53.
        if (auto* td = dynamic_cast<Fl_Text_Display*>(w)) {
            DT_SET(td, color, FL_BACKGROUND2_COLOR, Role::Base);
            DT_SET(td, textcolor, FL_FOREGROUND_COLOR, Role::Text);
            DT_SET(td, selection_color, FL_SELECTION_COLOR, Role::Highlight);
            DT_SET(td, cursor_color, FL_FOREGROUND_COLOR, Role::Text);
            DT_SET(td, linenumber_bgcolor, Fl_Color(53), Role::Window);
            DT_SET(td, linenumber_fgcolor, FL_INACTIVE_COLOR, Role::PlaceholderText);
            DT_SET(td, labelcolor, FL_FOREGROUND_COLOR, Role::WindowText);
        } else if (auto* in = dynamic_cast<Fl_Input_*>(w)) {
            DT_SET(in, color, FL_BACKGROUND2_COLOR, Role::Base);
            DT_SET(in, textcolor, FL_FOREGROUND_COLOR, Role::Text);
            DT_SET(in, selection_color, FL_SELECTION_COLOR, Role::Highlight);
            DT_SET(in, cursor_color, FL_FOREGROUND_COLOR, Role::Text);
            DT_SET(in, labelcolor, FL_FOREGROUND_COLOR, Role::WindowText);
        } else if (auto* br = dynamic_cast<Fl_Browser_*>(w)) {
            DT_SET(br, color, FL_BACKGROUND2_COLOR, Role::Base);
            DT_SET(br, textcolor, FL_FOREGROUND_COLOR, Role::Text);
            DT_SET(br, selection_color, FL_SELECTION_COLOR, Role::Highlight);
            DT_SET(br, labelcolor, FL_FOREGROUND_COLOR, Role::WindowText);
        } else if (auto* tr = dynamic_cast<Fl_Tree*>(w)) {
            DT_SET(tr, color, FL_BACKGROUND2_COLOR, Role::Base);
            DT_SET(tr, item_labelfgcolor, FL_FOREGROUND_COLOR, Role::Text);
            DT_SET(tr, selection_color, FL_SELECTION_COLOR, Role::Highlight);
            DT_SET(tr, labelcolor, FL_FOREGROUND_COLOR, Role::WindowText);
        } else if (auto* mb = dynamic_cast<Fl_Menu_Bar*>(w)) {  // also Fl_Sys_Menu_Bar
            // Its popup menus use the same colors as the bar.
            DT_SET(mb, color, FL_BACKGROUND_COLOR, Role::MenuBar);
            DT_SET(mb, textcolor, FL_FOREGROUND_COLOR, Role::MenuBarText);
            DT_SET(mb, selection_color, FL_SELECTION_COLOR, Role::MenuHighlight);
        } else if (auto* m = dynamic_cast<Fl_Menu_*>(w)) {  // Fl_Choice, Fl_Menu_Button, …
            DT_SET(m, color, FL_BACKGROUND_COLOR, Role::Button);
            DT_SET(m, textcolor, FL_FOREGROUND_COLOR, Role::ButtonText);
            DT_SET(m, selection_color, FL_SELECTION_COLOR, Role::MenuHighlight);
            DT_SET(m, labelcolor, FL_FOREGROUND_COLOR, Role::WindowText);
        } else if (dynamic_cast<Fl_Check_Button*>(w) || dynamic_cast<Fl_Round_Button*>(w)) {
            DT_SET(w, color, FL_BACKGROUND_COLOR, Role::Window);
            DT_SET(w, labelcolor, FL_FOREGROUND_COLOR, Role::WindowText);
            DT_SET(w, selection_color, FL_FOREGROUND_COLOR, Role::Highlight);  // the check mark
        } else if (dynamic_cast<Fl_Light_Button*>(w)) {
            DT_SET(w, color, FL_BACKGROUND_COLOR, Role::Button);
            DT_SET(w, labelcolor, FL_FOREGROUND_COLOR, Role::ButtonText);
            DT_SET(w, selection_color, FL_YELLOW, Role::Highlight);  // the light
        } else if (dynamic_cast<Fl_Button*>(w)) {
            DT_SET(w, color, FL_BACKGROUND_COLOR, Role::Button);
            DT_SET(w, labelcolor, FL_FOREGROUND_COLOR, Role::ButtonText);
            DT_SET(w, selection_color, FL_BACKGROUND_COLOR, Role::Mid);  // pressed
        } else if (auto* sl = dynamic_cast<Fl_Slider*>(w)) {  // also Fl_Scrollbar, Fl_Value_Slider
            // color(): the trough; selection_color(): the knob (and a scrollbar's arrow
            // buttons); labelcolor(): the arrows (V6). Scrollbars default to FL_DARK2.
            DT_SET(sl, color, dynamic_cast<Fl_Scrollbar*>(w) ? FL_DARK2 : FL_BACKGROUND_COLOR, Role::ScrollbarTrough);
            DT_SET(sl, selection_color, FL_BACKGROUND_COLOR, Role::ScrollbarSlider);
            DT_SET(sl, labelcolor, FL_FOREGROUND_COLOR, Role::WindowText);
        } else if (auto* pr = dynamic_cast<Fl_Progress*>(w)) {
            DT_SET(pr, color, FL_BACKGROUND2_COLOR, Role::Base);
            DT_SET(pr, selection_color, FL_YELLOW, Role::Highlight);
        } else if (auto* tabs = dynamic_cast<Fl_Tabs*>(w)) {
            DT_SET(tabs, color, FL_BACKGROUND_COLOR, Role::Window);
            DT_SET(tabs, selection_color, FL_BACKGROUND_COLOR, Role::Window);
            DT_SET(tabs, labelcolor, FL_FOREGROUND_COLOR, Role::WindowText);
        } else if (w->as_group() || dynamic_cast<Fl_Box*>(w)) {  // Fl_Group, Fl_Window, Fl_Box
            DT_SET(w, color, FL_BACKGROUND_COLOR, Role::Window);
            DT_SET(w, labelcolor, FL_FOREGROUND_COLOR, Role::WindowText);
        }
    }
#undef DT_SET

    const Palette& p_;
    const WidgetOptions& o_;
};

}  // namespace

// ---------------------------------------------------------------------------
// Public API

Fl_Color to_fl(Rgba c, Rgba over) { return fl_of(blend_over(c, over)); }

Fl_Color color(const ThemeData& t, Group g, Role r) {
    if (const auto v = flat(t.palette, g, r)) return fl_of(*v);
    return is_text_role(r) ? FL_FOREGROUND_COLOR : FL_BACKGROUND_COLOR;
}

Fl_Color color(const ThemeData& t, std::string_view key, Fl_Color fallback) {
    const auto v = t.lookup(key);
    if (!v) return fallback;
    const auto window = flat(t.palette, Group::Active, Role::Window);
    return fl_of(blend_over(*v, window ? *window : Rgba(255, 255, 255)));
}

void prepare(const ThemeData& t, int argc, char** argv, const ApplyOptions& opt) {
    State& st = state();
    st.options = opt;
    st.user = UserOverrides{};
    UserOverrides scanned;
    const char* display = scan_args(argc, argv, scanned);
    if (opt.respect_command_line) {
        st.user.bg = scanned.bg;
        st.user.fg = scanned.fg;
        st.user.bg2 = scanned.bg2;
        st.user.scheme = scanned.scheme;
    }
    if (opt.respect_fltk_scheme) {
        const char* env = std::getenv("FLTK_SCHEME");
        if (env && *env) st.user.scheme = true;
    }
    if (t.source == Source::None) return;  // nothing to apply
    // FLTK would honor -display when it opens the display; do the same before reading
    // the X resources (which opens it).
    if (display) Fl::display(display);
    if (opt.respect_x_resources || opt.respect_fltk_scheme)
        scan_x_resources(st.user, opt.respect_x_resources, opt.respect_fltk_scheme);
    apply_colors(t);
    if (opt.set_scheme && !st.user.scheme && !t.scheme_hint.empty()) Fl::scheme(t.scheme_hint.c_str());
}

void finish() {
    State& st = state();
    if (!st.active) return;
    // Fl_Window::show(argc, argv) has just reset FL_SELECTION_COLOR (§10.2.1).
    if (!st.user.selection) Fl::set_color(FL_SELECTION_COLOR, st.highlight);
    // "plastic" builds its texture from the background when it loads.
    if (st.background_set && Fl::is_scheme("plastic")) Fl::reload_scheme();
    redraw_windows();
}

void show(Fl_Window* window, int argc, char** argv, const ThemeData& t, const ApplyOptions& opt) {
    prepare(t, argc, argv, opt);
    window->show(argc, argv);
    finish();
}

void apply_global(const ThemeData& t) {
    if (t.source == Source::None) return;
    apply_colors(t);
    finish();
}

void apply_to(Fl_Widget* w, const ThemeData& t, const WidgetOptions& opt) {
    if (!w || t.source == Source::None) return;
    WidgetApplier(t, opt).apply(w);
}

void apply_all(const ThemeData& t, const WidgetOptions& opt) {
    if (t.source == Source::None) return;
    apply_global(t);
    for (Fl_Window* w = Fl::first_window(); w; w = Fl::next_window(w)) apply_to(w, t, opt);
    redraw_windows();
}

}  // namespace desktop_theme
