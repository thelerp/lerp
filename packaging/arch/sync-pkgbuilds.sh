#!/usr/bin/env bash
# Synchronize packaging/arch/stable/PKGBUILD (or all packaging outputs) from channels/stable.lock.
set -euo pipefail

SCRIPT_DIR=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
SYNC_PY="$SCRIPT_DIR/../sync.py"
LOCK_FILE="$SCRIPT_DIR/../../channels/stable.lock"
PKGBUILD_FILE=""
GEN_SRCINFO=0

while [ "$#" -gt 0 ]; do
    case "$1" in
        --lock)
            LOCK_FILE="${2:?--lock requires a path}"
            shift 2
            ;;
        --pkgbuild)
            PKGBUILD_FILE="${2:?--pkgbuild requires a path}"
            shift 2
            ;;
        --srcinfo)
            GEN_SRCINFO=1
            shift
            ;;
        -h|--help)
            cat <<'EOF'
Usage: sync-pkgbuilds.sh [--lock <channels/stable.lock>] [--pkgbuild <PKGBUILD>] [--srcinfo]
EOF
            exit 0
            ;;
        *)
            printf 'sync-pkgbuilds.sh: unknown argument: %s\n' "$1" >&2
            exit 2
            ;;
    esac
done

[ -f "$LOCK_FILE" ] || { printf 'sync-pkgbuilds.sh: missing %s\n' "$LOCK_FILE" >&2; exit 1; }

if [ -n "$PKGBUILD_FILE" ]; then
    [ -f "$PKGBUILD_FILE" ] || { printf 'sync-pkgbuilds.sh: missing %s\n' "$PKGBUILD_FILE" >&2; exit 1; }
    python3 "$SYNC_PY" --lock "$LOCK_FILE" --arch-stable-out "$PKGBUILD_FILE"
    TARGET_PKGBUILD="$PKGBUILD_FILE"
else
    python3 "$SYNC_PY" --lock "$LOCK_FILE"
    TARGET_PKGBUILD="$SCRIPT_DIR/stable/PKGBUILD"
fi

if [ "$GEN_SRCINFO" = 1 ]; then
    command -v makepkg >/dev/null 2>&1 || { printf 'sync-pkgbuilds.sh: makepkg not found\n' >&2; exit 1; }
    pkg_dir=$(dirname -- "$TARGET_PKGBUILD")
    (cd "$pkg_dir" && makepkg --printsrcinfo > .SRCINFO)
fi

printf 'Synchronized %s from %s\n' "$TARGET_PKGBUILD" "$LOCK_FILE"
