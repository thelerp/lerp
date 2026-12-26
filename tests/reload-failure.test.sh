#!/bin/sh
# Exercise failure reporting in bin/lerp-reload without contacting a live session.
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d "${TMPDIR:-/tmp}/lerp-reload-test.XXXXXX")
trap 'rm -rf "$tmp"' EXIT INT TERM
mkdir -p "$tmp/bin" "$tmp/sys" "$tmp/xdg-bin" "$tmp/state" "$tmp/runtime"
for tool in sh id date mkdir rm grep kill cat sed awk tr; do
    tpath=$(command -v "$tool" 2>/dev/null || true)
    [ -n "$tpath" ] && ln -sf "$tpath" "$tmp/sys/$tool"
done
cat >"$tmp/bin/hyprctl" <<'EOF'
#!/bin/sh
case "$# $*" in
    '1 version') exit "${FAKE_HYPR_VERSION:-0}" ;;
    '2 reload config-only')
        printf '%s\n' called > "$HYPR_MARKER"
        exit "${FAKE_RELOAD_STATUS:-0}" ;;
    *) exit 2 ;;
esac
EOF
cat >"$tmp/bin/sleep" <<'EOF'
#!/bin/sh
exit 0
EOF
cat >"$tmp/xdg-bin/lerp-shell-ctl" <<'EOF'
#!/bin/sh
case "${1:-}" in
    restart)
        [ "${FAKE_CTL_RESTART:-0}" = 0 ] || exit 1
        printf '%s\n' restarted > "$RELOAD_MARKER"
        exit 0
        ;;
    ping)
        exit "${FAKE_CTL_PING:-0}"
        ;;
    quit)
        exit 0
        ;;
    *) exit 1 ;;
esac
EOF
chmod +x "$tmp/bin/"* "$tmp/xdg-bin/lerp-shell-ctl"
export PATH="$tmp/bin:$tmp/sys" XDG_BIN_HOME="$tmp/xdg-bin" XDG_STATE_HOME="$tmp/state"
export XDG_CONFIG_HOME="$tmp/config" XDG_DATA_HOME="$tmp/data" XDG_RUNTIME_DIR="$tmp/runtime"
export RELOAD_MARKER="$tmp/started" HYPR_MARKER="$tmp/hypr-called"
export FAKE_HYPR_VERSION=0 FAKE_RELOAD_STATUS=1 FAKE_CTL_RESTART=0 FAKE_CTL_PING=0
unset LERP_SHELL_CTL 2>/dev/null || true

# 1. Hyprland reload failure still attempts shell restart and exits non-zero.
if ./bin/lerp-reload >"$tmp/out" 2>&1; then
    echo "reload reported success after hyprctl failed" >&2; exit 1
fi
grep -q 'Hyprland reload failed' "$tmp/out"
[ -f "$HYPR_MARKER" ] || { echo "config-only reload was not attempted" >&2; exit 1; }
[ -f "$RELOAD_MARKER" ] || { echo "shell restart was not attempted" >&2; exit 1; }

# 2. Missing lerp-shell binary when lerp-shell-ctl is absent exits non-zero with clear message.
rm -f "$tmp/xdg-bin/lerp-shell-ctl" "$HYPR_MARKER" "$RELOAD_MARKER"
FAKE_RELOAD_STATUS=0
export FAKE_RELOAD_STATUS
if ./bin/lerp-reload >"$tmp/out" 2>&1; then
    echo "reload reported success without lerp-shell binary" >&2; exit 1
fi
grep -q 'lerp-shell binary not found' "$tmp/out"

# 3. Unreachable Hyprland IPC aborts before attempting reload.
rm -f "$HYPR_MARKER"
FAKE_HYPR_VERSION=1
export FAKE_HYPR_VERSION
if ./bin/lerp-reload >"$tmp/out" 2>&1; then
    echo "reload proceeded with unreachable Hyprland IPC" >&2; exit 1
fi
grep -q 'Hyprland IPC is not reachable' "$tmp/out"
[ ! -e "$HYPR_MARKER" ] || { echo "hyprctl reload ran despite unreachable IPC" >&2; exit 1; }

echo "reload-failure: ok"
