#!/bin/sh
# Pure C++23 LerpKit, zero-QML, isolation, and security checks for lerp-greeter.
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
SRC_DIR="$ROOT/src"

fail=0
err() {
    echo "greeter-hardening: FAIL: $1" >&2
    fail=1
}

[ -d "$SRC_DIR/core" ] || err "missing src/core"
[ -d "$SRC_DIR/ui" ] || err "missing src/ui"
[ -f "$ROOT/CMakeLists.txt" ] || err "missing CMakeLists.txt"

qml_files=$(find "$ROOT" -maxdepth 4 -name '*.qml' -not -path "$ROOT/build/*" || true)
if [ -n "$qml_files" ]; then
    err "found obsolete QML files:\n$qml_files"
fi

forbidden_cpp=$(grep -rnE 'QQmlEngine|Qt6::Svg|QtQuick/private|using[[:space:]]+namespace[[:space:]]+lerp::kit::ui\b' "$SRC_DIR" "$ROOT/CMakeLists.txt" || true)
if [ -n "$forbidden_cpp" ]; then
    err "forbidden QML/SVG/private/namespace usage found:\n$forbidden_cpp"
fi

keyword_refs=$(grep -rnE 'hyprctl[[:space:]].*keyword\b|keyword[[:space:]]+(cursor|input):' "$SRC_DIR" "$ROOT/config" "$ROOT/bin" || true)
if [ -n "$keyword_refs" ]; then
    err "greeter uses removed hyprctl keyword IPC instead of hyprctl eval:\n$keyword_refs"
fi

# Live discovery (everything outside GreeterDiscovery.cpp preview helper) must never read $HOME or /home/.
home_refs=$(grep -rnE 'QDir::homePath|"/home/' "$SRC_DIR" --exclude='GreeterDiscovery.cpp' || true)
if [ -n "$home_refs" ]; then
    err "non-preview greeter source references HOME or /home:\n$home_refs"
fi

# Verify built binaries have zero direct QML linkage and zero unresolved symbols.
for BIN in "$ROOT/build/lerp-greeter" "$ROOT/build/lerp-lock"; do
    if [ -x "$BIN" ]; then
        bname=$(basename "$BIN")
        if command -v readelf >/dev/null 2>&1; then
            qml_needed=$(readelf -d "$BIN" | grep -i 'NEEDED.*qml' || true)
            if [ -n "$qml_needed" ]; then
                err "$bname directly links QML:\n$qml_needed"
            fi
        fi
        if command -v ldd >/dev/null 2>&1; then
            bad_syms=$(ldd -r "$BIN" 2>&1 | grep -iE 'undefined symbol|not found' || true)
            if [ -n "$bad_syms" ]; then
                err "$bname has unresolved symbols:\n$bad_syms"
            fi
        fi
    fi
done

[ "$fail" -eq 0 ] || exit 1
echo "greeter-hardening: ok"
