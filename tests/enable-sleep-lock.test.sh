#!/bin/sh
# Unit tests for lerp-dev enable-sleep-lock quoting/auto-heal and
# native lerp-portal ScreenSaverService PrepareForSleep delay inhibitor.
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
if [ ! -x "$ROOT/build/tools/lerp-dev" ] || [ ! -x "$ROOT/build/tools/tst_portal" ]; then
    sh "$ROOT/tools/build-dev.sh" >/dev/null
fi
LERP_DEV="$ROOT/build/tools/lerp-dev"

TMP=$(mktemp -d "${TMPDIR:-/tmp}/lerp-sleep-lock.XXXXXX")
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

fail() {
    printf 'enable-sleep-lock: %s\n' "$1" >&2
    exit 1
}

hook='sh "/home/example/.config/quickshell/LerpLock/lock-via-ipc.sh" --wait'
conf="$TMP/hypridle.conf"

# 1. Clean hypridle.conf already containing the sleep-lock hook is idempotent across repeated logins.
cat >"$conf" <<EOF
general {
    before_sleep_cmd = loginctl lock-session; $hook
}
EOF
before=$(cat "$conf")
"$LERP_DEV" enable-sleep-lock "$conf" "$hook"
[ "$(cat "$conf")" = "$before" ] || fail "clean hypridle.conf was modified: $(cat "$conf")"
"$LERP_DEV" enable-sleep-lock "$conf" "$hook"
[ "$(cat "$conf")" = "$before" ] || fail "clean hypridle.conf not idempotent on second run"

# 2. Quoted path without --wait gets --wait appended AFTER closing quote.
cat >"$conf" <<'EOF'
general {
    before_sleep_cmd = sh "${XDG_CONFIG_HOME:-$HOME/.config}/quickshell/LerpLock/lock-via-ipc.sh"
}
EOF
"$LERP_DEV" enable-sleep-lock "$conf" "$hook"
want='    before_sleep_cmd = sh "${XDG_CONFIG_HOME:-$HOME/.config}/quickshell/LerpLock/lock-via-ipc.sh" --wait'
grep -qxF "$want" "$conf" || fail "double-quoted path wrong: $(cat "$conf")"
after=$(cat "$conf")
"$LERP_DEV" enable-sleep-lock "$conf" "$hook"
[ "$(cat "$conf")" = "$after" ] || fail "double-quoted path not idempotent: $(cat "$conf")"

# 3. Single-quoted path without --wait gets --wait AFTER closing quote.
cat >"$conf" <<'EOF'
general {
    before_sleep_cmd = sh '/opt/lerp/lock-via-ipc.sh'
}
EOF
"$LERP_DEV" enable-sleep-lock "$conf" "$hook"
grep -qxF "    before_sleep_cmd = sh '/opt/lerp/lock-via-ipc.sh' --wait" "$conf" \
    || fail "single-quoted path wrong: $(cat "$conf")"

# 4. Auto-heal previously corrupted hooks (both single and repeated corruptions).
for bad in \
    'sh "${XDG_CONFIG_HOME:-$HOME/.config}/quickshell/LerpLock/lock-via-ipc.sh --wait" --wait' \
    'sh "${XDG_CONFIG_HOME:-$HOME/.config}/quickshell/LerpLock/lock-via-ipc.sh --wait --wait" --wait' \
    'sh "${XDG_CONFIG_HOME:-$HOME/.config}/quickshell/LerpLock/lock-via-ipc.sh --wait"'
do
    printf 'general {\n    before_sleep_cmd = %s\n}\n' "$bad" >"$conf"
    "$LERP_DEV" enable-sleep-lock "$conf" "$hook"
    grep -qxF "$want" "$conf" || fail "failed to heal ($bad): $(cat "$conf")"
    "$LERP_DEV" enable-sleep-lock "$conf" "$hook"
    grep -qxF "$want" "$conf" || fail "healed line drifted on repeat ($bad): $(cat "$conf")"
done

# 5. Unquoted path without --wait upgrades cleanly and stays idempotent.
cat >"$conf" <<'EOF'
general {
    before_sleep_cmd = sh /opt/lerp/lock-via-ipc.sh
}
EOF
"$LERP_DEV" enable-sleep-lock "$conf" "$hook"
grep -qxF '    before_sleep_cmd = sh /opt/lerp/lock-via-ipc.sh --wait' "$conf" \
    || fail "unquoted path wrong: $(cat "$conf")"
"$LERP_DEV" enable-sleep-lock "$conf" "$hook"
grep -qxF '    before_sleep_cmd = sh /opt/lerp/lock-via-ipc.sh --wait' "$conf" \
    || fail "unquoted path not idempotent: $(cat "$conf")"

# 6. Native lerp-portal ScreenSaverService PrepareForSleep delay inhibitor & wake DPMS test.
"$ROOT/build/tools/tst_portal" screenSaverPrepareForSleepAndWakeDpms >/dev/null \
    || fail "native PrepareForSleep test failed"

echo "enable-sleep-lock: ok"
