#!/usr/bin/env bash
# Synchronize packaging/arch/stable/PKGBUILD pins and pkgver from channels/stable.lock.
set -euo pipefail

SCRIPT_DIR=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
LOCK_FILE="$SCRIPT_DIR/../../channels/stable.lock"
PKGBUILD_FILE="$SCRIPT_DIR/stable/PKGBUILD"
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
[ -f "$PKGBUILD_FILE" ] || { printf 'sync-pkgbuilds.sh: missing %s\n' "$PKGBUILD_FILE" >&2; exit 1; }

python3 - "$LOCK_FILE" "$PKGBUILD_FILE" <<'PY'
import re
import sys
import tomllib

lock_path, pkgbuild_path = sys.argv[1:]
with open(lock_path, "rb") as f:
    lock = tomllib.load(f)

rel = str(lock.get("lerp_release", "0.1.0")).lstrip("v")
pins = {}
for name in ("lerp", "core", "mac", "greeter"):
    pins[name] = lock["repos"][name]["commit"]
for name in ("hyprlerp", "quicklerp", "greetlerp"):
    pins[name] = lock["packages"][name]["commit"]

text = open(pkgbuild_path, "r", encoding="utf-8").read()
text = re.sub(r"^pkgver=.*$", f"pkgver={rel}", text, flags=re.M)
text = re.sub(r"^pkgrel=.*$", "pkgrel=1", text, flags=re.M)
for name, sha in pins.items():
    text = re.sub(rf"^_{name}_commit=.*$", f"_{name}_commit={sha}", text, flags=re.M)

open(pkgbuild_path, "w", encoding="utf-8").write(text)
PY

if [ "$GEN_SRCINFO" = 1 ]; then
    command -v makepkg >/dev/null 2>&1 || { printf 'sync-pkgbuilds.sh: makepkg not found\n' >&2; exit 1; }
    pkg_dir=$(dirname -- "$PKGBUILD_FILE")
    (cd "$pkg_dir" && makepkg --printsrcinfo > .SRCINFO)
fi

printf 'Synchronized %s from %s\n' "$PKGBUILD_FILE" "$LOCK_FILE"
