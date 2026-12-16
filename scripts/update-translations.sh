#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Telly contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Rebuilds the translation templates in po/ from the source code.
#   po/telly.pot                          the app
#   po/plasma_applet_io.github.onuralpszr.telly.applet.pot   the Plasma tray widget
# Translations live next to them as po/<language>/<name>.po, which is what Weblate and
# ki18n_install expect. Run with --check to fail when the templates are out of date.

set -euo pipefail
cd "$(dirname "$0")/.."

KEYWORDS=(--keyword=i18n:1 --keyword=i18nc:1c,2 --keyword=i18np:1,2 --keyword=i18ncp:1c,2,3
          --keyword=ki18n:1 --keyword=ki18nc:1c,2 --keyword=ki18np:1,2 --keyword=ki18ncp:1c,2,3
          --keyword=xi18n:1 --keyword=xi18nc:1c,2)
COMMON=(--from-code=UTF-8 --no-wrap --add-comments=i18n --sort-by-file --package-name=telly
        --msgid-bugs-address=https://github.com/onuralpszr/telly/issues
        --copyright-holder="Telly contributors" "${KEYWORDS[@]}")

mkdir -p po
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

# gettext 1.0 prints a vc-mtime note for every file it looks up in git; keep real errors only.
xg() {
    local rc=0
    xgettext "$@" 2> "$WORK/err" || rc=$?
    grep -v '^vc-mtime' "$WORK/err" >&2 || true
    return $rc
}

# The app: C++ and its own QML window
xg "${COMMON[@]}" -C -o "$WORK/cpp.pot" src/*.cpp
xg "${COMMON[@]}" -L JavaScript -o "$WORK/qml.pot" src/qml/*.qml
msgcat --use-first "$WORK/cpp.pot" "$WORK/qml.pot" -o "$WORK/telly.pot"

# The tray widget has its own translation domain, like every Plasma widget
xg "${COMMON[@]}" -L JavaScript -o "$WORK/plasma_applet_io.github.onuralpszr.telly.applet.pot" src/plasmoid/contents/ui/*.qml

status=0
for pot in telly.pot plasma_applet_io.github.onuralpszr.telly.applet.pot; do
    # Compare only the strings, so a different gettext version does not count as a change.
    if [[ ${1:-} == --check ]]; then
        if ! diff -q <(grep -E '^(msgctxt|msgid) ' "$WORK/$pot") <(grep -E '^(msgctxt|msgid) ' "po/$pot" 2>/dev/null) >/dev/null; then
            echo "po/$pot is out of date, run scripts/update-translations.sh"
            status=1
        fi
    else
        cp "$WORK/$pot" "po/$pot"
        echo "po/$pot: $(grep -c '^msgid "' "po/$pot") strings"
    fi
done
exit $status
