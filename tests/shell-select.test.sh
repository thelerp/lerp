#!/bin/sh
# Offline test for bin/lerp-shell-select: symlink management, safe migration
# of a pre-split Lerp directory, refusal on conflict, and --status/--list.
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/lerp-shell-select.XXXXXX")
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

fail() { printf 'shell-select-test: %s\n' "$1" >&2; exit 1; }

mkdir -p "$TMP/home" "$TMP/config/quickshell" "$TMP/data" "$TMP/bin"
# Shim pgrep + lerp-start so tests never touch a real session.
cat >"$TMP/bin/pgrep" <<'SH'
#!/bin/sh
if [ "${FAKE_QS_RUNNING:-0}" = 1 ] && [ -n "${FAKE_QS_PID_FILE:-}" ] && [ -s "$FAKE_QS_PID_FILE" ]; then
    pid=$(cat "$FAKE_QS_PID_FILE")
    if kill -0 "$pid" 2>/dev/null; then
        case "$*" in
            *quickshell*) printf '%s\n' "$pid"; exit 0 ;;
        esac
    fi
fi
exit 1
SH
cat >"$TMP/bin/lerp-start" <<'SH'
#!/bin/sh
printf '%s\n' "$*" >"${RESTART_LOG:?}"
SH
chmod +x "$TMP/bin/pgrep" "$TMP/bin/lerp-start"

export HOME="$TMP/home"
export XDG_CONFIG_HOME="$TMP/config"
export XDG_DATA_HOME="$TMP/data"
export XDG_BIN_HOME="$TMP/bin"
export PATH="$TMP/bin:$PATH"
export RESTART_LOG="$TMP/restart.log"
export FAKE_QS_PID_FILE="$TMP/fake-qs.pid"

CLI="$ROOT/bin/lerp-shell-select"
QS="$XDG_CONFIG_HOME/quickshell"

# 1. Empty state.
"$CLI" --status | grep -q 'active: none' || fail 'empty status mismatch'
"$CLI" --list | grep -q 'no shells installed' || fail 'empty list mismatch'

# 2. Install Mac + a second shell LerpNext + non-shell LerpLock.
mkdir -p "$QS/Mac/ui" "$QS/LerpNext/ui" "$QS/LerpLock" "$QS/LerpSettings"
: >"$QS/Mac/shell.qml"
: >"$QS/Mac/ui/qmldir"
: >"$QS/LerpNext/shell.qml"
: >"$QS/LerpNext/ui/qmldir"
: >"$QS/LerpLock/shell.qml"
: >"$QS/LerpSettings/shell.qml"

# Select mac without a running shell.
"$CLI" mac >/dev/null
[ -L "$QS/Lerp" ] || fail 'Lerp is not a symlink'
[ "$(readlink "$QS/Lerp")" = "Mac" ] || fail 'Lerp did not point to Mac'
[ -L "$XDG_DATA_HOME/lerp/qml/UI" ] || fail 'UI symlink not created'
[ "$(readlink "$XDG_DATA_HOME/lerp/qml/UI")" = "$QS/Lerp/ui" ] || fail 'UI symlink target wrong'
[ ! -e "$RESTART_LOG" ] || fail 'lerp-start ran when qs was not running'

"$CLI" --status | grep -q 'active: mac' || fail 'status did not report mac'
list_out=$("$CLI" --list)
printf '%s\n' "$list_out" | grep -q '^\* mac' || fail 'list did not mark mac active'
printf '%s\n' "$list_out" | grep -q '^  next' || fail 'list did not include next'
if printf '%s\n' "$list_out" | grep -q 'LerpLock\|LerpSettings'; then
    fail 'list included LerpLock or LerpSettings'
fi

# Switch to next with fake running qs -> stops qs cleanly and launches lerp-start.
sleep 30 &
fake_qs_pid=$!
printf '%s\n' "$fake_qs_pid" >"$FAKE_QS_PID_FILE"
FAKE_QS_RUNNING=1 "$CLI" next >/dev/null
wait "$fake_qs_pid" 2>/dev/null || true
[ "$(readlink "$QS/Lerp")" = "LerpNext" ] || fail 'Lerp did not switch to LerpNext'
waits=0
while [ ! -s "$RESTART_LOG" ] && [ "$waits" -lt 20 ]; do
    sleep 0.05
    waits=$((waits + 1))
done
grep -q '^Lerp$' "$RESTART_LOG" || fail 'running qs was not restarted via lerp-start'
rm -f "$FAKE_QS_PID_FILE"

# 3. Conflict refusal: real Lerp dir -> refuse without deleting.
rm -rf "$QS/Lerp" "$RESTART_LOG"
mkdir -p "$QS/Lerp"
printf 'keep-me\n' >"$QS/Lerp/user-note.txt"
if "$CLI" mac >"$TMP/conflict.out" 2>"$TMP/conflict.err"; then
    fail 'conflict did not refuse'
fi
grep -q 'real directory' "$TMP/conflict.err" || fail 'conflict message unclear'
[ -d "$QS/Lerp" ] && [ ! -L "$QS/Lerp" ] || fail 'conflict modified Lerp directory'
grep -q 'keep-me' "$QS/Lerp/user-note.txt" || fail 'conflict deleted user file'

# 4. shell.toml discovery (id, display name, custom ui path) and --no-restart.
rm -rf "$QS/Lerp" "$QS/Mac" "$QS/LerpNext" "$RESTART_LOG"
mkdir -p "$QS/Mac/ui" "$QS/LerpShell/custom-ui"
: >"$QS/Mac/shell.qml"
: >"$QS/Mac/ui/qmldir"
cat >"$QS/Mac/shell.toml" <<'TOML'
id = "mac"
name = "Mac"
ui = "ui"
TOML
: >"$QS/LerpShell/shell.qml"
: >"$QS/LerpShell/custom-ui/qmldir"
cat >"$QS/LerpShell/shell.toml" <<'TOML'
id = "shell"
name = "Lerp Shell"
ui = "custom-ui"
TOML

"$CLI" mac >/dev/null
[ "$(readlink "$QS/Lerp")" = "Mac" ] || fail 'shell.toml id=mac did not select Mac'
[ "$(readlink "$XDG_DATA_HOME/lerp/qml/UI")" = "$QS/Lerp/ui" ] || fail 'shell.toml ui=ui wrong'
"$CLI" --status | grep -q 'active: mac' || fail 'status did not report shell.toml id'
"$CLI" --list | grep -q '^\* mac .*Mac$' || fail 'list did not display shell.toml name'

sleep 30 &
fake_qs_pid=$!
printf '%s\n' "$fake_qs_pid" >"$FAKE_QS_PID_FILE"
FAKE_QS_RUNNING=1 "$CLI" --no-restart shell >/dev/null
[ "$(readlink "$QS/Lerp")" = "LerpShell" ] || fail 'shell.toml id=shell did not select LerpShell'
[ "$(readlink "$XDG_DATA_HOME/lerp/qml/UI")" = "$QS/Lerp/custom-ui" ] || fail 'shell.toml custom ui link wrong'
[ ! -e "$RESTART_LOG" ] || fail '--no-restart still restarted shell'
kill "$fake_qs_pid" 2>/dev/null || true
wait "$fake_qs_pid" 2>/dev/null || true

echo "shell-select: ok"
