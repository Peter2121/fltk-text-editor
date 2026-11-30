#!/bin/sh
# SPDX-License-Identifier: MIT
#
# Compare the library with the real toolkit for the current environment's theme
# (developer tool, THEMING_PLAN.md §14.1, §16 V7).
#
#   tests/oracle.sh [-k KNOWN_FILE] gtk3|gtk2|qt5|qt6 THEME_DUMP ORACLE [theme_dump args...]
#
# ORACLE is gtk3_oracle, gtk2_oracle or qt5/qt6_palette_oracle. GTK oracles need
# DISPLAY (e.g. Xvfb); Qt oracles run with QT_QPA_PLATFORM=offscreen.
#
# Every value the oracle prints is looked up in the library (same keys) and
# classified:
#   same       identical
#   rounding   every channel within ±1 (cairo paints computed colors with 8-bit
#              truncation; accepted, P5)
#   known      listed in KNOWN_FILE (default tests/oracle-known-differences.txt;
#              accepted, P6)
#   DIFFERENT  anything else
# Prints every non-identical value ("KIND  KEY  toolkit=…  ours=…") and a summary.
# Exit status: 0 if nothing is DIFFERENT, 1 otherwise, 2 on usage / tool errors.
set -u
here=$(dirname "$0")
known=$here/oracle-known-differences.txt
if [ "${1:-}" = "-k" ]; then
    known=${2:?}
    shift 2
fi
if [ $# -lt 3 ]; then
    echo "usage: $0 [-k KNOWN_FILE] gtk3|gtk2|qt5|qt6 THEME_DUMP ORACLE [theme_dump args...]" >&2
    exit 2
fi
kind=$1
dump=$2
oracle=$3
shift 3
tmp=$(mktemp -d "${TMPDIR:-/tmp}/oracle.XXXXXX") || exit 2
trap 'rm -rf "$tmp"' EXIT INT TERM

case $kind in
gtk3 | gtk2)
    "$dump" --mode "$kind" "$@" --queries "$kind" > "$tmp/q" || { echo "no $kind data" >&2; exit 2; }
    "$oracle" < "$tmp/q" > "$tmp/o" || exit 2
    ;;
qt5 | qt6)
    QT_QPA_PLATFORM=${QT_QPA_PLATFORM:-offscreen} "$oracle" < /dev/null > "$tmp/o" || exit 2
    ;;
*)
    echo "$0: unknown kind '$kind'" >&2
    exit 2
    ;;
esac

head -n 1 "$tmp/o"
# The theme name for the known-differences file: "GTK_THEME=NAME" or "theme=NAME".
theme=$(head -n 1 "$tmp/o" | tr ' ' '\n' | sed -n 's/^GTK_THEME=//p; s/^theme=//p' | head -n 1)
grep -v '^#' "$tmp/o" > "$tmp/toolkit"
sed 's/ = .*//' "$tmp/toolkit" > "$tmp/keys"
"$dump" --mode "$kind" "$@" --keys-from "$tmp/keys" > "$tmp/ours" || exit 2
[ -f "$known" ] || { : > "$tmp/known"; known=$tmp/known; }

# Both files list "KEY = VALUE" in the same order (one line per key).
paste -d '\n' "$tmp/toolkit" "$tmp/ours" | awk -v theme="$theme" -v known="$known" '
    function hex(s, i) { return index("0123456789abcdef", tolower(substr(s, i, 1))) - 1 }
    function chan(s, k) { return hex(s, 2 + 2 * k) * 16 + hex(s, 3 + 2 * k) }
    function near(a, b, k, d) {
        if (length(a) != 9 || length(b) != 9 || a !~ /^#[0-9a-fA-F]+$/ || b !~ /^#[0-9a-fA-F]+$/) return 0
        for (k = 0; k < 4; ++k) { d = chan(a, k) - chan(b, k); if (d > 1 || d < -1) return 0 }
        return 1
    }
    BEGIN {
        n = 0
        while ((getline line < known) > 0) {
            if (line ~ /^[ \t]*(#|$)/) continue
            split(line, f, "\t")
            kt[n] = f[1]; kk[n] = f[2]; ++n
        }
    }
    NR % 2 == 1 { i = index($0, " = "); k = substr($0, 1, i - 1); g = substr($0, i + 3); next }
    {
        i = index($0, " = "); o = substr($0, i + 3)
        if (g == o) { same++; next }
        if (near(g, o)) { kind = "rounding"; rounding++ }
        else {
            kind = "DIFFERENT"
            for (j = 0; j < n; ++j) if (theme ~ kt[j] && k ~ kk[j]) { kind = "known"; break }
            if (kind == "known") knowns++; else diff++
        }
        printf "%-9s  %s  toolkit=%s  ours=%s\n", kind, k, g, o
    }
    END {
        printf "same: %d  rounding: %d  known: %d  DIFFERENT: %d\n", same, rounding, knowns, diff
        exit diff > 0
    }'
