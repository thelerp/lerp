#!/bin/sh
# Offline test suite for core.
set -eu

root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root"

sh settings-core/build.sh --test

# Verify qml/Lerp/Core/qmldir header and every referenced QML file.
qmldir="qml/Lerp/Core/qmldir"
[ -f "$qmldir" ] || { echo "core tests: missing $qmldir" >&2; exit 1; }
first_line=$(head -n 1 "$qmldir")
if [ "$first_line" != "module Lerp.Core" ]; then
    echo "core tests: $qmldir must start with 'module Lerp.Core' (got: $first_line)" >&2
    exit 1
fi

qmldir_count=0
while IFS= read -r line || [ -n "$line" ]; do
    case "$line" in
        ""|\#*|module\ *|prefer\ *|classname\ *|plugin\ *|typeinfo\ *|depends\ *|import\ *|designersupported)
            continue
            ;;
    esac
    set -- $line
    file=""
    for tok in "$@"; do
        case "$tok" in
            *.qml|*.js) file=$tok ;;
        esac
    done
    [ -n "$file" ] || continue
    if [ ! -f "qml/Lerp/Core/$file" ]; then
        echo "core tests: $qmldir references missing file: qml/Lerp/Core/$file" >&2
        exit 1
    fi
    qmldir_count=$((qmldir_count + 1))
done < "$qmldir"
echo "qmldir: ok ($qmldir_count entries verified)"

# QML syntax check on every .qml file under qml/Lerp/Core/.
find_qt_tool() {
    for c in "$1" "/usr/lib/qt6/bin/$1" "/usr/lib64/qt6/bin/$1"; do
        if command -v "$c" >/dev/null 2>&1 || [ -x "$c" ]; then
            printf '%s' "$c"
            return 0
        fi
    done
    return 1
}

QMLFORMAT=${QMLFORMAT:-$(find_qt_tool qmlformat || true)}
QMLLINT=${QMLLINT:-$(find_qt_tool qmllint || true)}

if [ -z "$QMLFORMAT" ] && [ -z "$QMLLINT" ]; then
    echo "warning: neither qmlformat nor qmllint found; skipping QML syntax gate" >&2
else
    qml_tmp=$(mktemp -d "${TMPDIR:-/tmp}/lerp-core-qmlsyntax.XXXXXX")
    trap 'rm -rf "$qml_tmp"' EXIT INT TERM
    if command -v timeout >/dev/null 2>&1; then qml_timeout="timeout 30"; else qml_timeout=""; fi
    find qml/Lerp/Core -name '*.qml' -type f | sort > "$qml_tmp/files"
    qml_fail=0
    fmt_count=0
    lint_count=0
    run_qmllint_syntax() {
        out="$qml_tmp/qmllint.out"
        $qml_timeout "$QMLLINT" "$1" >"$out" 2>&1 || true
        ! grep -Eq '^Error|error:' "$out"
    }
    while IFS= read -r f; do
        case "$f" in
            qml/Lerp/Core/plugins/builtin/lerp.notifications/Service.qml|qml/Lerp/Core/DesktopToolsService.qml)
                if [ -n "$QMLLINT" ]; then
                    lint_count=$((lint_count + 1))
                    if ! run_qmllint_syntax "$f"; then
                        echo "QML syntax error (qmllint): $f" >&2
                        qml_fail=1
                    fi
                else
                    echo "warning: qmllint not found; $f not syntax-checked" >&2
                fi
                continue
                ;;
        esac
        if [ -n "$QMLFORMAT" ]; then
            fmt_count=$((fmt_count + 1))
            sed -E -e 's/\)[[:space:]]*:[[:space:]]*(void|var)[[:space:]]*\{/) {/' \
                -e 's/property list<([^>]+)> ([A-Za-z_][A-Za-z0-9_]*): \[([^]]*)\]/property list<\1> \2\n    Component.onCompleted: \2 = [\3]/' \
                -e '/^pragma ComponentBehavior:/d' "$f" > "$qml_tmp/check.qml"
            if ! $qml_timeout "$QMLFORMAT" "$qml_tmp/check.qml" >/dev/null 2>&1; then
                echo "QML syntax error (qmlformat): $f" >&2
                qml_fail=1
            fi
        else
            lint_count=$((lint_count + 1))
            if ! run_qmllint_syntax "$f"; then
                echo "QML syntax error (qmllint): $f" >&2
                qml_fail=1
            fi
        fi
    done < "$qml_tmp/files"
    [ "$qml_fail" -eq 0 ] || exit 1
    echo "qml syntax: $fmt_count files parsed by qmlformat, $lint_count by qmllint"
fi

echo "core: all tests passed"
