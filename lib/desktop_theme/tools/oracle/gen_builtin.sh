#!/bin/sh
# SPDX-License-Identifier: MIT
#
# Developer tool (THEMING_PLAN.md §9.4, D11): regenerate src/builtin_tables.inc from
# the real toolkits.
#
#   tools/oracle/gen_builtin.sh BUILD_DIR
#
# BUILD_DIR is a CMake build of this library with DESKTOP_THEME_BUILD_TOOLS=ON and
# DESKTOP_THEME_BUILD_ORACLES=ON (theme_dump, builtin_table, gtk3_oracle, gtk2_oracle,
# qt5_palette_oracle, qt6_palette_oracle). DISPLAY must point to an X server (Xvfb is
# fine) for the GTK oracles; `gresource` (GLib) must be installed.
#
# Every oracle runs with an empty HOME, so no user configuration leaks into the tables.
#   - Qt default: Qt's palette without a platform theme (Qt5 and Qt6 must agree).
#   - GTK3 built-in themes (Adwaita, Adwaita:dark, HighContrast, HighContrastInverse):
#     their CSS is extracted from libgtk-3 only to learn the define names and to let
#     theme_dump list the widget queries; the values all come from gtk3_oracle with
#     GTK_THEME set to the built-in theme.
#   - GTK2 default: gtk2_oracle with a theme name that does not exist, i.e. GTK2's
#     built-in style.
set -eu
build=${1:?usage: gen_builtin.sh BUILD_DIR}
build=$(cd "$build" && pwd)
here=$(cd "$(dirname "$0")" && pwd)
out="$here/../../src/builtin_tables.inc"
: "${DISPLAY:?DISPLAY must be set (e.g. Xvfb) for the GTK oracles}"
for t in theme_dump builtin_table gtk3_oracle gtk2_oracle qt5_palette_oracle qt6_palette_oracle; do
    [ -x "$build/$t" ] || { echo "gen_builtin.sh: $build/$t not found" >&2; exit 2; }
done
libgtk3="$(pkg-config --variable=libdir gtk+-3.0)/libgtk-3.so"
[ -f "$libgtk3" ] || { echo "gen_builtin.sh: $libgtk3 not found" >&2; exit 2; }

tmp=$(mktemp -d "${TMPDIR:-/tmp}/gen_builtin.XXXXXX")
trap 'rm -rf "$tmp"' EXIT INT TERM
mkdir -p "$tmp/empty" "$tmp/home"
clean_env() { env -i HOME="$tmp/empty" PATH="$PATH" "$@"; }

# --- Qt default palette ------------------------------------------------------------
clean_env QT_QPA_PLATFORM=offscreen "$build/qt6_palette_oracle" > "$tmp/qt6.txt" 2>/dev/null
clean_env QT_QPA_PLATFORM=offscreen "$build/qt5_palette_oracle" > "$tmp/qt5.txt" 2>/dev/null
grep -v '^#' "$tmp/qt5.txt" | sed 's/^qt5\./qt6./' | sort > "$tmp/qt5.cmp"
grep -v '^#' "$tmp/qt6.txt" | grep -v '\.Accent = ' | sort > "$tmp/qt6.cmp"
if ! cmp -s "$tmp/qt5.cmp" "$tmp/qt6.cmp"; then
    echo "gen_builtin.sh: the Qt5 and Qt6 default palettes differ:" >&2
    diff "$tmp/qt5.cmp" "$tmp/qt6.cmp" >&2 || true
    exit 1
fi
"$build/builtin_table" qt < "$tmp/qt6.txt" > "$tmp/qt.inc"

# --- GTK3 built-in themes ------------------------------------------------------------
# name | resource with the theme's CSS | C identifier
: > "$tmp/gtk.inc"
idents=""
for spec in "Adwaita|Adwaita/gtk-contained.css|Adwaita" \
            "Adwaita:dark|Adwaita/gtk-contained-dark.css|AdwaitaDark" \
            "HighContrast|HighContrast/gtk-contained.css|HighContrast" \
            "HighContrastInverse|HighContrast/gtk-contained-inverse.css|HighContrastInverse"; do
    name=${spec%%|*}
    rest=${spec#*|}
    res=${rest%%|*}
    ident=${rest#*|}
    dir="$tmp/home/.themes/DTX$ident/gtk-3.0"
    mkdir -p "$dir"
    gresource extract "$libgtk3" "/org/gtk/libgtk/theme/$res" > "$dir/gtk.css"
    env -i HOME="$tmp/home" PATH="$PATH" GTK_THEME="DTX$ident" \
        "$build/theme_dump" --mode gtk3 --queries gtk3 > "$tmp/q_$ident"
    # Evidence for the user gtk.css overlay (F4): own-color / own-background-color of
    # every node of every widget path.
    awk -F'|' 'NF == 2 {
            n = split($1, part, " > "); p = ""
            for (i = 1; i <= n; ++i) {
                p = i == 1 ? part[1] : p " > " part[i]
                if (!seen[p]++) { print p "|own-color"; print p "|own-background-color" }
            }
        }' "$tmp/q_$ident" > "$tmp/own_$ident"
    cat "$tmp/own_$ident" >> "$tmp/q_$ident"
    clean_env DISPLAY="$DISPLAY" GTK_THEME="$name" "$build/gtk3_oracle" < "$tmp/q_$ident" \
        > "$tmp/o_$ident" 2> "$tmp/e_$ident"
    if ! head -n 1 "$tmp/o_$ident" | grep -q "GTK_THEME=$name\$"; then
        echo "gen_builtin.sh: unexpected gtk3_oracle header for $name:" >&2
        head -n 1 "$tmp/o_$ident" >&2
        exit 1
    fi
    "$build/builtin_table" gtk3 "$name" "$ident" < "$tmp/o_$ident" >> "$tmp/gtk.inc"
    idents="$idents $ident"
done
gtk3_version=$(head -n 1 "$tmp/o_Adwaita" | sed 's/^# gtk \([0-9.]*\).*/\1/')

# --- GTK2 built-in style ---------------------------------------------------------------
printf 'gtk-theme-name = "DT-no-such-theme"\n' > "$tmp/none.rc"
clean_env DISPLAY="$DISPLAY" GTK2_RC_FILES="$tmp/none.rc" "$build/gtk2_oracle" < /dev/null \
    > "$tmp/o_gtk2" 2> "$tmp/e_gtk2"
"$build/builtin_table" gtk2 gtk2-default Gtk2Default < "$tmp/o_gtk2" >> "$tmp/gtk.inc"
idents="$idents Gtk2Default"
gtk2_version=$(head -n 1 "$tmp/o_gtk2" | sed 's/^# gtk \([0-9.]*\).*/\1/')
qt_versions="$(head -n 1 "$tmp/qt5.txt" | cut -d' ' -f3) and $(head -n 1 "$tmp/qt6.txt" | cut -d' ' -f3)"

# --- output -------------------------------------------------------------------------
{
    echo "// GENERATED by tools/oracle/gen_builtin.sh — do not edit by hand."
    echo "// Fixed tables (THEMING_PLAN.md §9.4, D11), generated $(date -u +%Y-%m-%d) from:"
    echo "//   Qt $qt_versions (qt_palette_oracle, no platform theme),"
    echo "//   GTK $gtk3_version (gtk3_oracle, GTK_THEME=<built-in theme>),"
    echo "//   GTK $gtk2_version (gtk2_oracle, no theme: the built-in style)."
    echo "// Qt default: [group][role] = 0xRRGGBBAA, groups Active/Inactive/Disabled, roles in"
    echo "//   QPalette::ColorRole order; Qt5 gives the same values, Accent (21) is Qt6 only."
    echo "// GTK tables: the oracle's raw values (lookup keys) and the finished common palette"
    echo "//   that the mapping code made from them (checked by the unit test)."
    echo ""
    echo "// clang-format off"
    cat "$tmp/qt.inc" "$tmp/gtk.inc"
    printf 'static const BuiltinTable* const kBuiltinTables[] = {'
    sep=""
    for i in $idents; do
        printf '%s&kTable_%s' "$sep" "$i"
        sep=", "
    done
    printf '};\n'
    echo "// clang-format on"
} > "$tmp/builtin_tables.inc"
mv "$tmp/builtin_tables.inc" "$out"
echo "wrote $out"
