# desktop_theme

Make an FLTK application follow the desktop's **Qt or GTK color theme**, the way Qt and
GTK applications do. It works without a desktop environment (Enlightenment, window
managers alone, …).

- **Sources**:
  - qt5ct / qt6ct color schemes, and Qt's default palette;
  - GTK 3 themes (CSS, read with a small selector matcher), including GTK's built-in
    Adwaita / HighContrast and the user's `gtk.css`;
  - GTK 2 themes (`gtkrc`).
- **Every color** a theme defines is loaded and can be looked up by key. A common
  palette (Qt's 22 roles plus menu, border, focus, scrollbar and tooltip roles; Active /
  Inactive / Disabled) is filled from whichever source is used.
- **Runtime:** it only reads files; it never loads Qt or GTK. The results were checked
  against the real toolkits (GTK 3.24, GTK 2.24, Qt 5.15 / 6.11) with the oracle tools
  in `tools/oracle`.
- **Two libraries**:
  - `desktop_theme::core`: C++17 standard library only, no FLTK;
  - `desktop_theme::fltk`: the FLTK 1.4 adapter.

The design, the decisions and the verification results are in `THEMING_PLAN.md` at the
repository root.

## Use in an FLTK application

1. Copy this folder (or add it as a git submodule), then in CMake, after
   `find_package(FLTK)`:

   ```cmake
   add_subdirectory(lib/desktop_theme)
   target_link_libraries(myapp PRIVATE desktop_theme::fltk)
   ```

2. Build the windows, then:

   ```cpp
   #include "desktop_theme/fltk.h"

   desktop_theme::Options o;
   o.env_var = "MYAPP_THEME";   // MYAPP_THEME=qt|qt5|qt6|gtk|gtk2|gtk3|none, unset = auto
   const desktop_theme::ThemeData theme = desktop_theme::load(o);
   desktop_theme::apply_to(main_window, theme);                // widget colors
   desktop_theme::show(main_window, argc, argv, theme);       // instead of show(argc, argv)
   ```

   FLTK 1.4's `Fl_Window::show(argc, argv)` resets the selection color on **every** call.
   `desktop_theme::show()` handles that. If the application later calls
   `show(argc, argv)` on another window, it must call `desktop_theme::finish()` right
   after it. A window built later needs `apply_to()` too (or call
   `desktop_theme::apply_all(theme)`).

3. For custom drawing, use palette colors or any loaded key:

   ```cpp
   fl_color(desktop_theme::color(theme, desktop_theme::Group::Active, desktop_theme::Role::Highlight));
   fl_color(desktop_theme::color(theme, "gtk3.@warning_color", FL_RED));
   ```

`MYAPP_THEME_DEBUG=1` prints everything that was loaded (every key, its value, its
origin and the file and line it came from) to stderr. `theme_dump` (built with
`-DDESKTOP_THEME_BUILD_TOOLS=ON`) prints the same.

## What the adapter does

- **Global colors** (`prepare` / `finish`, called by `show`): `Fl::background2` (Base),
  `Fl::foreground` (WindowText), `Fl::background` (Window), `FL_INACTIVE_COLOR`, the
  tooltip colors, `FL_SELECTION_COLOR` (Highlight), and the scheme (`gtk+`, or `base`
  for a Qt "Windows" style).
- **The user's own choices win**: `-bg`, `-fg`, `-bg2`, `-scheme`, the X resources
  `fltk.background`, `fltk.foreground`, `Text.background`, `Text.selectBackground`,
  `fltk.scheme`, and `FLTK_SCHEME` (see `ApplyOptions`).
- **Widgets** (`apply_to`, recursive): text displays, inputs, browsers, trees, menu
  bars and menus, buttons, check / round / light buttons, sliders and scrollbars,
  progress bars, tabs, groups, windows and boxes get their colors as direct RGB values,
  so FLTK's color resets can't change them.
  - Only colors still at FLTK's default are changed, so colors the application chose
    are kept (`WidgetOptions::override_custom` changes that).
- **Not applied**: the Inactive group (FLTK has no unfocused palette), a separate
  selected-text color (`Fl_Text_Display` picks a contrasting one). The data is
  available for applications that want it.

## Lookup keys

`theme.lookup(key)` returns any loaded color, e.g.:

| Key | Meaning |
|---|---|
| `palette.active.Window` | the common palette (`active` / `inactive` / `disabled`) |
| `qt5.active.Highlight`, `qt6.disabled.Text` | the Qt palette |
| `gtk3.@theme_selected_bg_color` | a GTK 3 `@define-color` |
| `gtk3.widget[window.background > box.vertical > button.text-button].background-color` | what GTK 3 paints for a widget path |
| `gtk2.class[GtkWindow].bg[NORMAL]`, `gtk2.@bg_color` | GTK 2 styles and symbolic colors |

## Building and testing

```sh
cmake -S . -B build -DDESKTOP_THEME_BUILD_TESTS=ON
cmake --build build && (cd build && ctest)
```

- `qt_arith`: Qt's `lighter` / `darker` / mix arithmetic, bit-exact.
- `unit`: color expressions, selectors, gradients, and the fixed tables' consistency.
- `fixtures`: `tests/run.sh` runs `theme_dump` on fake home directories
  (`tests/cases/`).
- `fltk_adapter_*`: real FLTK windows; skipped without a display.

### Developer tools (real toolkits, never needed to use the library)

`-DDESKTOP_THEME_BUILD_ORACLES=ON` builds `gtk3_oracle`, `gtk2_oracle` and
`qt5/qt6_palette_oracle` (each only if its development files are found).
- `tests/oracle.sh gtk3|gtk2|qt5|qt6 THEME_DUMP ORACLE` compares the library with the
  real toolkit for the current environment. Accepted differences are listed in
  `tests/oracle-known-differences.txt`.
- `tools/oracle/gen_builtin.sh BUILD_DIR` regenerates `src/builtin_tables.inc`, the
  fixed tables of GTK's built-in themes and Qt's default palette. The GTK oracles need
  an X server, e.g. `Xvfb :97 &` and `DISPLAY=:97`.

## License

MIT.
