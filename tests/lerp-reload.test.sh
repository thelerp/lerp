#!/bin/sh
# Sandboxed tests for bin/lerp-reload (native lerp-shell / lerp-shell-ctl workflow).
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/lerp-reload-suite.XXXXXX")
trap 'rm -rf "$TMP"' EXIT INT TERM

PASS=0
FAIL=0

ok() {
    PASS=$((PASS + 1))
    printf 'ok %d - %s\n' "$PASS" "$1"
}

not_ok() {
    FAIL=$((FAIL + 1))
    printf 'not ok %d - %s\n' "$((PASS + FAIL))" "$1" >&2
    if [ "$#" -gt 1 ] && [ -f "$2" ]; then
        sed 's/^/    /' "$2" >&2
    fi
}

export HOME="$TMP/home"
export XDG_CONFIG_HOME="$TMP/config"
export XDG_DATA_HOME="$TMP/data"
export XDG_STATE_HOME="$TMP/state"
export XDG_BIN_HOME="$TMP/xdg-bin"
export XDG_CACHE_HOME="$TMP/cache"
export XDG_RUNTIME_DIR="$TMP/runtime"
mkdir -p "$HOME" "$XDG_CONFIG_HOME" "$XDG_DATA_HOME" "$XDG_STATE_HOME" \
    "$XDG_BIN_HOME" "$XDG_CACHE_HOME" "$XDG_RUNTIME_DIR" "$TMP/bin" "$TMP/sys"
chmod 700 "$XDG_RUNTIME_DIR"
unset HYPRLAND_INSTANCE_SIGNATURE LERP_SHELL_CTL 2>/dev/null || true

for tool in sh id date mkdir rm grep kill cat sed awk tr nohup; do
    tpath=$(command -v "$tool" 2>/dev/null || true)
    [ -n "$tpath" ] && ln -sf "$tpath" "$TMP/sys/$tool"
done

export CALLS="$TMP/calls.log"
export SHELL_STARTED="$TMP/shell-started.log"

cat > "$TMP/bin/sleep" <<'EOF'
#!/bin/sh
printf 'sleep|%s\n' "$*" >> "$CALLS"
exit 0
EOF

cat > "$TMP/bin/hyprctl" <<'EOF'
#!/bin/sh
printf 'hyprctl|%s\n' "$*" >> "$CALLS"
case "$*" in
    version) exit "${FAKE_HYPRCTL_VERSION:-1}" ;;
    reload|"reload config-only") exit "${FAKE_HYPRCTL_RELOAD:-0}" ;;
    *) exit 2 ;;
esac
EOF

cat > "$TMP/xdg-bin/lerp-shell-ctl" <<'EOF'
#!/bin/sh
printf 'ctl|%s\n' "$*" >> "$CALLS"
case "${1:-}" in
    restart)
        exit "${FAKE_CTL_RESTART:-0}"
        ;;
    ping)
        if [ -f "$TMP_ROOT/ping-fail" ]; then
            exit 1
        fi
        exit "${FAKE_CTL_PING:-0}"
        ;;
    quit)
        : > "$TMP_ROOT/ping-fail"
        exit 0
        ;;
    *)
        exit 1
        ;;
esac
EOF

cat > "$TMP/xdg-bin/lerp-shell" <<'EOF'
#!/bin/sh
printf 'shell:start\n' >> "$SHELL_STARTED"
rm -f "$TMP_ROOT/ping-fail"
EOF

chmod 755 "$TMP/bin/"* "$TMP/xdg-bin/"*

export PATH="$TMP/bin:$TMP/sys"
export TMP_ROOT="$TMP"

reset_case() {
    : > "$CALLS"
    rm -f "$SHELL_STARTED" "$TMP/ping-fail" "$TMP/out" "$TMP/err"
    unset HYPRLAND_INSTANCE_SIGNATURE 2>/dev/null || true
    rm -rf "$XDG_RUNTIME_DIR/hypr"
}

# ── (a) Unreachable Hyprland IPC aborts without touching lerp-shell ──────────

reset_case
FAKE_HYPRCTL_VERSION=1 FAKE_HYPRCTL_RELOAD=0 FAKE_CTL_RESTART=0 FAKE_CTL_PING=0
export FAKE_HYPRCTL_VERSION FAKE_HYPRCTL_RELOAD FAKE_CTL_RESTART FAKE_CTL_PING

if "$ROOT/bin/lerp-reload" >"$TMP/out" 2>"$TMP/err"; then
    not_ok "unreachable IPC exits non-zero" "$TMP/out"
else
    ok "unreachable IPC exits non-zero"
fi

if grep -q 'Hyprland IPC is not reachable' "$TMP/out"; then
    ok "unreachable IPC explains failure"
else
    not_ok "unreachable IPC explains failure" "$TMP/out"
fi

if ! grep -q '^ctl|' "$CALLS" && [ ! -e "$SHELL_STARTED" ]; then
    ok "unreachable IPC leaves lerp-shell untouched"
else
    not_ok "unreachable IPC leaves lerp-shell untouched" "$CALLS"
fi

# ── (b) Normal reload uses config-only and lerp-shell-ctl restart ────────────

reset_case
FAKE_HYPRCTL_VERSION=0 FAKE_HYPRCTL_RELOAD=0 FAKE_CTL_RESTART=0 FAKE_CTL_PING=0
export FAKE_HYPRCTL_VERSION FAKE_HYPRCTL_RELOAD FAKE_CTL_RESTART FAKE_CTL_PING

if "$ROOT/bin/lerp-reload" >"$TMP/out" 2>"$TMP/err"; then
    ok "normal reload succeeds via lerp-shell-ctl restart"
else
    not_ok "normal reload succeeds via lerp-shell-ctl restart" "$TMP/out"
fi

if grep -qx 'hyprctl|reload config-only' "$CALLS"; then
    ok "default reload invokes hyprctl reload config-only"
else
    not_ok "default reload invokes hyprctl reload config-only" "$CALLS"
fi

if grep -qx 'ctl|restart' "$CALLS" && grep -qx 'ctl|ping' "$CALLS"; then
    ok "normal reload calls lerp-shell-ctl restart and waits for ping"
else
    not_ok "normal reload calls lerp-shell-ctl restart and waits for ping" "$CALLS"
fi

if grep -q 'lerp-reload: done' "$TMP/out"; then
    ok "normal reload prints completion banner"
else
    not_ok "normal reload prints completion banner" "$TMP/out"
fi

# ── (c) --full and --dry-run and -h flags ────────────────────────────────────

reset_case
if "$ROOT/bin/lerp-reload" --full >"$TMP/out" 2>"$TMP/err" && grep -qx 'hyprctl|reload' "$CALLS"; then
    ok "--full invokes full hyprctl reload"
else
    not_ok "--full invokes full hyprctl reload" "$CALLS"
fi

reset_case
if "$ROOT/bin/lerp-reload" --dry-run >"$TMP/out" 2>"$TMP/err" \
    && grep -q 'would run hyprctl reload config-only, refresh titlebars, and restart lerp-shell' "$TMP/out" \
    && [ ! -s "$CALLS" ]; then
    ok "--dry-run prints plan without invoking tools"
else
    not_ok "--dry-run prints plan without invoking tools" "$TMP/out"
fi

reset_case
if "$ROOT/bin/lerp-reload" -h >"$TMP/out" 2>"$TMP/err" && grep -q 'usage: lerp-reload' "$TMP/out"; then
    ok "-h prints usage"
else
    not_ok "-h prints usage" "$TMP/out"
fi

# ── (d) Fallback when ctl restart fails while shell is running (quit + launch)

reset_case
FAKE_HYPRCTL_VERSION=0 FAKE_HYPRCTL_RELOAD=0 FAKE_CTL_RESTART=1 FAKE_CTL_PING=0
export FAKE_HYPRCTL_VERSION FAKE_HYPRCTL_RELOAD FAKE_CTL_RESTART FAKE_CTL_PING

if "$ROOT/bin/lerp-reload" >"$TMP/out" 2>"$TMP/err"; then
    ok "fallback quit + relaunch succeeds when ctl restart fails"
else
    not_ok "fallback quit + relaunch succeeds when ctl restart fails" "$TMP/out"
fi

if grep -qx 'ctl|quit' "$CALLS"; then
    ok "fallback sends ctl quit to running shell"
else
    not_ok "fallback sends ctl quit to running shell" "$CALLS"
fi

i=0
while [ ! -s "$SHELL_STARTED" ] && [ "$i" -lt 100 ]; do
    i=$((i + 1))
    /bin/sleep 0.01
done
if [ -s "$SHELL_STARTED" ]; then
    ok "fallback launches lerp-shell binary"
else
    not_ok "fallback launches lerp-shell binary" "$TMP/out"
fi

# ── (e) Hyprland reload failure still restarts shell and exits non-zero ──────

reset_case
FAKE_HYPRCTL_VERSION=0 FAKE_HYPRCTL_RELOAD=1 FAKE_CTL_RESTART=0 FAKE_CTL_PING=0
export FAKE_HYPRCTL_VERSION FAKE_HYPRCTL_RELOAD FAKE_CTL_RESTART FAKE_CTL_PING

if "$ROOT/bin/lerp-reload" >"$TMP/out" 2>"$TMP/err"; then
    not_ok "hyprctl reload failure exits non-zero" "$TMP/out"
else
    ok "hyprctl reload failure exits non-zero"
fi

if grep -qx 'ctl|restart' "$CALLS"; then
    ok "hyprctl reload failure still restarts lerp-shell"
else
    not_ok "hyprctl reload failure still restarts lerp-shell" "$CALLS"
fi

printf '\n%d passed, %d failed\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]
