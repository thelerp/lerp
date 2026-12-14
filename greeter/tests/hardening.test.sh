#!/bin/sh
# Isolation, zero-HOME, qmldir, and qmllint checks for greeter backend + fallback.
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
QML_DIR="$ROOT/qml"

fail=0
err() {
    echo "greeter-hardening: FAIL: $1" >&2
    fail=1
}

[ -f "$QML_DIR/LerpGreeterBackend/qmldir" ] || err "missing LerpGreeterBackend/qmldir"
[ -f "$QML_DIR/LerpGreeterBackend/GreeterBackend.qml" ] || err "missing GreeterBackend.qml"
[ -f "$QML_DIR/fallback/shell.qml" ] || err "missing fallback/shell.qml"

offenders=$(grep -rnE '^[[:space:]]*\.?import[[:space:]]+(LerpCore|UI|SettingsCore|LerpSystem|LerpMedia|LerpFiles|LerpPlugins|LerpSurface)\b|^[[:space:]]*\.?import[[:space:]]+["'\'']\.\./' "$QML_DIR" --include='*.qml' --include='*.js' || true)
if [ -n "$offenders" ]; then
    err "greeter backend imports forbidden modules:\n$offenders"
fi

home_refs=$(grep -rnE 'Quickshell\.env\(["'\'']HOME["'\'']\)|/home/' "$QML_DIR" --include='*.qml' --include='*.js' || true)
if [ -n "$home_refs" ]; then
    err "greeter references HOME or /home:\n$home_refs"
fi

keyword_refs=$(grep -rnE 'hyprctl[[:space:]].*keyword\b|keyword[[:space:]]+(cursor|input):' "$QML_DIR" --include='*.qml' --include='*.js' || true)
if [ -n "$keyword_refs" ]; then
    err "greeter uses removed hyprctl keyword IPC instead of hyprctl eval:\n$keyword_refs"
fi

grep -q 'backend\.customUserMode' "$QML_DIR/fallback/shell.qml" || err "fallback/shell.qml missing customUserMode username input"
grep -q 'backend\.setCustomUsername' "$QML_DIR/fallback/shell.qml" || err "fallback/shell.qml missing setCustomUsername binding"
grep -q 'backend\.enterCustomUserMode' "$QML_DIR/fallback/shell.qml" || err "fallback/shell.qml missing enterCustomUserMode control"
grep -q 'backend\.selectUserByIndex' "$QML_DIR/fallback/shell.qml" || err "fallback/shell.qml missing selectUserByIndex control"
grep -q 'backend\.selectSession' "$QML_DIR/fallback/shell.qml" || err "fallback/shell.qml missing selectSession control"

QMLLINT=""
for c in /usr/lib/qt6/bin/qmllint /usr/lib64/qt6/bin/qmllint qmllint; do
    if command -v "$c" >/dev/null 2>&1 || [ -x "$c" ]; then
        QMLLINT=$c
        break
    fi
done
if [ -n "$QMLLINT" ]; then
    tmp=$(mktemp -d "${TMPDIR:-/tmp}/lerp-greeter-lint.XXXXXX")
    trap 'rm -rf "$tmp"' EXIT INT TERM
    out="$tmp/out"
    if ! "$QMLLINT" -I "$QML_DIR" \
        "$QML_DIR/LerpGreeterBackend/GreeterBackend.qml" \
        "$QML_DIR/fallback/shell.qml" >"$out" 2>&1 \
        || grep -Eq '^Error|error:' "$out"; then
        cat "$out" >&2
        err "qmllint reported errors in greeter backend"
    fi
fi

[ "$fail" -eq 0 ] || exit 1
echo "greeter-hardening: ok"
