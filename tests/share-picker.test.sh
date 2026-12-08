#!/bin/sh
# Offline tests for native lerp-share-picker IPC roundtrip, AppChooser portal wiring,
# and new native lerp-dev subcommands (shortcuts, ppm-pixel, probe-cap).
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
if [ ! -x "$ROOT/build/tools/lerp-dev" ] || [ ! -x "$ROOT/build/tools/tst_portal" ]; then
    sh "$ROOT/tools/build-dev.sh" >/dev/null
fi
LERP_DEV="$ROOT/build/tools/lerp-dev"

TMP=$(mktemp -d "${TMPDIR:-/tmp}/lerp-share-test.XXXXXX")
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

fail() {
    printf 'share-picker: %s\n' "$1" >&2
    exit 1
}

# 1. Verify POSIX sh wrappers have valid syntax and zero python3 references.
for script in "$ROOT/bin/lerp-share-picker" "$ROOT/bin/lerp-portal-globalshortcuts" "$ROOT/bin/lerp-capture"; do
    sh -n "$script" || fail "syntax error in $script"
    if grep -q 'python3' "$script"; then
        fail "python3 reference remains in $script"
    fi
done

# 2. Verify AppChooser interface wiring in native portal sources and portal setup.
grep -q 'org.freedesktop.impl.portal.AppChooser' "$ROOT/tools/lerp-portal/dbus_xml.h" \
    || fail "AppChooser missing from dbus_xml.h"
grep -q 'appchooser_prompt' "$ROOT/tools/lerp-portal/portal_backend.cpp" \
    || fail "appchooser_prompt missing from portal_backend.cpp"
grep -q 'appchooser_result' "$ROOT/tools/lerp-portal/portal_backend.cpp" \
    || fail "appchooser_result missing from portal_backend.cpp"
grep -q 'org.freedesktop.impl.portal.AppChooser=lerp' "$ROOT/bin/lerp-portal-setup" \
    || fail "AppChooser routing missing from bin/lerp-portal-setup"

# 3. Live Unix socket roundtrip for bin/lerp-share-picker (accept + cancel) via native QtTest.
"$ROOT/build/tools/tst_portal" sharePickerWrapperRoundtrip >/dev/null \
    || fail "sharePickerWrapperRoundtrip failed"

# 4. Verify lerp-dev ppm-pixel on a P6 PPM payload (including header comment).
hex=$(printf 'P6\n# comment\n1 1\n255\n\012\274\357' | "$LERP_DEV" ppm-pixel)
[ "$hex" = "#0ABCEF" ] || fail "ppm-pixel returned '$hex', expected '#0ABCEF'"

# 5. Verify lerp-dev shortcuts lifecycle (list, set, add, remove, restore) in throwaway XDG config.
CFG="$TMP/cfg"
mkdir -p "$CFG"
list_out=$(XDG_CONFIG_HOME="$CFG" HYPRLAND_INSTANCE_SIGNATURE="" "$LERP_DEV" shortcuts list)
printf '%s\n' "$list_out" | grep -q '"win.menubar"' || fail "shortcuts list missing win.menubar"

XDG_CONFIG_HOME="$CFG" HYPRLAND_INSTANCE_SIGNATURE="" \
    "$LERP_DEV" shortcuts set win.menubar "SUPER + M" true >/dev/null
grep -q 'SUPER + M' "$CFG/lerp/shortcuts.lua" || fail "shortcuts.lua missing updated chord"

add_out=$(XDG_CONFIG_HOME="$CFG" HYPRLAND_INSTANCE_SIGNATURE="" \
    "$LERP_DEV" shortcuts add "My Tool" "SUPER + F9" "notify-send hi")
cid=$(printf '%s\n' "$add_out" | sed -n 's/.*"id":"\(custom\.[0-9]*\)".*/\1/p')
[ -n "$cid" ] || fail "shortcuts add did not return custom id"
grep -q 'notify-send hi' "$CFG/lerp/shortcuts.lua" || fail "shortcuts.lua missing custom command"

XDG_CONFIG_HOME="$CFG" HYPRLAND_INSTANCE_SIGNATURE="" \
    "$LERP_DEV" shortcuts remove "$cid" >/dev/null
if grep -q 'notify-send hi' "$CFG/lerp/shortcuts.lua"; then
    fail "shortcuts remove did not remove custom command"
fi

XDG_CONFIG_HOME="$CFG" HYPRLAND_INSTANCE_SIGNATURE="" \
    "$LERP_DEV" shortcuts restore >/dev/null
if grep -q 'SUPER + M' "$CFG/lerp/shortcuts.lua"; then
    fail "shortcuts restore did not clear overridden chord"
fi

# 6. Verify lerp-dev probe-cap returns non-zero for an unprivileged regular file.
touch "$TMP/plain"
if "$LERP_DEV" probe-cap "$TMP/plain" cap_sys_admin; then
    fail "probe-cap unexpectedly succeeded on plain file"
fi

echo "share-picker: ok"
