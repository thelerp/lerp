#!/bin/sh
# Enforces Lerp's pure native C++23 module split, lazy-dlopen boundary, zero Qt
# private ABI, zero Qt6::Qml/Quick across all outputs, and zero Qt6Network/Qt6Gui/
# libgio in headless settings core, daemon, and CLI helpers.
set -eu

build_dir=${1:?usage: arch-contract.sh BUILD_DIR [CORE_DIR]}
core_dir=${2:-$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)}

for bin in \
    liblerp-settings-core.so \
    liblerp-system-core.so \
    liblerp-system-bridges.so \
    liblerp-files-core.so \
    lerp-syshelper \
    lerp-settingsd \
    lerp-sync-toolkits \
    lerp-config-ctl \
    lerp-icon-cache; do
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
    if readelf -d "$path" | grep -E 'NEEDED' | grep -Eq 'libQt6Qml|libQt6Quick'; then
        echo "arch-contract: forbidden Qt6Qml/Qt6Quick DT_NEEDED in $bin" >&2
        exit 1
    fi
done

for lib in liblerp-system-core.so liblerp-system-bridges.so; do
    if readelf -d "$build_dir/$lib" | grep -E 'NEEDED' \
        | grep -Eq 'libcups|libsane|libalpm|libflatpak|libavcodec|libavutil'; then
        echo "arch-contract: forbidden heavy optional DT_NEEDED in $lib" >&2
        exit 1
    fi
done

# Headless settings core, daemon, and CLI helpers must NEVER link Qt6Network, Qt6Gui, or libgio.
for bin in liblerp-settings-core.so lerp-settingsd lerp-sync-toolkits lerp-config-ctl; do
    if readelf -d "$build_dir/$bin" | grep -E 'NEEDED' | grep -Eq 'libQt6Network|libQt6Gui|libgio-2\.0'; then
        echo "arch-contract: forbidden Qt6Network/Qt6Gui/libgio DT_NEEDED in $bin" >&2
        exit 1
    fi
done

# No QML modules or liblerp-quick-items.so may be built in settings-core.
for forbidden in \
    qml \
    libsettingscore.so \
    liblerpfiles.so \
    liblerpplugins.so \
    liblerpsystem.so \
    liblerp-quick-items.so \
    liblerpsettingsbackend.so; do
    if [ -e "$build_dir/$forbidden" ]; then
        echo "arch-contract: forbidden legacy QML/Quick artifact $build_dir/$forbidden" >&2
        exit 1
    fi
done

# Dead QML tree must remain deleted.
if [ -e "$core_dir/qml" ]; then
    echo "arch-contract: forbidden legacy QML directory $core_dir/qml" >&2
    exit 1
fi

# Source tree must stay free of QML/Quick dependencies and settings-core header drift.
qml_hits=$(grep -rnE 'Qt6::Qml|Qt6::Quick|\bQT_QML_ELEMENT\b|\bQML_SINGLETON\b' \
    --include='CMakeLists.txt' --include='*.cmake' --include='*.h' --include='*.hpp' --include='*.cpp' --include='*.c' \
    "$core_dir/settings" "$core_dir/files" "$core_dir/system" "$core_dir/common" 2>/dev/null || true)
if [ -n "$qml_hits" ]; then
    echo "arch-contract: forbidden QML/Quick reference in core sources:" >&2
    printf '%s\n' "$qml_hits" >&2
    exit 1
fi

hdr_drift=$(grep -rnE '#include[[:space:]]*[<"][^>"]*settings-core/' \
    --include='*.h' --include='*.hpp' --include='*.cpp' --include='*.c' \
    "$core_dir/settings" "$core_dir/files" "$core_dir/system" "$core_dir/common" 2>/dev/null || true)
if [ -n "$hdr_drift" ]; then
    echo "arch-contract: forbidden lerp/core/settings-core header drift:" >&2
    printf '%s\n' "$hdr_drift" >&2
    exit 1
fi

# Pure native C++23 modules must contain zero Q_PROPERTY / Q_INVOKABLE
# (excluding any genuine D-Bus exported service classes).
meta_fail=0
for src_dir in "$core_dir/settings/src" "$core_dir/system/src" "$core_dir/files/src"; do
    [ -d "$src_dir" ] || continue
    while IFS= read -r src_file; do
        if grep -qE 'Q_CLASSINFO\("D-Bus Interface"' "$src_file"; then
            continue
        fi
        hits=$(grep -nE '\b(Q_PROPERTY|Q_INVOKABLE)\b' "$src_file" || true)
        if [ -n "$hits" ]; then
            echo "arch-contract: forbidden Q_PROPERTY/Q_INVOKABLE in $src_file:" >&2
            printf '%s\n' "$hits" >&2
            meta_fail=1
        fi
    done <<EOF
$(find "$src_dir" -type f \( -name '*.h' -o -name '*.hpp' -o -name '*.cpp' -o -name '*.c' \) | sort)
EOF
done
if [ "$meta_fail" -ne 0 ]; then
    exit 1
fi

gen_cmake="$core_dir/settings/cmake/GenerateTypedSettings.cmake"
if [ -f "$gen_cmake" ]; then
    gen_hits=$(grep -nE '\b(Q_OBJECT|Q_PROPERTY)\b' "$gen_cmake" || true)
    if [ -n "$gen_hits" ]; then
        echo "arch-contract: forbidden Q_OBJECT/Q_PROPERTY in $gen_cmake:" >&2
        printf '%s\n' "$gen_hits" >&2
        exit 1
    fi
fi

echo "arch-contract: ok"
