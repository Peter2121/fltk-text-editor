// desktop_theme — follow the desktop Qt / GTK color theme in FLTK applications.
// SPDX-License-Identifier: MIT
//
// Core API: find and read the current Qt (qt5ct / qt6ct) or GTK (2 / 3) theme
// and build a common palette from it. No FLTK dependency.

#ifndef DESKTOP_THEME_THEME_H
#define DESKTOP_THEME_THEME_H

#include "desktop_theme/color.h"

#include <array>
#include <functional>
#include <iosfwd>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace desktop_theme {

// ---------------------------------------------------------------------------
// Modes and sources

enum class Mode { Auto, Qt, Qt5, Qt6, Gtk, Gtk2, Gtk3, None };

// Case-insensitive, surrounding whitespace ignored; "" → Auto. nullopt if unknown.
std::optional<Mode> parse_mode(std::string_view s);
const char* mode_name(Mode m);

enum class Source {
    None,         // nothing applied
    Qt5ct,        // qt5ct custom palette
    Qt6ct,        // qt6ct custom palette
    QtDefault5,   // Qt's default palette (forced Qt5 mode)
    QtDefault6,   // Qt's default palette (forced Qt / Qt6 mode)
    Gtk3,         // GTK3 theme read from CSS files
    Gtk3Builtin,  // GTK3 built-in theme (Adwaita, HighContrast, …): fixed table
    Gtk2,         // GTK2 theme read from gtkrc files
    Gtk2Default,  // GTK2 built-in default style: fixed table
};
const char* source_name(Source s);

// ---------------------------------------------------------------------------
// Common palette (THEMING_PLAN.md §9)

enum class Group { Active, Inactive, Disabled };
constexpr int kGroupCount = 3;

enum class Role {
    // The 22 Qt roles, in QPalette::ColorRole order.
    WindowText, Button, Light, Midlight, Dark, Mid, Text, BrightText, ButtonText, Base, Window,
    Shadow, Highlight, HighlightedText, Link, LinkVisited, AlternateBase, NoRole, ToolTipBase,
    ToolTipText, PlaceholderText, Accent,
    // Extra roles.
    Menu, MenuText, MenuHighlight, MenuHighlightedText, MenuBar, MenuBarText, Border, Focus,
    ScrollbarTrough, ScrollbarSlider, TooltipBorder,
    Count
};
constexpr int kRoleCount = static_cast<int>(Role::Count);
constexpr int kQtRoleCount = 22;  // WindowText … Accent

const char* group_name(Group g);
const char* role_name(Role r);
std::optional<Group> parse_group(std::string_view s);
std::optional<Role> parse_role(std::string_view s);

// Where a value came from.
enum class Origin {
    Theme,    // read from a theme or config file
    Derived,  // computed by the derivation rules (§9.3)
    Default,  // a toolkit default: built-in fixed table (§9.4), GTK3 CSS initial value
};
const char* origin_name(Origin o);

struct PaletteEntry {
    std::optional<Rgba> color;
    Origin origin = Origin::Theme;
    std::string from;  // provenance, e.g. "qt6.active.Window" or "gtk3.@theme_bg_color"
};

class Palette {
public:
    const PaletteEntry& entry(Group g, Role r) const { return e_[idx(g)][idx(r)]; }
    PaletteEntry& entry(Group g, Role r) { return e_[idx(g)][idx(r)]; }
    std::optional<Rgba> get(Group g, Role r) const { return entry(g, r).color; }
    bool has(Group g, Role r) const { return entry(g, r).color.has_value(); }
    void set(Group g, Role r, Rgba c, Origin o, std::string from) {
        entry(g, r) = PaletteEntry{c, o, std::move(from)};
    }

private:
    template <class E>
    static std::size_t idx(E e) { return static_cast<std::size_t>(e); }
    std::array<std::array<PaletteEntry, kRoleCount>, kGroupCount> e_{};
};

// ---------------------------------------------------------------------------
// Raw Qt data (§6.3)

struct QtThemeData {
    int version = 6;              // 5 = qt5ct, 6 = qt6ct
    std::string config_path;
    bool config_found = false;
    bool custom_palette = false;
    std::string style = "Fusion";
    std::string scheme_path_raw;  // as written in the config
    std::string scheme_path;      // after ~ / $VAR/ expansion
    bool scheme_found = false;
    bool inline_colors_present = false;  // ignored [Appearance] active_colors=…
    bool accepted = false;               // custom palette accepted (§6.2)
    std::string reason;                  // why the custom palette is not used
    // Raw scheme entries per group (Active, Inactive, Disabled), as written and parsed.
    std::array<std::vector<std::string>, 3> raw_text;
    std::array<std::vector<Rgba>, 3> raw;
    // The palette a Qt app shows: the accepted scheme, or Qt's default palette.
    std::array<std::array<std::optional<Rgba>, kQtRoleCount>, 3> colors{};
    bool uses_default = true;
};

// ---------------------------------------------------------------------------
// Raw GTK3 data (§7.5)

struct Gtk3Define {
    std::string name, text;
    std::optional<Rgba> value;  // resolved (nullopt = unresolved)
    std::string file;
    int line = 0;
    int priority = 0;  // 0 = theme, 1 = user gtk.css
};

// One color-valued declaration of one selector of one rule.
// `property` is e.g. "color", "background-color", "border-color",
// "background-image" (with value = gradient midpoint), "box-shadow".
struct Gtk3Decl {
    std::string selector;  // one selector of the rule's list, whitespace-normalized
    // Shorthands are expanded: border / border-color → border-{top,right,bottom,left}-color,
    // outline → outline-color, background → background-color + background-image.
    std::string property;
    std::string text;            // the value as written
    std::optional<Rgba> value;   // resolved color / gradient midpoint
    std::vector<std::optional<Rgba>> stops;  // gradient stops (background-image only)
    bool none = false;           // "background-image: none" / non-gradient image
    bool current = false;        // uses currentColor: the value depends on the widget
    std::string file;
    int line = 0;
    int priority = 0;
};

namespace detail {
struct CssIndex;  // compiled selectors for the matcher
}

struct Gtk3ThemeData {
    std::string theme_name;  // e.g. "E17gtk"
    std::string variant;     // "" or "dark"
    std::string theme_dir;
    bool builtin = false;    // GTK built-in theme (fixed table, no CSS on disk)
    std::string builtin_table;  // fixed table used when builtin, e.g. "Adwaita:dark"
    bool found = false;      // a usable theme was found
    std::vector<std::string> css_files;
    std::vector<Gtk3Define> defines;  // in definition order; later ones win
    std::vector<Gtk3Decl> rules;      // in read order

    struct Computed {
        std::optional<Rgba> value;
        std::string from;      // rule that produced it ("selector @ file:line") or ""
        bool initial = false;  // from GTK's initial value (no rule set it), e.g. white text
    };
    // Computed values recorded by the palette mapping (for lookup / dump).
    std::vector<std::pair<std::string, Computed>> computed;  // key "descriptor|property"

    std::optional<Rgba> color(std::string_view name) const;  // a define
    std::optional<Rgba> rule_color(std::string_view selector, std::string_view property) const;
    // Selector matcher (§7.4.1). property: "color", "background-color" (as painted),
    // "border-color" (top side) and "outline-color" — these two only when drawn
    // (style not none / hidden, width > 0), else unset —, or any other color
    // property as computed (border-left-color, caret-color, box-shadow[0], …).
    // GTK's initial values apply: color white, other colors currentColor.
    Computed widget_color(std::string_view descriptor, std::string_view property) const;

    // Built-in theme only: how many of the fixed table's values the user's gtk.css
    // changes (applied on top, §7.3, F4). 0 = the table's palette is used as is.
    int user_css_changes = 0;

    std::shared_ptr<const detail::CssIndex> index;
};

// ---------------------------------------------------------------------------
// Raw GTK2 data (§8.5)

enum class Gtk2Kind { Fg, Bg, Base, Text };
enum class Gtk2State { Normal, Active, Prelight, Selected, Insensitive };
const char* gtk2_kind_name(Gtk2Kind k);
const char* gtk2_state_name(Gtk2State s);

struct Gtk2Value {
    std::string text;
    std::optional<Rgba> value;
    std::string file;
    int line = 0;
    bool builtin = false;  // from GTK2's built-in default style, not from the theme (§8.4)
};

struct Gtk2Style {
    std::string name, parent;
    std::array<std::array<std::optional<Gtk2Value>, 5>, 4> colors{};  // [kind][state]
    std::map<std::string, Gtk2Value> properties;  // color-valued "Class::prop"
    std::map<std::string, Gtk2Value> symbolic;    // color["name"] inside the style
    const std::optional<Gtk2Value>& color(Gtk2Kind k, Gtk2State s) const {
        return colors[static_cast<std::size_t>(k)][static_cast<std::size_t>(s)];
    }
};

struct Gtk2Binding {
    std::string type;  // "class", "widget_class" or "widget"
    std::string pattern, style;
    int priority = 0;  // lowest=0 gtk=4 application=8 theme=10 rc=12 highest=15
    int order = 0;     // read order
};

struct Gtk2ThemeData {
    std::string theme_name, theme_dir;
    bool found = false;
    std::vector<std::string> rc_files;
    std::vector<std::pair<std::string, Gtk2Value>> symbolic;  // final values, definition order
    std::map<std::string, Gtk2Style> styles;
    std::vector<Gtk2Binding> bindings;
    // Merged styles for the targets the palette uses (§8.4), keyed by target name
    // ("GtkWindow", "GtkTextView", "GtkButton", …, "gtk-tooltip").
    std::map<std::string, Gtk2Style> class_styles;

    std::optional<Rgba> color(std::string_view symbolic_name) const;
    const Gtk2Style* style(std::string_view name) const;
};

// ---------------------------------------------------------------------------
// Load result (§5.2)

struct ThemeData {
    Mode mode_requested = Mode::Auto;
    Mode mode_effective = Mode::Auto;
    Source source = Source::None;
    std::string theme_name;
    std::vector<std::string> files_read;  // every file actually read, in order
    std::vector<std::string> warnings;    // non-fatal problems
    std::vector<std::string> notes;       // informational (debug output only)

    std::optional<QtThemeData> qt5, qt6;
    std::optional<Gtk3ThemeData> gtk3;
    std::optional<Gtk2ThemeData> gtk2;

    Palette palette;
    std::string scheme_hint;  // suggested FLTK scheme ("gtk+", "base", …) or ""

    // Uniform lookup (§5.3), e.g. "palette.active.Window", "qt6.disabled.Text",
    // "gtk3.@theme_bg_color", "gtk3.widget[window.background].color",
    // "gtk2.style[default].bg[NORMAL]".
    std::optional<Rgba> lookup(std::string_view key) const;

    // Every loaded color: raw data first, the common palette last.
    using Visitor = std::function<void(const std::string& key, Rgba value, Origin origin,
                                       const std::string& from)>;
    void for_each(const Visitor& visit) const;
};

// ---------------------------------------------------------------------------
// Loading (§12.1)

struct Options {
    std::optional<Mode> mode;  // wins over the environment variable
    // Environment variable that selects the mode; "" disables it. Its debug
    // switch is the same name + "_DEBUG" (value "1" dumps everything to stderr).
    std::string env_var = "FLTK_DESKTOP_THEME";
    bool prefer_qt = true;         // auto mode: Qt before GTK
    bool load_all_sources = false; // also read the sources the mode allows but doesn't use
    // Environment lookup (default: std::getenv). Tests inject HOME, XDG_*, …
    std::function<std::optional<std::string>(const char*)> getenv;
    int max_include_depth = 8;
};

ThemeData load(const Options& options = {});

// Text dump of everything loaded (§12.3).
void dump(const ThemeData& data, std::ostream& out);

}  // namespace desktop_theme

#endif
