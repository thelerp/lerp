#!/bin/sh
# Unit and integration tests for native C++/Qt6 lerp-portal, wrappers, and AUR lerp-user-setup.
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
if [ ! -x "$ROOT/build/tools/lerp-portal" ] || [ ! -x "$ROOT/build/tools/tst_portal" ]; then
    sh "$ROOT/tools/build-dev.sh" >/dev/null
fi

TMP=$(mktemp -d "${TMPDIR:-/tmp}/lerp-portal-test.XXXXXX")
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

fail() {
    printf 'portal: %s\n' "$1" >&2
    exit 1
}

# 1. Run native QtTest suite for lerp-portal (stores, keymaps, background,
#    shell_bridge, global_shortcuts, remote_desktop, wallpaper, app_chooser, screensaver).
"$ROOT/build/tools/tst_portal" >/dev/null || fail "tst_portal failed"

# 2. Verify lean linkage on lerp-portal (NO Qt6Gui / Wayland / GL).
if command -v ldd >/dev/null 2>&1; then
    libs=$(ldd "$ROOT/build/tools/lerp-portal" 2>/dev/null || true)
    case "$libs" in
        *libQt6Gui*) fail "lerp-portal must not link libQt6Gui" ;;
    esac
    case "$libs" in
        *libQt6DBus*) ;;
        *) fail "lerp-portal missing libQt6DBus" ;;
    esac
fi

# 3. Verify zero-Python POSIX launcher wrapper syntax and no lib/lerp_portal left behind.
sh -n "$ROOT/bin/lerp-portal-globalshortcuts" || fail "wrapper syntax error"
if grep -q 'python3' "$ROOT/bin/lerp-portal-globalshortcuts"; then
    fail "bin/lerp-portal-globalshortcuts still references python3"
fi
[ ! -d "$ROOT/lib/lerp_portal" ] || fail "legacy lib/lerp_portal directory still exists"

# 4. Live D-Bus smoke test (when dbus-run-session and dbus-send are installed).
if command -v dbus-run-session >/dev/null 2>&1 && command -v dbus-send >/dev/null 2>&1; then
    mkdir -p "$TMP/dbus-cfg/lerp" "$TMP/dbus-rt"
    chmod 700 "$TMP/dbus-rt"
    cat > "$TMP/dbus-cfg/lerp/global-shortcuts.json" <<'JSON'
{
  "apps": {
    "org.example.WireTest": {
      "ptt": { "description": "Old Desc", "trigger": "CTRL+ALT+p" }
    }
  }
}
JSON
    dbus-run-session -- sh -c '
        set -eu
        export XDG_CONFIG_HOME="$1" XDG_RUNTIME_DIR="$2" LERP_PORTAL="$3"
        "$4" >/dev/null 2>&1 &
        pid=$!
        trap "kill $pid 2>/dev/null || true; wait $pid 2>/dev/null || true" EXIT
        i=0
        while [ "$i" -lt 30 ]; do
            if dbus-send --session --print-reply \
                --dest=org.freedesktop.impl.portal.desktop.lerp \
                /org/freedesktop/portal/desktop \
                org.freedesktop.DBus.Peer.Ping >/dev/null 2>&1; then
                break
            fi
            sleep 0.05
            i=$((i + 1))
        done
        intro=$(dbus-send --session --print-reply \
            --dest=org.freedesktop.impl.portal.desktop.lerp \
            /org/freedesktop/portal/desktop \
            org.freedesktop.DBus.Introspectable.Introspect)
        for iface in GlobalShortcuts RemoteDesktop Wallpaper Background AppChooser Screenshot; do
            printf "%s\n" "$intro" | grep -q "org.freedesktop.impl.portal.$iface"
        done
        dbus-send --session --print-reply \
            --dest=org.freedesktop.ScreenSaver \
            /org/freedesktop/ScreenSaver \
            org.freedesktop.ScreenSaver.GetActive | grep -q "boolean false"
        if command -v gdbus >/dev/null 2>&1; then
            if gdbus call --session \
                --dest org.freedesktop.impl.portal.desktop.lerp \
                --object-path /org/freedesktop/portal/desktop \
                --method org.freedesktop.impl.portal.GlobalShortcuts.CreateSession \
                /org/freedesktop/portal/desktop/request/1/t0 \
                /org/freedesktop/portal/desktop/session/1/s0 \
                "org.example.WireTest" "{}" >/dev/null 2>&1; then
                echo "direct portal call without org.freedesktop.portal.Desktop unexpectedly succeeded" >&2
                exit 1
            fi
        fi
        kill "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true

        export LERP_PORTAL_ALLOW_TEST_CALLER=1
        "$4" >/dev/null 2>&1 &
        pid=$!
        i=0
        while [ "$i" -lt 30 ]; do
            if dbus-send --session --print-reply \
                --dest=org.freedesktop.impl.portal.desktop.lerp \
                /org/freedesktop/portal/desktop \
                org.freedesktop.DBus.Peer.Ping >/dev/null 2>&1; then
                break
            fi
            sleep 0.05
            i=$((i + 1))
        done
        if command -v gdbus >/dev/null 2>&1; then
            gdbus call --session \
                --dest org.freedesktop.impl.portal.desktop.lerp \
                --object-path /org/freedesktop/portal/desktop \
                --method org.freedesktop.impl.portal.GlobalShortcuts.CreateSession \
                /org/freedesktop/portal/desktop/request/1/t1 \
                /org/freedesktop/portal/desktop/session/1/s1 \
                "org.example.WireTest" "{}" >/dev/null
            bind_out=$(gdbus call --session \
                --dest org.freedesktop.impl.portal.desktop.lerp \
                --object-path /org/freedesktop/portal/desktop \
                --method org.freedesktop.impl.portal.GlobalShortcuts.BindShortcuts \
                /org/freedesktop/portal/desktop/request/1/t2 \
                /org/freedesktop/portal/desktop/session/1/s1 \
                "[(\"ptt\", {\"description\": <\"Push to Talk\">, \"preferred_trigger\": <\"CTRL+ALT+p\">})]" \
                "" "{}")
            printf "%s\n" "$bind_out" | grep -q "Push to Talk"
            printf "%s\n" "$bind_out" | grep -q "Ctrl+Alt+P"
        fi
    ' _ "$TMP/dbus-cfg" "$TMP/dbus-rt" "$ROOT/build/tools/lerp-portal" \
        "$ROOT/bin/lerp-portal-globalshortcuts" || fail "live D-Bus smoke test failed"
fi

# 5. AUR lerp-user-setup preserves hyprland.lua user block, hypridle.conf, and conf.d/99-local.lua.
AUR_TMP="$TMP/aur"
mkdir -p "$AUR_TMP/prefix/desktop/config/hypr/conf.d" "$AUR_TMP/prefix/current/bin" \
    "$AUR_TMP/cfg/lerp/hypr/conf.d" "$AUR_TMP/data" "$AUR_TMP/state" "$AUR_TMP/bin" "$AUR_TMP/home"
printf '2.0.0\n' > "$AUR_TMP/prefix/.aur-version"
cat > "$AUR_TMP/prefix/desktop/config/hypr/hyprland.lua" <<'EOF'
-- upstream v2
-- >>> Lerp user block >>>
-- placeholder
-- <<< Lerp user block <<<
EOF
printf '%s\n' '-- upstream lerp v2' > "$AUR_TMP/prefix/desktop/config/hypr/lerp.lua"
printf '%s\n' 'general { lock_cmd = upstream }' > "$AUR_TMP/prefix/desktop/config/hypr/hypridle.conf"
printf '%s\n' '-- upstream 99-local' > "$AUR_TMP/prefix/desktop/config/hypr/conf.d/99-local.lua"

cat > "$AUR_TMP/cfg/lerp/hypr/hyprland.lua" <<'EOF'
-- old v1
-- >>> Lerp user block >>>
local my_aur_setting = 99
-- <<< Lerp user block <<<
EOF
printf '%s\n' 'general { lock_cmd = mine }' > "$AUR_TMP/cfg/lerp/hypr/hypridle.conf"
printf '%s\n' '-- my local overrides' > "$AUR_TMP/cfg/lerp/hypr/conf.d/99-local.lua"

if [ -x "$ROOT/build/tools/lerp-dev" ]; then
    ln -sf "$ROOT/build/tools/lerp-dev" "$AUR_TMP/prefix/current/bin/lerp-dev"
fi

env HOME="$AUR_TMP/home" \
    XDG_CONFIG_HOME="$AUR_TMP/cfg" \
    XDG_DATA_HOME="$AUR_TMP/data" \
    XDG_STATE_HOME="$AUR_TMP/state" \
    XDG_BIN_HOME="$AUR_TMP/bin" \
    HYPRLERP_ROOT="$AUR_TMP/prefix" \
    sh "$ROOT/packaging/aur/lerp-bin/lerp-user-setup" --force

grep -qF 'local my_aur_setting = 99' "$AUR_TMP/cfg/lerp/hypr/hyprland.lua" \
    || { cat "$AUR_TMP/cfg/lerp/hypr/hyprland.lua" >&2; fail "lerp-user-setup wiped hyprland.lua user block"; }
if [ -x "$ROOT/build/tools/lerp-dev" ]; then
    grep -qF -- '-- upstream v2' "$AUR_TMP/cfg/lerp/hypr/hyprland.lua" \
        || { cat "$AUR_TMP/cfg/lerp/hypr/hyprland.lua" >&2; fail "lerp-user-setup did not update hyprland.lua template"; }
fi
grep -qxF 'general { lock_cmd = mine }' "$AUR_TMP/cfg/lerp/hypr/hypridle.conf" \
    || { cat "$AUR_TMP/cfg/lerp/hypr/hypridle.conf" >&2; fail "lerp-user-setup overwrote hypridle.conf"; }
grep -qxF -- '-- my local overrides' "$AUR_TMP/cfg/lerp/hypr/conf.d/99-local.lua" \
    || { cat "$AUR_TMP/cfg/lerp/hypr/conf.d/99-local.lua" >&2; fail "lerp-user-setup overwrote conf.d/99-local.lua"; }

echo "portal: ok"
