#!/usr/bin/env bash
# Packages /opt/lerp + required Qt 6.12.1 runtime files into a relocatable .tar.zst:
# - Excludes host-ABI libraries (glibc, Mesa/Vulkan/DRM/VA-API, PAM, PipeWire, Pulse, Polkit, GLib)
# - Sets relative $ORIGIN DT_RUNPATH on all ELFs (zero LD_LIBRARY_PATH pollution)
# - Ships newest-wins abi-shims helper for libstdc++, libgcc_s, libgomp
# - Runs an automated ABI boundary & ldd audit before archiving
set -euo pipefail

# shellcheck source=common.sh
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

SRC_PREFIX="${SRC_PREFIX:-/opt/lerp}"
QT_ROOT="${QT_ROOT:-/opt/qt/6.12.1/gcc_64}"
OUT_FILE="${OUT_FILE:-/out/lerp-runtime-x86_64.tar.zst}"

STAGE=$(mktemp -d "${TMPDIR:-/tmp}/lerp-runtime-stage.XXXXXX")
trap 'rm -rf "$STAGE"' EXIT
mkdir -p "$STAGE"/{bin,libexec,lib,lib/lerpkit,lib-fallback,abi-shims,qml,plugins,share}

is_host_abi_lib() {
    case "$1" in
        # glibc / POSIX / NSS
        linux-vdso.so.*|ld-linux-*.so.*|libc.so.*|libm.so.*|libmvec.so.*|libdl.so.*|librt.so.*|libpthread.so.*|libresolv.so.*|libutil.so.*|libnsl.so.*|libanl.so.*|libcrypt.so.*|libnss_*.so.*)
            return 0 ;;
        # Host-preferred libraries managed via lib-fallback + abi-shims
        # (libmagic.so.1 must match the host's magic.mgc database version)
        libstdc++.so.*|libgcc_s.so.*|libgomp.so.*|libmagic.so.*)
            return 0 ;;
        # GPU / Mesa / Vulkan / DRM / GBM / GLVND / VA-API
        libEGL.so.*|libGLESv2.so.*|libGLESv1_CM.so.*|libGL.so.*|libGLX.so.*|libOpenGL.so.*|libGLdispatch.so.*|libgbm.so.*|libdrm.so.*|libdrm_*.so.*|libvulkan.so.*|libva.so.*|libva-drm.so.*)
            return 0 ;;
        # Seat / Auth / Systemd / Audio / Polkit / Security
        libudev.so.*|libsystemd.so.*|libpam.so.*|libpam_misc.so.*|libseat.so.*|libdbus-1.so.*|libpipewire-0.3.so.*|libpulse.so.*|libpolkit-agent-1.so.*|libpolkit-gobject-1.so.*|libaudit.so.*|libcap.so.*|libcap-ng.so.*|libselinux.so.*|libseccomp.so.*)
            return 0 ;;
        # Base desktop C ABI
        libglib-2.0.so.*|libgobject-2.0.so.*|libgio-2.0.so.*|libgmodule-2.0.so.*|libfontconfig.so.*|libfreetype.so.*|libexpat.so.*|libz.so.*|libffi.so.*|libX11.so.*|libX11-xcb.so.*|libXau.so.*|libXdmcp.so.*|libXext.so.*|libXrender.so.*|libXfixes.so.*|libXrandr.so.*|libxcb.so.*|libuuid.so.*|libmount.so.*|libblkid.so.*|libpcre2-8.so.*|libgpg-error.so.*|libgcrypt.so.*)
            return 0 ;;
        *)
            return 1 ;;
    esac
}

step "1. Staging binaries, plugins, and share assets"
for bin in \
    Hyprland start-hyprland hyprctl \
    lerp-dev lerp-portal lerp-dialog-fallback \
    lerp-settingsd lerp-sync-toolkits lerp-config-ctl lerp-icon-cache \
    lerp-shell lerp-shell-ctl \
    lerpkit-pool lerpkit-worker lerpkit-launch lerp-thumb-worker \
    lerp-greeter lerp-lock lerp-greeter-session lerp-greeter-run lerp-greeter-sync \
    lerp-settings lerp-files lerp-chooser lerp-capture lerp-view \
    lerp-calc lerp-edit lerp-archive lerp-media lerp-sysmon \
    awww awww-daemon cliphist lua luac greetd agreety; do
    if [ -e "$SRC_PREFIX/bin/$bin" ] || [ -L "$SRC_PREFIX/bin/$bin" ]; then
        cp -a "$SRC_PREFIX/bin/$bin" "$STAGE/bin/"
    fi
done
[ -e "$STAGE/bin/Hyprland" ] && ln -sfn Hyprland "$STAGE/bin/hyprland"

for qsb in "$QT_ROOT/bin/qsb" "$QT_ROOT/libexec/qsb"; do
    if [ -x "$qsb" ]; then
        cp -a "$qsb" "$STAGE/bin/qsb"
        break
    fi
done

[ -d "$SRC_PREFIX/libexec" ] && cp -a "$SRC_PREFIX/libexec/." "$STAGE/libexec/"
for lib in \
    liblerp-settings-core.so \
    liblerp-files-core.so \
    liblerp-system-core.so \
    liblerp-system-bridges.so \
    liblerpkit.so \
    liblerpkit-qt-shim.so; do
    cp -a "$SRC_PREFIX/lib"/${lib}* "$STAGE/lib/" 2>/dev/null || true
done
if [ -d "$SRC_PREFIX/lib/lerpkit" ]; then
    for plugin in "$SRC_PREFIX/lib/lerpkit"/liblerpkit-*.so; do
        [ -e "$plugin" ] && cp -a "$plugin" "$STAGE/lib/lerpkit/"
    done
fi
[ -d "$SRC_PREFIX/qml" ] && cp -a "$SRC_PREFIX/qml/." "$STAGE/qml/"

for qm in QtQml QtQuick QtMultimedia Qt5Compat Qt; do
    [ -d "$QT_ROOT/qml/$qm" ] && cp -a "$QT_ROOT/qml/$qm" "$STAGE/qml/"
done

for pl in platforms wayland-decoration-client wayland-graphics-integration-client \
          wayland-shell-integration imageformats iconengines tls networkinformation \
          multimedia qmltooling xcbglintegrations; do
    [ -d "$QT_ROOT/plugins/$pl" ] && cp -a "$QT_ROOT/plugins/$pl" "$STAGE/plugins/"
done

for sdir in hypr xdg-desktop-portal dbus-1 libinput applications systemd lerp-greeter lerp; do
    [ -d "$SRC_PREFIX/share/$sdir" ] && cp -a "$SRC_PREFIX/share/$sdir" "$STAGE/share/"
done

# Stage the C++23 LerpKit, LerpCore & LerpPluginSDK headers & CMake packages so
# users and CI can build native apps and plugins against /opt/lerp/current on any distro.
mkdir -p "$STAGE/include/lerp" "$STAGE/lib/cmake"
[ -d "$SRC_PREFIX/include/lerp/kit" ] && cp -a "$SRC_PREFIX/include/lerp/kit" "$STAGE/include/lerp/"
[ -d "$SRC_PREFIX/include/lerp/core" ] && cp -a "$SRC_PREFIX/include/lerp/core" "$STAGE/include/lerp/"
if [ -d "$SRC_PREFIX/include/lerp/shell/plugins" ]; then
    mkdir -p "$STAGE/include/lerp/shell"
    cp -a "$SRC_PREFIX/include/lerp/shell/plugins" "$STAGE/include/lerp/shell/"
fi
for cmake_pkg in LerpKit LerpCore LerpPluginSDK; do
    [ -d "$SRC_PREFIX/lib/cmake/$cmake_pkg" ] && cp -a "$SRC_PREFIX/lib/cmake/$cmake_pkg" "$STAGE/lib/cmake/"
done

cat > "$STAGE/bin/qt.conf" <<'EOF'
[Paths]
Prefix = ..
Libraries = lib
Plugins = plugins
QmlImports = qml
EOF

if [ -d "$STAGE/qml/Lerp/Files" ]; then
    cat > "$STAGE/qml/Lerp/Files/qt.conf" <<'EOF'
[Paths]
Prefix = ../../..
Libraries = lib
Plugins = plugins
QmlImports = qml
EOF
fi

[ -f "$STAGE/plugins/platforms/libqoffscreen.so" ] || die "Qt offscreen platform plugin missing from $STAGE/plugins/platforms"
[ -f "$STAGE/plugins/imageformats/libqsvg.so" ] || die "Qt SVG imageformat plugin missing from $STAGE/plugins/imageformats"

step "2. Copying fallback runtime libraries (GCC 15 + libmagic)"
for libname in libstdc++.so.6 libgcc_s.so.1 libgomp.so.1; do
    src_lib=$(gcc-15 -print-file-name="$libname")
    [ -f "$src_lib" ] && cp -L "$(readlink -f "$src_lib")" "$STAGE/lib-fallback/$libname"
done
for magic_cand in /usr/lib/x86_64-linux-gnu/libmagic.so.1 /lib/x86_64-linux-gnu/libmagic.so.1 /usr/lib64/libmagic.so.1 /usr/lib/libmagic.so.1; do
    if [ -f "$magic_cand" ]; then
        cp -L "$(readlink -f "$magic_cand")" "$STAGE/lib-fallback/libmagic.so.1"
        break
    fi
done

step "3. Resolving non-host shared libraries into $STAGE/lib"
export LD_LIBRARY_PATH="$SRC_PREFIX/lib:$QT_ROOT/lib"

copy_deps_pass() {
    local copied=0 elf soname arrow path _rest
    while IFS= read -r -d '' elf; do
        file -b "$elf" | grep -q 'ELF' || continue
        while read -r soname arrow path _rest; do
            [ "$arrow" = "=>" ] && [[ "$path" == /* ]] || continue
            soname="${soname##*/}"
            is_host_abi_lib "$soname" && continue
            if [ ! -e "$STAGE/lib/$soname" ]; then
                cp -L "$path" "$STAGE/lib/$soname"
                copied=$((copied + 1))
            fi
        done < <(ldd "$elf" 2>/dev/null || true)
    done < <(find "$STAGE/bin" "$STAGE/libexec" "$STAGE/lib" "$STAGE/qml" "$STAGE/plugins" -type f -print0)
    printf '%d' "$copied"
}

for pass in 1 2 3 4 5 6 7 8; do
    n=$(copy_deps_pass)
    echo "  pass $pass: copied $n shared libraries"
    [ "$n" -eq 0 ] && break
done

find "$STAGE" \( -name '*.a' -o -name '*.la' -o -name '*.debug' -o -name '*.prl' \) -delete

step "4. Patching DT_RUNPATH with relative \$ORIGIN"
patch_elf() {
    local elf=$1
    local rel_dir prefix_up='$ORIGIN'
    rel_dir=$(dirname -- "${elf#"$STAGE"/}")
    if [ "$rel_dir" != "." ]; then
        local -a parts
        IFS=/ read -ra parts <<< "$rel_dir"
        for _ in "${parts[@]}"; do
            prefix_up="$prefix_up/.."
        done
    fi
    # Resolves:
    # - bin/*, libexec/* -> $ORIGIN/../abi-shims:$ORIGIN/../lib:$ORIGIN
    # - lib/*.so*        -> $ORIGIN/../abi-shims:$ORIGIN/../lib:$ORIGIN
    # - lib/lerpkit/*.so -> $ORIGIN/../../abi-shims:$ORIGIN/../../lib:$ORIGIN
    patchelf --set-rpath "${prefix_up}/abi-shims:${prefix_up}/lib:\$ORIGIN" "$elf" 2>/dev/null || true
}

while IFS= read -r -d '' elf; do
    case "$elf" in "$STAGE/lib-fallback/"*) continue ;; esac
    file -b "$elf" | grep -q 'ELF' || continue
    patch_elf "$elf"
done < <(find "$STAGE" -type f -print0)

step "5. Installing newest-wins ABI shim initializer"
cat > "$STAGE/bin/lerp-init-abi-shims" <<'EOF'
#!/bin/sh
# Symlinks bundled libstdc++/libgcc_s/libgomp into abi-shims/ only when newer than host.
set -eu

SELF_DIR=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
RUNTIME_ROOT=$(dirname -- "$SELF_DIR")
FALLBACK_DIR="$RUNTIME_ROOT/lib-fallback"
SHIM_DIR="$RUNTIME_ROOT/abi-shims"
mkdir -p "$SHIM_DIR"

max_sym() {
    [ -r "$1" ] || { printf '0\n'; return; }
    grep -aoE "$2" "$1" 2>/dev/null | sort -V | tail -n 1 || printf '0\n'
}

version_gt() {
    [ "$1" = "$2" ] && return 1
    [ "$(printf '%s\n%s\n' "$1" "$2" | sort -V | tail -n 1)" = "$1" ]
}

find_host_lib() {
    for dir in /usr/lib/x86_64-linux-gnu /lib/x86_64-linux-gnu /usr/lib64 /lib64 /usr/lib /lib; do
        if [ -r "$dir/$1" ]; then
            printf '%s\n' "$dir/$1"
            return 0
        fi
    done
    return 1
}

shim_one() {
    name=$1 pattern=$2
    bundled="$FALLBACK_DIR/$name"
    [ -r "$bundled" ] || return 0
    host=$(find_host_lib "$name" || true)
    if [ -z "$host" ] || version_gt "$(max_sym "$bundled" "$pattern")" "$(max_sym "$host" "$pattern")"; then
        ln -sfn "../lib-fallback/$name" "$SHIM_DIR/$name"
    else
        rm -f "$SHIM_DIR/$name"
    fi
}

shim_if_missing() {
    name=$1
    bundled="$FALLBACK_DIR/$name"
    [ -r "$bundled" ] || return 0
    if find_host_lib "$name" >/dev/null 2>&1; then
        rm -f "$SHIM_DIR/$name"
    else
        ln -sfn "../lib-fallback/$name" "$SHIM_DIR/$name"
    fi
}

shim_one libstdc++.so.6 'GLIBCXX_3\.4\.[0-9]+'
shim_one libgcc_s.so.1 'GCC_[0-9]+\.[0-9]+(\.[0-9]+)?'
shim_one libgomp.so.1 'GOMP_[0-9]+\.[0-9]+(\.[0-9]+)?'
shim_if_missing libmagic.so.1
EOF
chmod 755 "$STAGE/bin/lerp-init-abi-shims"
"$STAGE/bin/lerp-init-abi-shims"

step "6. ABI Boundary Audit"
violations=0
for f in "$STAGE/lib"/*.so*; do
    [ -e "$f" ] || continue
    bn=$(basename -- "$f")
    if is_host_abi_lib "$bn"; then
        echo "ABI VIOLATION: forbidden host library bundled: $bn" >&2
        violations=$((violations + 1))
    fi
done
[ "$violations" -eq 0 ] || exit 1

unset LD_LIBRARY_PATH
missing=0
checked=0
audit_elf_ldd() {
    local target=$1
    [ -f "$target" ] || return 0
    file -b "$target" | grep -q 'ELF' || return 0
    checked=$((checked + 1))
    local out
    out=$(ldd -r "$target" 2>&1 || true)
    if printf '%s\n' "$out" | grep -qE 'not found|undefined symbol'; then
        echo "ABI/SYMBOL FAILURE in $target:" >&2
        printf '%s\n' "$out" | grep -E 'not found|undefined symbol' >&2
        missing=$((missing + 1))
    fi
}

for target in "$STAGE/bin"/* "$STAGE/libexec"/*; do
    [ -L "$target" ] && continue
    audit_elf_ldd "$target"
done
for lib in \
    "$STAGE/lib/liblerp-settings-core.so" \
    "$STAGE/lib/liblerp-files-core.so" \
    "$STAGE/lib/liblerp-system-core.so" \
    "$STAGE/lib/liblerp-system-bridges.so" \
    "$STAGE/lib/liblerpkit.so.1" \
    "$STAGE/lib/liblerpkit-qt-shim.so.1"; do
    [ -e "$lib" ] && audit_elf_ldd "$(readlink -f "$lib")"
done
for plugin in "$STAGE/lib/lerpkit"/liblerpkit-*.so; do
    [ -e "$plugin" ] && audit_elf_ldd "$plugin"
done
[ "$missing" -eq 0 ] || exit 1
echo "ABI audit passed: 0 forbidden host libs, 0 missing/undefined symbols across ${checked} ELFs without LD_LIBRARY_PATH"

rm -f "$STAGE/abi-shims"/*

step "7. Archiving -> $OUT_FILE"
pack_tar_zst "$STAGE" "$OUT_FILE"
du -sh "$STAGE" "$STAGE/lib" "$STAGE/lib/lerpkit" "$STAGE/qml" "$STAGE/plugins" "$STAGE/bin"
