// SPDX-License-Identifier: MIT
//
// FLTK adapter test (THEMING_PLAN.md §10, §14): real FLTK windows, so it needs a
// display (X11 or Wayland); without one it exits with 77 (skipped).
//
//   fltk_adapter_test plain       theme applied, no user choices
//   fltk_adapter_test bg          the user passes -bg #ff0000: Window stays the user's
//
// The theme is Qt's default palette (forced mode qt6 with an empty HOME), so every
// expected value is fixed: Window #efefef, Base #ffffff, Text #000000, Highlight
// #308cc6, Button #efefef, ToolTipBase #ffffdc.

#include "desktop_theme/fltk.h"

#include <FL/Fl.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Menu_Bar.H>
#include <FL/Fl_Scrollbar.H>
#include <FL/Fl_Text_Editor.H>
#include <FL/Fl_Tooltip.H>
#include <FL/Fl_Window.H>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>

namespace dt = desktop_theme;

namespace {

int g_checks = 0, g_failures = 0;

std::string hex(Fl_Color c) {
    unsigned char r, g, b;
    Fl::get_color(c, r, g, b);
    char buf[16];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x", r, g, b);
    return buf;
}

void eq(Fl_Color got, const char* want, const std::string& what) {
    ++g_checks;
    const std::string h = hex(got);
    if (h != want) {
        ++g_failures;
        std::printf("FAIL %s: got %s, want %s\n", what.c_str(), h.c_str(), want);
    }
}

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}

bool is_rgb(Fl_Color c) { return (c & 0xffffff00u) != 0; }  // a direct RGB value, not an index

}  // namespace

int main(int argc, char** argv) {
    if (!std::getenv("DISPLAY") && !std::getenv("WAYLAND_DISPLAY")) {
        std::puts("fltk_adapter_test: no display, skipped");
        return 77;
    }
    const std::string which = argc > 1 ? argv[1] : "plain";

    dt::Options o;
    o.mode = dt::Mode::Qt6;
    o.env_var = "";
    o.getenv = [](const char* name) -> std::optional<std::string> {
        if (!std::strcmp(name, "HOME")) return std::string("/nonexistent-desktop-theme-test");
        return std::nullopt;
    };
    const dt::ThemeData t = dt::load(o);
    check(t.source == dt::Source::QtDefault6, "theme: Qt6 default palette");

    // The command line the application passes to show(argc, argv).
    char prog[] = "fltk_adapter_test", opt_bg[] = "-bg", red[] = "#ff0000";
    char* fl_argv_bg[] = {prog, opt_bg, red, nullptr};
    char* fl_argv_plain[] = {prog, nullptr};
    char** fl_argv = which == "bg" ? fl_argv_bg : fl_argv_plain;
    const int fl_argc = which == "bg" ? 3 : 1;

    auto* win = new Fl_Double_Window(300, 200, "desktop_theme test");
    auto* bar = new Fl_Menu_Bar(0, 0, 300, 25);
    bar->add("File/Quit");
    auto* ed = new Fl_Text_Editor(0, 25, 300, 120);
    ed->buffer(new Fl_Text_Buffer());
    auto* custom = new Fl_Button(0, 150, 100, 25, "custom");
    custom->color(FL_RED);  // set by the application: kept
    auto* plain = new Fl_Button(100, 150, 100, 25, "plain");
    auto* sb = new Fl_Scrollbar(200, 150, 100, 20);
    sb->type(FL_HORIZONTAL);
    win->end();

    dt::apply_to(win, t);
    dt::show(win, fl_argc, fl_argv, t);
    Fl::check();

    // Global colors survive show(argc, argv) (§10.2.1: FL_SELECTION_COLOR is reset there).
    eq(FL_SELECTION_COLOR, "#308cc6", "FL_SELECTION_COLOR after show(argc, argv)");
    eq(FL_BACKGROUND2_COLOR, "#ffffff", "FL_BACKGROUND2_COLOR");
    eq(FL_FOREGROUND_COLOR, "#000000", "FL_FOREGROUND_COLOR");
    eq(Fl_Tooltip::color(), "#ffffdc", "tooltip color");
    // FLTK builds its gray ramp from -bg: #ff0000 becomes #fe0101 (FLTK's own rounding).
    if (which == "bg") eq(FL_BACKGROUND_COLOR, "#fe0101", "-bg from the command line wins");
    else eq(FL_BACKGROUND_COLOR, "#efefef", "FL_BACKGROUND_COLOR");

    // Widgets: direct RGB values (S6), so later resets can't change them.
    check(is_rgb(ed->selection_color()), "text editor selection color is a direct RGB value");
    eq(ed->selection_color(), "#308cc6", "text editor selection");
    eq(ed->color(), "#ffffff", "text editor background");
    eq(ed->textcolor(), "#000000", "text editor text");
    eq(bar->selection_color(), "#308cc6", "menu bar highlight");
    eq(plain->color(), "#efefef", "button color");
    eq(custom->color(), "#ff0000", "a color the application set is kept");
    check(custom->color() == FL_RED, "the kept color is still the FL_RED index");
    eq(sb->selection_color(), "#efefef", "scrollbar knob (ScrollbarSlider ← Button)");
    eq(sb->color(), "#b8b8b8", "scrollbar trough (ScrollbarTrough ← Mid)");

    // A later show(argc, argv) resets FL_SELECTION_COLOR again; finish() restores it.
    auto* second = new Fl_Window(100, 100, "second");
    second->end();
    second->show(fl_argc, fl_argv);
    eq(FL_SELECTION_COLOR, "#000080", "FLTK resets the selection color on show(argc, argv)");
    dt::finish();
    eq(FL_SELECTION_COLOR, "#308cc6", "finish() restores it");
    eq(ed->selection_color(), "#308cc6", "widget selection color unaffected by the reset");

    // override_custom replaces the application's own colors too.
    dt::WidgetOptions all;
    all.override_custom = true;
    dt::apply_to(custom, t, all);
    eq(custom->color(), "#efefef", "override_custom = true");

    std::printf("%d/%d FLTK adapter checks passed (%s)\n", g_checks - g_failures, g_checks, which.c_str());
    return g_failures ? 1 : 0;
}
