#!/bin/sh
# SPDX-License-Identifier: MIT
#
# Fixture tests for desktop_theme (THEMING_PLAN.md §14).
#
#   tests/run.sh /path/to/theme_dump [case-name...]
#
# Each directory in tests/cases/ is one case:
#   home/    the fake $HOME (also holds the fake system dirs, see below)
#   args     theme_dump arguments (one line, simple words)
#   env      extra environment, one VAR=value per line; @HOME@ = the case's home
#   expect   one check per line:
#              source NAME | mode NAME | theme TEXT | hint TEXT
#              key KEY = #rrggbbaa      (lookup value)
#              unset KEY                (lookup has no value)
#              warning TEXT | note TEXT (a warning / note contains TEXT)
#              nowarnings
#              read TEXT | notread TEXT (a file read does / does not contain TEXT)
#
# Every case runs with an empty environment (env -i): HOME is the case's home,
# XDG_DATA_DIRS / XDG_CONFIG_DIRS point inside it and GTK2_RC_FILES is
# $HOME/.gtkrc-2.0, so nothing outside the fixture is ever read.

set -u

if [ $# -lt 1 ]; then
    echo "usage: $0 /path/to/theme_dump [case...]" >&2
    exit 2
fi
dump=$1
shift
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/desktop_theme_tests.XXXXXX") || exit 2
trap 'rm -rf "$tmp"' EXIT INT TERM

# Single-quote a string for eval.
q() {
    printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\\\''/g")"
}

total=0
failed=0
checks=0

for case_dir in "$here"/cases/*/; do
    name=$(basename "$case_dir")
    if [ $# -gt 0 ]; then
        case " $* " in *" $name "*) ;; *) continue ;; esac
    fi
    total=$((total + 1))
    home="${case_dir}home"
    cmd="env -i HOME=$(q "$home") PATH=$(q "$PATH") XDG_DATA_DIRS=$(q "$home/sys/share")"
    cmd="$cmd XDG_CONFIG_DIRS=$(q "$home/sys/etc/xdg") GTK2_RC_FILES=$(q "$home/.gtkrc-2.0")"
    if [ -f "${case_dir}env" ]; then
        while IFS= read -r line || [ -n "$line" ]; do
            [ -z "$line" ] && continue
            line=$(printf '%s' "$line" | sed "s|@HOME@|$home|g")
            cmd="$cmd $(q "$line")"
        done < "${case_dir}env"
    fi
    cmd="$cmd $(q "$dump")"
    args=$(cat "${case_dir}args" 2>/dev/null)

    out="$tmp/$name.dump"
    if ! eval "$cmd $args" > "$out" 2> "$tmp/$name.err"; then
        echo "FAIL $name: theme_dump exited with an error:"
        sed 's/^/    /' "$tmp/$name.err"
        failed=$((failed + 1))
        continue
    fi
    # Sections of the dump.
    sed -n '/^files-read:$/,/^notes:$/p' "$out" | sed '1d;$d' > "$tmp/files"
    sed -n '/^notes:$/,/^warnings:$/p' "$out" | sed '1d;$d' > "$tmp/notes"
    sed -n '/^warnings:$/,/^colors:$/p' "$out" | sed '1d;$d' > "$tmp/warnings"

    errors=""
    fail() { errors="$errors
    $1"; }
    header() { # field expected
        got=$(sed -n "s/^$1: \{0,1\}//p" "$out" | head -n 1)
        [ "$got" = "$2" ] || fail "$1: expected '$2', got '$got'"
    }
    while IFS= read -r line || [ -n "$line" ]; do
        [ -z "$line" ] && continue
        checks=$((checks + 1))
        kw=${line%% *}
        [ "$kw" = "$line" ] && rest="" || rest=${line#* }
        case $kw in
        source) header source "$rest" ;;
        theme) header theme "$rest" ;;
        hint) header scheme-hint "$rest" ;;
        mode)
            got=$(sed -n 's/^mode: .* effective=//p' "$out")
            [ "$got" = "$rest" ] || fail "mode: expected '$rest', got '$got'"
            ;;
        key | unset)
            if [ "$kw" = key ]; then
                k=${rest% = *}
                want=${rest##* = }
            else
                k=$rest
                want=unset
            fi
            got=$(eval "$cmd $args --key $(q "$k")" 2>/dev/null)
            got=${got##* = }
            [ "$got" = "$want" ] || fail "$k: expected $want, got $got"
            ;;
        warning) grep -qF -- "$rest" "$tmp/warnings" || fail "no warning containing '$rest'" ;;
        note) grep -qF -- "$rest" "$tmp/notes" || fail "no note containing '$rest'" ;;
        nowarnings) [ ! -s "$tmp/warnings" ] || fail "unexpected warnings: $(tr '\n' '|' < "$tmp/warnings")" ;;
        read) grep -qF -- "$rest" "$tmp/files" || fail "file containing '$rest' not read" ;;
        notread) ! grep -qF -- "$rest" "$tmp/files" || fail "file containing '$rest' was read" ;;
        *) fail "unknown check '$kw' in expect" ;;
        esac
    done < "${case_dir}expect"

    if [ -n "$errors" ]; then
        echo "FAIL $name:$errors"
        failed=$((failed + 1))
    else
        echo "ok   $name"
    fi
done

echo "$((total - failed))/$total cases passed ($checks checks)"
[ "$failed" -eq 0 ]
