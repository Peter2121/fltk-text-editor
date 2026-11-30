// SPDX-License-Identifier: MIT
// X resources for the FLTK adapter (THEMING_PLAN.md §10.2.2). Kept apart from the other
// sources: X11's headers define macros such as None, which clash with the library's
// enums.

#ifdef DESKTOP_THEME_HAVE_X11
#include <FL/Fl.H>
#include <FL/Fl_Window.H>
#include <FL/platform.H>
#include <X11/Xlib.h>
#endif

namespace desktop_theme {
namespace detail {

// Is the X resource key1.key2 set? false when not running on X11 (e.g. Wayland).
// window_class_key: use the first shown window's xclass for key1 when there is one, as
// Fl::get_system_colors() does for the foreground / background resources.
bool x11_resource_set(const char* key1, const char* key2, bool window_class_key) {
#ifdef DESKTOP_THEME_HAVE_X11
    fl_open_display();
    Display* d = fl_x11_display();
    if (!d) return false;
    if (window_class_key && Fl::first_window() && Fl::first_window()->xclass()) key1 = Fl::first_window()->xclass();
    return XGetDefault(d, key1, key2) != nullptr;
#else
    (void)key1;
    (void)key2;
    (void)window_class_key;
    return false;
#endif
}

}  // namespace detail
}  // namespace desktop_theme
