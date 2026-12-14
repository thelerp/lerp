#!/bin/sh
# Enforces Lerp's native module split, lazy-dlopen boundary, zero Qt private ABI,
# and Lerp.Core isolation from Lerp.SettingsBackend (zero Look-repo coupling).
set -eu

build_dir=${1:?usage: arch-contract.sh BUILD_DIR CORE_DIR}
core_dir=${2:?usage: arch-contract.sh BUILD_DIR CORE_DIR}

for bin in liblerpsystem.so liblerpsettingsbackend.so libsettingscore.so lerp-syshelper; do
    path="$build_dir/$bin"
    [ -e "$path" ] || { echo "arch-contract: missing $path" >&2; exit 1; }
    priv_syms=$(nm -D "$path" 2>/dev/null | grep 'Qt_6_PRIVATE_API' || true)
    if nm -D "$path" 2>/dev/null | grep -q '__ubsan_'; then
        # UBSan vptr checks emit typeinfo RTTI references for Qt Wayland interfaces.
        priv_syms=$(printf '%s\n' "$priv_syms" | grep -v '_ZTI' || true)
    fi
    if [ -n "$priv_syms" ]; then
        echo "arch-contract: forbidden Qt_6_PRIVATE_API symbol in $bin" >&2
        exit 1
    fi
done

for lib in liblerpsystem.so liblerpsettingsbackend.so; do
    if readelf -d "$build_dir/$lib" | grep -E 'NEEDED' \
        | grep -Eq 'libcups|libsane|libalpm|libflatpak|libavcodec|libavutil'; then
        echo "arch-contract: forbidden heavy optional DT_NEEDED in $lib" >&2
        exit 1
    fi
done

if grep -rnE '^\s*import\s+(Lerp\.SettingsBackend|LerpSettingsBackend)\b' "$core_dir/qml/Lerp/Core/" >/dev/null 2>&1; then
    echo "arch-contract: Lerp.Core must never import Lerp.SettingsBackend" >&2
    exit 1
fi

echo "arch-contract: ok"
