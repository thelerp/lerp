#!/bin/sh
# A missing Wayland socket must not start a crash loop.
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d "${TMPDIR:-/tmp}/lerp-start-test.XXXXXX")
socket_pid=""
cleanup() { [ -z "$socket_pid" ] || kill "$socket_pid" 2>/dev/null || true; rm -rf "$tmp"; }
trap cleanup EXIT INT TERM
mkdir -p "$tmp/bin" "$tmp/state" "$tmp/runtime" "$tmp/data" "$tmp/config" "$tmp/cache"
cat > "$tmp/bin/qs" <<'EOF'
#!/bin/sh
printf '%s\n' invoked > "$START_MARKER"
EOF
cat > "$tmp/bin/sleep" <<'EOF'
#!/bin/sh
exit 0
EOF
cat > "$tmp/bin/pgrep" <<'EOF'
#!/bin/sh
exit 1
EOF
cat > "$tmp/bin/dbus-update-activation-environment" <<'EOF'
#!/bin/sh
exit 0
EOF
cat > "$tmp/bin/hyprctl" <<'EOF'
#!/bin/sh
exit 1
EOF
cat > "$tmp/bin/awww-daemon" <<'EOF'
#!/bin/sh
exit 0
EOF
cat > "$tmp/bin/awww" <<'EOF'
#!/bin/sh
if [ "$1" = "query" ]; then
    exit 0
fi
[ -n "${AWWW_LOG:-}" ] && printf '%s\n' "$*" >> "$AWWW_LOG"
exit 0
EOF
chmod +x "$tmp/bin/"*
export XDG_BIN_HOME="$tmp/bin" XDG_STATE_HOME="$tmp/state" XDG_RUNTIME_DIR="$tmp/runtime"
export XDG_CONFIG_HOME="$tmp/config" XDG_DATA_HOME="$tmp/data" XDG_CACHE_HOME="$tmp/cache"
export LERP_USE_QUICKSHELL=1
unset HYPRLAND_INSTANCE_SIGNATURE DBUS_SESSION_BUS_ADDRESS
export WAYLAND_DISPLAY=missing START_MARKER="$tmp/started"
if ./bin/lerp-start >"$tmp/out" 2>&1; then
    echo "startup succeeded without a Wayland socket" >&2; exit 1
fi
grep -q 'Wayland socket did not become available' "$tmp/out"
[ ! -e "$START_MARKER" ] || { echo "startup launched Quickshell without Wayland" >&2; exit 1; }

# Wayland also permits an absolute socket path outside XDG_RUNTIME_DIR.
mkdir -p "$tmp/data/lerp/qml/Lerp/Settings"
touch "$tmp/data/lerp/qml/Lerp/Settings/qmldir"
dev=${LERP_DEV:-./build/tools/lerp-dev}
[ -x "$dev" ] || { echo "lerp-dev is not built (run sh tools/build-dev.sh)" >&2; exit 1; }
"$dev" socket-hold "$tmp/display" 30 >/dev/null &
socket_pid=$!
i=0
while [ ! -S "$tmp/display" ] && [ "$i" -lt 100 ]; do
    i=$((i + 1)); /bin/sleep 0.01
done
[ -S "$tmp/display" ] || { echo "could not create test Wayland socket" >&2; exit 1; }
export WAYLAND_DISPLAY="$tmp/display"
./bin/lerp-start >"$tmp/out" 2>&1 || { cat "$tmp/out" >&2; exit 1; }
[ -f "$START_MARKER" ] || { echo "startup did not accept an absolute Wayland socket" >&2; exit 1; }

# Fresh install (empty/missing awww cache) auto-applies bundled default dark/light raster wallpaper.
mkdir -p "$tmp/data/lerp/wallpapers"
printf 'dark\n' > "$tmp/data/lerp/wallpapers/lerp-dark.jpg"
printf 'light\n' > "$tmp/data/lerp/wallpapers/lerp-light.jpg"
export AWWW_LOG="$tmp/awww.log"
: > "$AWWW_LOG"
./bin/lerp-start >"$tmp/out" 2>&1 || { cat "$tmp/out" >&2; exit 1; }
i=0
while [ ! -s "$AWWW_LOG" ] && [ "$i" -lt 100 ]; do
    i=$((i + 1)); /bin/sleep 0.01
done
grep -qxF -- "img --transition-type none $tmp/data/lerp/wallpapers/lerp-dark.jpg" "$AWWW_LOG" \
    || { cat "$AWWW_LOG" >&2; echo "lerp-start did not apply default dark wallpaper on fresh install" >&2; exit 1; }

mkdir -p "$tmp/config/lerp"
printf '{"bar":{"darkMode":false}}\n' > "$tmp/config/lerp/config.json"
: > "$AWWW_LOG"
./bin/lerp-start >"$tmp/out" 2>&1 || { cat "$tmp/out" >&2; exit 1; }
i=0
while [ ! -s "$AWWW_LOG" ] && [ "$i" -lt 100 ]; do
    i=$((i + 1)); /bin/sleep 0.01
done
grep -qxF -- "img --transition-type none $tmp/data/lerp/wallpapers/lerp-light.jpg" "$AWWW_LOG" \
    || { cat "$AWWW_LOG" >&2; echo "lerp-start did not apply default light wallpaper when darkMode=false" >&2; exit 1; }

# Existing awww cache preserves `awww restore`.
mkdir -p "$tmp/cache/awww"
printf 'saved\n' > "$tmp/cache/awww/DP-1"
: > "$AWWW_LOG"
./bin/lerp-start >"$tmp/out" 2>&1 || { cat "$tmp/out" >&2; exit 1; }
i=0
while [ ! -s "$AWWW_LOG" ] && [ "$i" -lt 100 ]; do
    i=$((i + 1)); /bin/sleep 0.01
done
grep -qxF -- "restore" "$AWWW_LOG" \
    || { cat "$AWWW_LOG" >&2; echo "lerp-start did not call awww restore when cache exists" >&2; exit 1; }
rm -rf "$tmp/cache/awww" "$tmp/config/lerp/config.json"
unset AWWW_LOG

# When the compositor disappears before/during qs exit, lerp-start stops lerp-session.target.
cat > "$tmp/bin/systemctl" <<'EOF'
#!/bin/sh
printf '%s\n' "$*" >> "$SYSTEMCTL_LOG"
EOF
cat > "$tmp/bin/qs" <<'EOF'
#!/bin/sh
rm -f "$WAYLAND_DISPLAY"
exit 1
EOF
chmod +x "$tmp/bin/systemctl" "$tmp/bin/qs"
export SYSTEMCTL_LOG="$tmp/systemctl.log"
: > "$SYSTEMCTL_LOG"
./bin/lerp-start >"$tmp/out" 2>&1 || { cat "$tmp/out" >&2; exit 1; }
grep -qxF -- '--user stop lerp-session.target' "$SYSTEMCTL_LOG" \
    || { cat "$SYSTEMCTL_LOG" >&2; echo "lerp-start did not stop lerp-session.target on compositor shutdown" >&2; exit 1; }

echo "start-wayland: ok"
