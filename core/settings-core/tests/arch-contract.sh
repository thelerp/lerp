#!/bin/sh
# Enforces Lerp's native module split, lazy-dlopen boundary, zero Qt private ABI,
# zero Qt6::Qml/Quick/Network in headless settings core & daemon, and Lerp.Core
# isolation from Lerp.SettingsBackend (zero Look-repo coupling).
set -eu

build_dir=${1:?usage: arch-contract.sh BUILD_DIR CORE_DIR}
core_dir=${2:?usage: arch-contract.sh BUILD_DIR CORE_DIR}

for bin in \
    liblerpsystem.so libsettingscore.so \
    liblerp-settings-core.so liblerp-system-core.so liblerp-system-bridges.so \
    lerp-syshelper lerp-settingsd lerp-sync-toolkits lerp-config-ctl; do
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

for lib in liblerpsystem.so liblerp-system-core.so liblerp-system-bridges.so; do
    if readelf -d "$build_dir/$lib" | grep -E 'NEEDED' \
        | grep -Eq 'libcups|libsane|libalpm|libflatpak|libavcodec|libavutil'; then
        echo "arch-contract: forbidden heavy optional DT_NEEDED in $lib" >&2
        exit 1
    fi
done

# Pure C++23 core libs & headless settings daemon must NEVER link Qml/Quick.
for bin in liblerp-settings-core.so liblerp-system-core.so liblerp-system-bridges.so \
           lerp-settingsd lerp-sync-toolkits lerp-config-ctl; do
    if readelf -d "$build_dir/$bin" | grep -E 'NEEDED' | grep -Eq 'libQt6Qml|libQt6Quick'; then
        echo "arch-contract: forbidden Qt6Qml/Qt6Quick DT_NEEDED in $bin" >&2
        exit 1
    fi
done

# Headless settings core, daemon, and sync helper must NEVER link Qt6Network, Qt6Gui, or libgio.
for bin in liblerp-settings-core.so lerp-settingsd lerp-sync-toolkits lerp-config-ctl; do
    if readelf -d "$build_dir/$bin" | grep -E 'NEEDED' | grep -Eq 'libQt6Network|libQt6Gui|libgio-2\.0'; then
        echo "arch-contract: forbidden Qt6Network/Qt6Gui/libgio DT_NEEDED in $bin" >&2
        exit 1
    fi
done

if [ -e "$build_dir/liblerpsettingsbackend.so" ] || [ -e "$build_dir/qml/Lerp/SettingsBackend" ]; then
    echo "arch-contract: legacy QML module Lerp.SettingsBackend must not be built" >&2
    exit 1
fi

if grep -rnE '^\s*import\s+(Lerp\.SettingsBackend|LerpSettingsBackend)\b' "$core_dir/qml/Lerp/Core/" >/dev/null 2>&1; then
    echo "arch-contract: Lerp.Core must never import Lerp.SettingsBackend" >&2
    exit 1
fi

echo "arch-contract: ok"
