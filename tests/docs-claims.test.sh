#!/bin/sh
# Guard against known-false claims in root-facing docs. The list is deliberately
# narrow: add a phrase only after the code proves it false and the docs are fixed.
set -eu

root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root"

files="README.md CONTRIBUTING.md SECURITY.md THIRD_PARTY_NOTICES.md"
files="$files $(find docs -type f -name '*.md' | sort)"

failed=0
check() {
    phrase=$1
    # shellcheck disable=SC2086  # paths are repository names without spaces
    if grep -RFn -- "$phrase" $files; then
        echo "docs-claims: forbidden phrase: $phrase" >&2
        failed=1
    fi
}

# Plugin counts and removed plugin assets.
check '22 built-ins'
check '22 built-in plugins'
check 'plugin-owned `ipcdemo`'

# Deleted Settings panes and adapter.
check '24 unreachable'
check '26 pane files'
check '26 pane QML files'
check 'unreachable dead code kept for cleanup'
check 'the remaining legacy pane files are unreachable'
check 'LegacyPage.qml is not reached'
check '`settings/SettingsWindow.qml` is **migrated**'
check 'trash, the Settings window.'

# Stale test and file counts.
check '24 Node source tests'
check '24 Node tests'
check '6 shell tests'
check '304 shell files'

require_in() {
    needle=$1
    file=$2
    label=$3
    if ! grep -Fq -- "$needle" "$file"; then
        echo "docs-claims: $label missing '$needle' in $file" >&2
        failed=1
    fi
}

require_same() {
    a=$1
    b=$2
    label=$3
    if ! cmp -s "$a" "$b"; then
        echo "docs-claims: $label drifted ($a vs $b)" >&2
        failed=1
    fi
}

# Derived check: every sibling repo referenced in manifest.toml is documented.
manifest_repos=$(sed -n 's/^[[:space:]]*repo[[:space:]]*=[[:space:]]*"\([^"]*\)".*/\1/p' manifest.toml | sort -u)
if [ -z "$manifest_repos" ]; then
    echo "docs-claims: failed to extract repo entries from manifest.toml" >&2
    failed=1
fi
for r in $manifest_repos; do
    require_in "$r" docs/architecture.md "manifest repo"
    require_in "$r" README.md "manifest repo"
done

core_dir=${LERP_CORE_DIR:-$root/../core}
mac_dir=${LERP_MAC_DIR:-$root/../mac}
greeter_dir=${LERP_GREETER_DIR:-$root/../greeter}

# Derived check: every C++ QML module URI in core/settings-core/CMakeLists.txt is documented.
if [ -f "$core_dir/settings-core/CMakeLists.txt" ]; then
    qml_modules=$(sed -n 's/^[[:space:]]*URI[[:space:]][[:space:]]*\([A-Za-z0-9_]*\).*/\1/p' "$core_dir/settings-core/CMakeLists.txt" | sort -u)
    if [ -z "$qml_modules" ]; then
        echo "docs-claims: failed to extract QML module URIs from $core_dir/settings-core/CMakeLists.txt" >&2
        failed=1
    fi
    for m in $qml_modules; do
        require_in "$m" docs/architecture.md "C++ QML module"
        require_in "$m" "$core_dir/README.md" "C++ QML module"
        require_in "$m" "$core_dir/settings-core/README.md" "C++ QML module"
    done
fi

# Boilerplate sync check across present sibling repos.
for d in "$core_dir" "$mac_dir" "$greeter_dir"; do
    [ -f "$d/CODE_OF_CONDUCT.md" ] &&
        require_same "$root/CODE_OF_CONDUCT.md" "$d/CODE_OF_CONDUCT.md" "CODE_OF_CONDUCT.md"
done

if [ -f "$core_dir/SECURITY.md" ] && [ -f "$mac_dir/SECURITY.md" ]; then
    require_same "$core_dir/SECURITY.md" "$mac_dir/SECURITY.md" "SECURITY.md"
    require_in 'thelerp/lerp' "$core_dir/SECURITY.md" "security policy pointer"
fi

if [ "$failed" -ne 0 ]; then
    echo "docs-claims: FAILED" >&2
    exit 1
fi
echo "docs-claims: ok"
