#!/bin/sh
# Build and install SettingsCore C++ QML modules and sync qml/Lerp/Core.
set -eu

root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
prefix="${XDG_DATA_HOME:-$HOME/.local/share}/lerp/qml"
build_args="--no-tests"

while [ $# -gt 0 ]; do
    case "$1" in
        --prefix)
            [ $# -ge 2 ] || { echo "install-core.sh: --prefix needs a directory" >&2; exit 2; }
            prefix=$2
            shift
            ;;
        --with-tests)
            build_args=""
            ;;
        -h|--help)
            echo "usage: install-core.sh [--prefix DIR] [--with-tests]"
            exit 0
            ;;
        *)
            echo "install-core.sh: unknown argument: $1" >&2
            exit 2
            ;;
    esac
    shift
done

# shellcheck disable=SC2086
sh "$root/settings-core/build.sh" $build_args --prefix "$prefix"

mkdir -p "$prefix"
dest="$prefix/LerpCore"
if command -v rsync >/dev/null 2>&1; then
    rsync -a --delete "$root/qml/Lerp/Core/" "$dest/"
else
    tmp="$prefix/.LerpCore.tmp.$$"
    old="$prefix/.LerpCore.old.$$"
    rm -rf "$tmp" "$old"
    cp -a "$root/qml/Lerp/Core" "$tmp"
    [ -e "$dest" ] && mv "$dest" "$old"
    if ! mv "$tmp" "$dest"; then
        [ -e "$old" ] && mv "$old" "$dest"
        echo "install-core.sh: could not install LerpCore into $dest" >&2
        exit 1
    fi
    rm -rf "$old"
fi

printf 'LerpCore installed to %s\n' "$dest"
