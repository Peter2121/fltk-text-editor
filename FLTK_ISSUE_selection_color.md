<!--
  Draft of an issue for https://github.com/fltk/fltk/issues — NOT submitted.
  Everything below the line is the issue body; the first heading is the title.
  Checked against FLTK 1.4.5 and master 39afc6c0265b (2026-11-27).
-->

# `Fl_Window::show(argc, argv)` always overwrites `FL_SELECTION_COLOR`

---

## Summary

`Fl_Window::show(argc, argv)` calls `Fl::get_system_colors()`. For the background,
foreground and background2 colors, `get_system_colors()` respects colors the application
has already set: `Fl::background()`, `Fl::foreground()` and `Fl::background2()` set the
`bg_set`, `fg_set` and `bg2_set` flags, and those colors are then left alone.

`FL_SELECTION_COLOR` has no such flag. It is overwritten **unconditionally**, on
**every** call of `show(argc, argv)`:
- on X11, with the X resource `Text.selectBackground` or the hard-coded `#000080`,
- on Wayland, always with `#000080`,
- on Windows, with `COLOR_HIGHLIGHT`.

An application that sets its own selection color before showing its window, for example
to follow a dark desktop theme, silently gets dark blue `#000080` back.

## Environment

- FLTK 1.4.5 (FreeBSD package, hybrid X11 + Wayland build), X11 backend, no X resources set.
- The same code is present in `master` (commit 39afc6c0265b).

## Steps to reproduce

```cpp
#include <FL/Fl.H>
#include <FL/Fl_Window.H>
#include <stdio.h>

static void print(const char *when) {
  uchar r, g, b;
  Fl::get_color(FL_SELECTION_COLOR, r, g, b);
  printf("%-26s FL_SELECTION_COLOR = #%02x%02x%02x\n", when, r, g, b);
}

int main(int argc, char **argv) {
  Fl::background(0x22, 0x20, 0x20);                    // kept, as documented
  Fl::set_color(FL_SELECTION_COLOR, 0x12, 0x60, 0x8a); // lost
  print("before show(argc,argv):");

  Fl_Window *win = new Fl_Window(200, 100, "repro");
  win->end();
  win->show(argc, argv);
  print("after show(argc,argv):");

  Fl::set_color(FL_SELECTION_COLOR, 0x12, 0x60, 0x8a);
  Fl_Window *win2 = new Fl_Window(200, 100, "repro 2");
  win2->end();
  win2->show(argc, argv);
  print("after 2nd show(argc,argv):");
  return 0;
}
```

Build with `c++ $(fltk-config --cxxflags) repro.cxx -o repro $(fltk-config --ldflags)`.

## Actual output

```
before show(argc,argv):    FL_SELECTION_COLOR = #12608a
after show(argc,argv):     FL_SELECTION_COLOR = #000080
after 2nd show(argc,argv): FL_SELECTION_COLOR = #000080
```

`FL_BACKGROUND_COLOR` stays `#222020` throughout.

## Expected output

`FL_SELECTION_COLOR` stays `#12608a`, just as `FL_BACKGROUND_COLOR` stays `#222020`.

## Analysis

In `src/drivers/X11/Fl_X11_Screen_Driver.cxx`, `Fl_X11_Screen_Driver::get_system_colors()`
(1.4.5: lines 551–564; master: lines 608–621):

```cpp
  if (!bg2_set)
    getsyscolor("Text","background",    fl_bg2, "#ffffff", Fl::background2);
  if (!fg_set)
    getsyscolor(key1,  "foreground",    fl_fg,  "#000000", Fl::foreground);
  if (!bg_set)
    getsyscolor(key1,  "background",    fl_bg,  "#c0c0c0", Fl::background);
  getsyscolor("Text", "selectBackground", 0, "#000080", set_selection_color);  // no check
```

The same pattern appears in:
- `Fl_Wayland_Screen_Driver::get_system_colors()` — always `#000080`, because there are
  no X resources,
- `Fl_WinAPI_Screen_Driver::get_system_colors()` — `COLOR_HIGHLIGHT`.

The base `Fl_Screen_Driver::get_system_colors()` (used where the driver doesn't override
it) is not affected: it calls `getsyscolor(0, set_selection_color)`, and that does
nothing when the argument is `NULL`.

Changing each widget's `selection_color()` is not a full workaround:
- widgets created later (`fl_choice()`, `fl_input()`, …) still use `FL_SELECTION_COLOR`;
- the "gtk+" scheme draws check marks with `FL_SELECTION_COLOR` instead of the
  widget's selection color (see #443).

So an application has to set the color again **after every** `show(argc, argv)`.

## Suggested fix

There are two possibilities. B is the more consistent one.

**A. Minimal.** On X11 and Wayland, change `FL_SELECTION_COLOR` only when the user
actually configured a value (the X resource `Text.selectBackground`). Don't apply the
hard-coded default `#000080`: it is the built-in colormap entry anyway, so applying it
can only undo an application's choice. Windows would keep its current behaviour.

**B. Same as the other three colors.**
- Add `Fl_Screen_Driver::sel_set`.
- Add a public setter that sets the flag, for example
  `Fl::selection_color(uchar r, uchar g, uchar b)`, mirroring `Fl::background()`. An
  alternative is to set the flag in `Fl::set_color()` when the index is
  `FL_SELECTION_COLOR`.
- Guard the selection-color line with `if (!sel_set)` in all drivers.
- Optionally add a command-line switch such as `-selection <color>`, handled like
  `-bg` / `fl_bg`.

I can prepare a pull request for whichever approach you prefer.

## Related observation (documentation)

The documentation of `Fl::get_system_colors()` says it is called by
`Fl_Window::show(argc,argv)` "before applying the -fg and -bg switches". In fact, once the
application has called `Fl::background()` (or `foreground()`/`background2()`), the
matching `-bg` (`-fg`/`-bg2`) switch is **ignored**, because the switch value is only
used inside the `if (!bg_set)` branch. Running the program above with `-bg '#ff0000'`
leaves `FL_BACKGROUND_COLOR` at `#222020`.

If this is intended (the application's choice wins over the command line), the
documentation could say so. If it is not intended, the command-line value should probably
win over colors set by the application.
