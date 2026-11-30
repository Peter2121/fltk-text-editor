// SPDX-License-Identifier: MIT
// desktop_theme FLTK adapter (THEMING_PLAN.md §10, §12.2): applies a loaded theme to
// FLTK's global colors and to widgets.
//
// Typical use (§13):
//
//   desktop_theme::Options o;
//   o.env_var = "MYAPP_THEME";          // MYAPP_THEME=qt|qt5|qt6|gtk|gtk2|gtk3|none
//   const auto theme = desktop_theme::load(o);
//   ... build the windows ...
//   desktop_theme::apply_to(main_window, theme);
//   desktop_theme::show(main_window, argc, argv, theme);  // instead of show(argc, argv)
//
// FLTK 1.4's Fl_Window::show(argc, argv) resets FL_SELECTION_COLOR on every call
// (§10.2.1). show() handles it; an application that later calls show(argc, argv) on
// another window must call desktop_theme::finish() after it.

#ifndef DESKTOP_THEME_FLTK_H
#define DESKTOP_THEME_FLTK_H

#include "desktop_theme/theme.h"

#include <FL/Enumerations.H>

#include <string_view>

class Fl_Widget;
class Fl_Window;

namespace desktop_theme {

// ---------------------------------------------------------------------------
// Colors (§10.1). FLTK has no alpha: colors are flattened onto `over` and returned as
// direct RGB values (fl_rgb_color), never as colormap indexes.

Fl_Color to_fl(Rgba c, Rgba over = Rgba(255, 255, 255));

// A palette color, flattened onto the background it is drawn on (text roles onto their
// background role, background roles onto Window, Window onto white).
Fl_Color color(const ThemeData& t, Group g, Role r);

// Any lookup key (§5.3), e.g. "gtk3.@warning_color"; flattened onto the Window color.
// `fallback` if the key is unset.
Fl_Color color(const ThemeData& t, std::string_view key, Fl_Color fallback = FL_FOREGROUND_COLOR);

// ---------------------------------------------------------------------------
// Global colors (§10.2)

struct ApplyOptions {
    bool set_scheme = true;            // use the theme's scheme hint unless the user chose one
    bool respect_command_line = true;  // keep -bg / -fg / -bg2 / -scheme
    bool respect_x_resources = true;   // keep fltk.background, Text.selectBackground, … (X11)
    bool respect_fltk_scheme = true;   // keep FLTK_SCHEME / fltk.scheme
};

// Step 1, before window->show(argc, argv): records the user's own choices (command line,
// X resources, FLTK_SCHEME) and applies the global colors and the scheme for the rest.
void prepare(const ThemeData& t, int argc, char** argv, const ApplyOptions& opt = {});

// Step 2, after every window->show(argc, argv): restores the selection color that FLTK
// resets, reloads the "plastic" scheme if needed and redraws the shown windows.
void finish();

// prepare() → window->show(argc, argv) → finish(). The normal entry point.
void show(Fl_Window* window, int argc, char** argv, const ThemeData& t, const ApplyOptions& opt = {});

// Applies the global colors again at any time (e.g. after reloading the theme), keeping
// the user's choices recorded by the last prepare().
void apply_global(const ThemeData& t);

// ---------------------------------------------------------------------------
// Widgets (§10.3)

struct WidgetOptions {
    bool recursive = true;         // walk Fl_Group children, including subwindows
    bool override_custom = false;  // false: only change colors still at FLTK's default
    Group group = Group::Active;
};

// Sets the widget's colors from the palette as direct RGB values, by widget type.
void apply_to(Fl_Widget* w, const ThemeData& t, const WidgetOptions& opt = {});

// apply_global() plus apply_to() on every shown window, then redraw.
void apply_all(const ThemeData& t, const WidgetOptions& opt = {});

}  // namespace desktop_theme

#endif
