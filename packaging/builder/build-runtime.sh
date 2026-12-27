#!/usr/bin/env bash
# Builds all Lerp runtime components inside lerp-builder-deps:ubuntu2404 into /opt/lerp.
# Uses portable -march=x86-64-v2 flags and never mutates /src.
set -euo pipefail

# shellcheck source=common.sh
source "$(dirname -- "${BASH_SOURCE[0]}")/common.sh"

PREFIX="${PREFIX:-/opt/lerp}"
QT_ROOT="${QT_ROOT:-/opt/qt/6.12.1/gcc_64}"
SRC_ROOT="${SRC_ROOT:-/src}"
WORK="${WORK:-/tmp/lerp-runtime-build}"
JOBS="${JOBS:-$(nproc)}"
ARCH_FLAGS="${LERP_ARCH_FLAGS:--march=x86-64-v2 -mtune=generic}"

export PATH="/opt/cargo/bin:${QT_ROOT}/bin:${QT_ROOT}/libexec:${PREFIX}/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"
export PKG_CONFIG_PATH="${PREFIX}/lib/pkgconfig:${PREFIX}/share/pkgconfig:${QT_ROOT}/lib/pkgconfig"
export CMAKE_PREFIX_PATH="${PREFIX}:${QT_ROOT}"
export LD_LIBRARY_PATH="${PREFIX}/lib:${QT_ROOT}/lib"
export LDFLAGS="-L${PREFIX}/lib"
export CC=gcc-15
export CXX=g++-15

mkdir -p "$WORK/bin-cache" "$PREFIX"/{bin,lib,libexec,qml,share}

clone_pinned() {
    local url=$1 dest=$2 rev=$3
    if [ ! -d "$dest/.git" ]; then
        rm -rf "$dest"
        git clone "$url" "$dest"
    fi
    git -C "$dest" checkout -f "$rev"
}

cmake_configure_once() {
    local src=$1 build=$2
    shift 2
    if [ ! -f "$build/build.ninja" ]; then
        cmake -S "$src" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release "$@"
    fi
}

# 0. aquamarine (rebuild if source checkout is present so Hyprland ABI always matches)
if [ "${SKIP_AQUAMARINE:-0}" != 1 ] && [ -f "$SRC_ROOT/aquamarine/CMakeLists.txt" ]; then
    step "Building aquamarine"
    mkdir -p "$WORK/aquamarine-src"
    if [ ! -f "$WORK/aquamarine-src/CMakeLists.txt" ]; then
        tar -C "$SRC_ROOT/aquamarine" --exclude=.git --exclude='./build*' -cf - . \
            | tar -C "$WORK/aquamarine-src" -xf -
    fi
    cmake_configure_once "$WORK/aquamarine-src" "$WORK/aquamarine-build" \
        -DCMAKE_CXX_FLAGS="$ARCH_FLAGS" \
        -DCMAKE_C_FLAGS="$ARCH_FLAGS" \
        -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        -DCMAKE_INSTALL_LIBDIR=lib
    cmake --build "$WORK/aquamarine-build" -j"$JOBS"
    cmake --install "$WORK/aquamarine-build"
fi

# 1. hyprlerp (copied out so shader generation never dirties /src)
if [ "${SKIP_HYPRLERP:-0}" != 1 ]; then
    step "Building hyprlerp"
    mkdir -p "$WORK/hyprlerp-src"
    if [ ! -f "$WORK/hyprlerp-src/CMakeLists.txt" ]; then
        tar -C "$SRC_ROOT/hyprlerp" --exclude=.git --exclude='./build*' -cf - . \
            | tar -C "$WORK/hyprlerp-src" -xf -
    fi

    cmake_configure_once "$WORK/hyprlerp-src" "$WORK/hyprlerp-build" \
        -DCMAKE_CXX_FLAGS="$ARCH_FLAGS" \
        -DCMAKE_C_FLAGS="$ARCH_FLAGS" \
        -DCMAKE_EXE_LINKER_FLAGS="-L${PREFIX}/lib" \
        -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        -DCMAKE_INSTALL_LIBDIR=lib \
        -DNO_HYPRPM=ON \
        -DNO_UWSM=ON \
        -DBUILD_TESTING=OFF
    cmake --build "$WORK/hyprlerp-build" -j"$JOBS"
    cmake --install "$WORK/hyprlerp-build"
    rm -f "$PREFIX/share/hypr"/wall*.png
fi

# 2. quicklerp (Lerp Quickshell fork, Qt 6.12.1)
if [ "${SKIP_QUICKSHELL:-0}" != 1 ]; then
    step "Building quicklerp"
    if [ -d "$SRC_ROOT/quicklerp" ]; then
        mkdir -p "$WORK/quickshell-src"
        if [ ! -f "$WORK/quickshell-src/CMakeLists.txt" ]; then
            tar -C "$SRC_ROOT/quicklerp" --exclude=.git --exclude='./build*' -cf - . \
                | tar -C "$WORK/quickshell-src" -xf -
        fi
    else
        clone_pinned https://github.com/thelerp/quicklerp.git \
            "$WORK/quickshell-src" b14673545f80d7dd4d8d040f527626f11f939ff0
    fi

    cmake_configure_once "$WORK/quickshell-src" "$WORK/quickshell-build" \
        -DCMAKE_CXX_FLAGS="$ARCH_FLAGS" \
        -DCMAKE_C_FLAGS="$ARCH_FLAGS" \
        -DCMAKE_EXE_LINKER_FLAGS="-L${PREFIX}/lib" \
        -DCMAKE_SHARED_LINKER_FLAGS="-L${PREFIX}/lib" \
        -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        -DCMAKE_INSTALL_LIBDIR=lib \
        -DDISTRIBUTOR="Lerp Runtime" \
        -DDISTRIBUTOR_DEBUGINFO_AVAILABLE=NO \
        -DINSTALL_QML_PREFIX=qml \
        -DX11=OFF \
        -DI3=OFF \
        -DCRASH_HANDLER=OFF \
        -DBUILD_TESTING=OFF
    cmake --build "$WORK/quickshell-build" -j"$JOBS"
    cmake --install "$WORK/quickshell-build"
fi

# 3. core pure C++23 native libraries & daemons (in-tree under lerp/core)
if [ "${SKIP_SETTINGSCORE:-0}" != 1 ]; then
    step "Building lerp/core"
    CORE_SRC="$SRC_ROOT/lerp/core"
    [ -f "$CORE_SRC/CMakeLists.txt" ] || CORE_SRC="$SRC_ROOT/core"
    rm -f "$PREFIX/lib"/libsettingscore*.so* "$PREFIX/lib"/liblerpfiles*.so* \
          "$PREFIX/lib"/liblerpplugins*.so* "$PREFIX/lib"/liblerpsystem*.so* \
          "$PREFIX/lib"/liblerpsettingsbackend*.so*
    cmake_configure_once "$CORE_SRC" "$WORK/settings-core-build" \
        -DCMAKE_CXX_FLAGS="$ARCH_FLAGS" \
        -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_PREFIX_PATH="${PREFIX};${QT_ROOT}" \
        -DSETTINGSCORE_BUILD_TESTS=OFF \
        -DSETTINGSCORE_SCHEMA_DIR="$CORE_SRC/settings/schema"
    cmake --build "$WORK/settings-core-build" -j"$JOBS"
    cmake --install "$WORK/settings-core-build"
    for lib in liblerp-settings-core.so liblerp-files-core.so liblerp-system-core.so liblerp-system-bridges.so; do
        [ -e "$PREFIX/lib/$lib" ] || die "lerp/core did not install $PREFIX/lib/$lib"
    done
    for bin in lerp-settingsd lerp-sync-toolkits lerp-config-ctl lerp-icon-cache; do
        [ -x "$PREFIX/bin/$bin" ] || die "lerp/core did not install $PREFIX/bin/$bin"
    done
fi

# 4. lerpkit (pure C++23 LerpKit UI SDK, standby worker pool, thumbnail worker)
if [ "${SKIP_LERPKIT:-0}" != 1 ]; then
    LERPKIT_SRC="$SRC_ROOT/lerpkit"
    if [ -f "$LERPKIT_SRC/CMakeLists.txt" ]; then
        step "Building lerpkit"
        cmake_configure_once "$LERPKIT_SRC" "$WORK/lerpkit-build" \
            -DCMAKE_CXX_FLAGS="$ARCH_FLAGS" \
            -DCMAKE_C_FLAGS="$ARCH_FLAGS" \
            -DCMAKE_EXE_LINKER_FLAGS="-L${PREFIX}/lib" \
            -DCMAKE_SHARED_LINKER_FLAGS="-L${PREFIX}/lib" \
            -DCMAKE_INSTALL_PREFIX="$PREFIX" \
            -DCMAKE_INSTALL_LIBDIR=lib \
            -DCMAKE_PREFIX_PATH="${PREFIX};${QT_ROOT}" \
            -DLERPKIT_BUILD_TESTS=OFF \
            -DLERPKIT_BUILD_SHOWCASE=OFF
        cmake --build "$WORK/lerpkit-build" -j"$JOBS"
        cmake --install "$WORK/lerpkit-build"
    else
        die "missing lerpkit source at $LERPKIT_SRC"
    fi
fi

# 5. lerp/shell (pure C++23 LerpKit desktop shell + lerp-shell-ctl)
if [ "${SKIP_SHELL:-0}" != 1 ]; then
    SHELL_SRC="$SRC_ROOT/lerp/shell"
    [ -f "$SHELL_SRC/CMakeLists.txt" ] || SHELL_SRC="$SRC_ROOT/shell"
    if [ -f "$SHELL_SRC/CMakeLists.txt" ]; then
        step "Building lerp/shell"
        cmake_configure_once "$SHELL_SRC" "$WORK/lerp-shell-build" \
            -DCMAKE_CXX_FLAGS="$ARCH_FLAGS" \
            -DCMAKE_C_FLAGS="$ARCH_FLAGS" \
            -DCMAKE_EXE_LINKER_FLAGS="-L${PREFIX}/lib" \
            -DCMAKE_INSTALL_PREFIX="$PREFIX" \
            -DCMAKE_INSTALL_LIBDIR=lib \
            -DCMAKE_PREFIX_PATH="${PREFIX};${QT_ROOT}" \
            -DLerpKit_DIR="${PREFIX}/lib/cmake/LerpKit" \
            -DLERP_CORE_PREFIX="$PREFIX" \
            -DBUILD_TESTING=OFF
        cmake --build "$WORK/lerp-shell-build" -j"$JOBS"
        cmake --install "$WORK/lerp-shell-build"
    else
        die "missing lerp/shell source at $SHELL_SRC"
    fi
fi

# 6. lerp/greeter (pure C++23 LerpKit Wayland greeter)
if [ "${SKIP_GREETER:-0}" != 1 ]; then
    GREETER_SRC="$SRC_ROOT/lerp/greeter"
    [ -f "$GREETER_SRC/CMakeLists.txt" ] || GREETER_SRC="$SRC_ROOT/greeter"
    if [ -f "$GREETER_SRC/CMakeLists.txt" ]; then
        step "Building lerp/greeter"
        cmake_configure_once "$GREETER_SRC" "$WORK/lerp-greeter-build" \
            -DCMAKE_CXX_FLAGS="$ARCH_FLAGS" \
            -DCMAKE_EXE_LINKER_FLAGS="-L${PREFIX}/lib" \
            -DCMAKE_INSTALL_PREFIX="$PREFIX" \
            -DCMAKE_INSTALL_LIBDIR=lib \
            -DCMAKE_PREFIX_PATH="${PREFIX};${QT_ROOT}" \
            -DLerpKit_DIR="${PREFIX}/lib/cmake/LerpKit" \
            -DBUILD_TESTING=OFF
        cmake --build "$WORK/lerp-greeter-build" -j"$JOBS"
        cmake --install "$WORK/lerp-greeter-build"
    else
        die "missing lerp/greeter source at $GREETER_SRC"
    fi
fi

# 7. lerp-dev CLI, lerp-portal daemon, and lerp-dialog-fallback
if [ "${SKIP_LERPDEV:-0}" != 1 ]; then
    step "Building lerp-dev and lerp-portal"
    cmake_configure_once "$SRC_ROOT/lerp/tools/lerp-dev" "$WORK/lerp-dev-build" \
        -DCMAKE_CXX_FLAGS="$ARCH_FLAGS" \
        -DCMAKE_EXE_LINKER_FLAGS="-L${PREFIX}/lib" \
        -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        -DCMAKE_PREFIX_PATH="${PREFIX};${QT_ROOT}" \
        -DLerpKit_DIR="${PREFIX}/lib/cmake/LerpKit" \
        -DLERPDEV_BUILD_TESTS=OFF
    cmake --build "$WORK/lerp-dev-build" -j"$JOBS"
    install -Dm755 "$WORK/lerp-dev-build/lerp-dev" "$PREFIX/bin/lerp-dev"
    install -Dm755 "$WORK/lerp-dev-build/lerp-portal" "$PREFIX/bin/lerp-portal"
    if [ -x "$WORK/lerp-dev-build/lerp-dialog-fallback" ]; then
        install -Dm755 "$WORK/lerp-dev-build/lerp-dialog-fallback" "$PREFIX/bin/lerp-dialog-fallback"
    fi
fi

# 8. Native C++23 LerpKit desktop apps (worker plugins + launcher symlinks + .desktop files)
if [ "${SKIP_APPS:-0}" != 1 ]; then
    build_lerp_app() {
        local app=$1
        shift
        local app_src="$SRC_ROOT/$app"
        if [ ! -f "$app_src/CMakeLists.txt" ]; then
            echo "  skipping $app (not present at $app_src)"
            return 0
        fi
        step "Building native app: $app"
        cmake_configure_once "$app_src" "$WORK/app-${app}-build" \
            -DCMAKE_CXX_FLAGS="$ARCH_FLAGS" \
            -DCMAKE_C_FLAGS="$ARCH_FLAGS" \
            -DCMAKE_EXE_LINKER_FLAGS="-L${PREFIX}/lib" \
            -DCMAKE_SHARED_LINKER_FLAGS="-L${PREFIX}/lib" \
            -DCMAKE_INSTALL_PREFIX="$PREFIX" \
            -DCMAKE_INSTALL_LIBDIR=lib \
            -DCMAKE_PREFIX_PATH="${PREFIX};${QT_ROOT}" \
            -DLerpKit_DIR="${PREFIX}/lib/cmake/LerpKit" \
            -DBUILD_TESTING=OFF \
            "$@"
        cmake --build "$WORK/app-${app}-build" -j"$JOBS"
        cmake --install "$WORK/app-${app}-build"
    }

    build_lerp_app settings -DLERP_CORE_PREFIX="$PREFIX"
    build_lerp_app files -DLERP_FILES_BUILD_TESTS=OFF
    build_lerp_app capture
    build_lerp_app photos -DLERP_VIEWER_BUILD_TESTS=OFF
    build_lerp_app calculator -DLERP_CALCULATOR_BUILD_TESTS=OFF
    build_lerp_app editor -DLERP_EDITOR_BUILD_TESTS=OFF
    if [ -f "$SRC_ROOT/archive/CMakeLists.txt" ]; then
        [ -d "$SRC_ROOT/files/engine" ] || die "archive requires $SRC_ROOT/files/engine"
        build_lerp_app archive -DLERP_FILES_ENGINE_DIR="$SRC_ROOT/files/engine"
    fi
    build_lerp_app lerp-media -DLERP_MEDIA_BUILD_TESTS=OFF
    build_lerp_app lerp-sysmon
fi

# 9. xdg-desktop-portal-hyprland (skip hyprland-share-picker; Lerp uses lerp-share-picker)
if [ "${SKIP_XDPH:-0}" != 1 ]; then
    step "Building xdg-desktop-portal-hyprland"
    clone_pinned https://github.com/hyprwm/xdg-desktop-portal-hyprland.git \
        "$WORK/xdph-src" 85450448ea40a54ec4f10bd607e68019d8f5cc41
    sed -i 's/^add_subdirectory(hyprland-share-picker)/# skipped (Lerp uses lerp-share-picker)/' "$WORK/xdph-src/CMakeLists.txt"
    sed -i 's/libpipewire-0.3>=1.1.82/libpipewire-0.3>=1.0.0/' "$WORK/xdph-src/CMakeLists.txt"

    # PipeWire 1.0.5 uses a C99 designated initializer rejected by C++23; override in a local include overlay.
    mkdir -p "$WORK/spa-override/spa/pod"
    sed 's/\t\tSPA_VERSION_POD_BUILDER_CALLBACKS,/\t\t.version = SPA_VERSION_POD_BUILDER_CALLBACKS,/' \
        /usr/include/spa-0.2/spa/pod/dynamic.h > "$WORK/spa-override/spa/pod/dynamic.h"

    cmake_configure_once "$WORK/xdph-src" "$WORK/xdph-build" \
        -DCMAKE_CXX_FLAGS="${ARCH_FLAGS} -I$WORK/spa-override" \
        -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_INSTALL_LIBEXECDIR=libexec
    cmake --build "$WORK/xdph-build" -j"$JOBS"
    cmake --install "$WORK/xdph-build"
fi

# 10. Small modern Wayland tools absent from LTS repos: cliphist + awww
if [ "${SKIP_TOOLS:-0}" != 1 ]; then
    step "Building cliphist v0.7.0 (Go)"
    if [ ! -x "$WORK/bin-cache/cliphist" ]; then
        rm -rf "$WORK/cliphist-src"
        git clone --depth 1 --branch v0.7.0 https://github.com/sentriz/cliphist.git "$WORK/cliphist-src"
        (cd "$WORK/cliphist-src" && CGO_ENABLED=0 go build -ldflags="-s -w" -o "$WORK/bin-cache/cliphist" .)
        rm -rf "$WORK/cliphist-src"
    fi
    install -Dm755 "$WORK/bin-cache/cliphist" "$PREFIX/bin/cliphist"

    step "Building awww v0.12.1 (Rust)"
    if [ ! -x "$WORK/bin-cache/awww" ] || [ ! -x "$WORK/bin-cache/awww-daemon" ]; then
        rm -rf "$WORK/awww-src"
        git clone --depth 1 --branch v0.12.1 https://codeberg.org/LGFae/awww.git "$WORK/awww-src"
        (cd "$WORK/awww-src" && RUSTFLAGS="-C target-cpu=x86-64-v2" cargo build --release --locked)
        install -Dm755 "$WORK/awww-src/target/release/awww" "$WORK/bin-cache/awww"
        install -Dm755 "$WORK/awww-src/target/release/awww-daemon" "$WORK/bin-cache/awww-daemon"
        rm -rf "$WORK/awww-src"
    fi
    install -Dm755 "$WORK/bin-cache/awww" "$PREFIX/bin/awww"
    install -Dm755 "$WORK/bin-cache/awww-daemon" "$PREFIX/bin/awww-daemon"
fi

# 11. greetlerp (Lerp greetd fork with 2-VT KD_GRAPHICS seamless handover)
if [ "${SKIP_GREETLERP:-0}" != 1 ]; then
    step "Building greetlerp (greetd + agreety)"
    if [ -d "$SRC_ROOT/greetlerp" ]; then
        rm -rf "$WORK/greetlerp-src"
        mkdir -p "$WORK/greetlerp-src"
        tar -C "$SRC_ROOT/greetlerp" --exclude=.git --exclude='./target*' -cf - . \
            | tar -C "$WORK/greetlerp-src" -xf -
    else
        clone_pinned https://github.com/thelerp/greetlerp.git \
            "$WORK/greetlerp-src" main
    fi
    (
        cd "$WORK/greetlerp-src"
        RUSTFLAGS="-C target-cpu=x86-64-v2" cargo build --release --locked -p greetd -p agreety
    )
    greetlerp_target="${CARGO_TARGET_DIR:-$WORK/greetlerp-src/target}"
    install -Dm755 "$greetlerp_target/release/greetd" "$PREFIX/bin/greetd"
    install -Dm755 "$greetlerp_target/release/agreety" "$PREFIX/bin/agreety"
fi

# Merge lib64 into lib if any CMake/Meson subproject installed there
if [ -d "$PREFIX/lib64" ]; then
    cp -a "$PREFIX/lib64"/. "$PREFIX/lib/"
    rm -rf "$PREFIX/lib64"
fi

step "All runtime components built into $PREFIX"
ls -la "$PREFIX/bin" "$PREFIX/lib/lerpkit" "$PREFIX/libexec" 2>/dev/null || ls -la "$PREFIX/bin" "$PREFIX/libexec"
