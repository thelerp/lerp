#!/usr/bin/env bash
# Shared native /usr build and install driver for Arch (PKGBUILD),
# Fedora/openSUSE (RPM spec), and Ubuntu/Debian (debian/rules).
set -euo pipefail

SCRIPT_DIR=$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)

usage() {
    cat <<'EOF'
Usage:
  build-native-stack.sh build \
      --src-root <dir> --build-root <dir> --libexecdir <lib|libexec> [--jobs <N>]

  build-native-stack.sh install \
      --component <hyprlerp|greetlerp|lerp-core|lerpkit|lerp-shell|lerp|all> \
      --src-root <dir> --build-root <dir> --destdir <dir> \
      [--pam-include <system-auth|common-auth>] [--version <ver>]
EOF
}

die() {
    printf 'build-native-stack.sh: %s\n' "$*" >&2
    exit 1
}

render_template() {
    local src=$1 dest=$2 mode=$3
    shift 3
    install -d "$(dirname -- "$dest")"
    python3 - "$src" "$dest" "$@" <<'PY'
import pathlib, sys
src, dest = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
text = src.read_text(encoding="utf-8")
for pair in sys.argv[3:]:
    k, v = pair.split("=", 1)
    text = text.replace(f"@{k}@", v)
dest.write_text(text, encoding="utf-8")
PY
    chmod "$mode" "$dest"
}

cmd_build() {
    local src_root="" build_root="" libexecdir="libexec" jobs
    jobs=$(nproc)

    while [ "$#" -gt 0 ]; do
        case "$1" in
            --src-root)   src_root="${2:?--src-root requires a directory}"; shift 2 ;;
            --build-root) build_root="${2:?--build-root requires a directory}"; shift 2 ;;
            --libexecdir) libexecdir="${2:?--libexecdir requires a path}"; shift 2 ;;
            --jobs)       jobs="${2:?--jobs requires a count}"; shift 2 ;;
            -h|--help)    usage; exit 0 ;;
            *)            die "unknown build option: $1" ;;
        esac
    done

    [ -n "$src_root" ] && [ -n "$build_root" ] || { usage >&2; exit 2; }
    mkdir -p "$build_root/_hyprdeps" "$build_root/_sysroot"

    local hyprdeps="$build_root/_hyprdeps"
    local sysroot="$build_root/_sysroot"
    local sys_usr="$sysroot/usr"
    local rpath_link="-Wl,-rpath-link,${sys_usr}/lib"

    bash "$SCRIPT_DIR/build-hyprlerp-deps.sh" \
        --hyprlerp-src "$src_root/hyprlerp" \
        --prefix "$hyprdeps" \
        --jobs "$jobs"

    (
        export PKG_CONFIG_PATH="$hyprdeps/lib/pkgconfig:$hyprdeps/share/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
        export CMAKE_PREFIX_PATH="$hyprdeps${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
        export PATH="$hyprdeps/bin:$PATH"
        cmake -S "$src_root/hyprlerp" -B "$build_root/build-hyprlerp" -G Ninja \
            -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_INSTALL_PREFIX=/usr/lib/hyprlerp \
            -DCMAKE_INSTALL_LIBDIR=/usr/lib/hyprlerp/lib \
            -DCMAKE_INSTALL_RPATH='$ORIGIN/../lib' \
            -DCMAKE_BUILD_WITH_INSTALL_RPATH=ON \
            -DNO_HYPRPM=ON \
            -DNO_UWSM=ON \
            -DBUILD_TESTING=OFF
        cmake --build "$build_root/build-hyprlerp" -j"$jobs"
    )

    (
        cd "$src_root/greetlerp"
        cargo build --release --locked -p greetd -p agreety
    )

    cmake -S "$src_root/lerp/core" -B "$build_root/build-core" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr \
        -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_INSTALL_LIBEXECDIR="$libexecdir" \
        -DSETTINGSCORE_INSTALL_SYSHELPER=ON \
        -DSETTINGSCORE_BUILD_TESTS=OFF \
        -DSETTINGSCORE_SCHEMA_DIR="$src_root/lerp/core/settings/schema"
    cmake --build "$build_root/build-core" -j"$jobs"
    DESTDIR="$sysroot" cmake --install "$build_root/build-core"

    cmake -S "$src_root/lerp/tools/lerp-dev" -B "$build_root/build-lerp-dev" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr \
        -DCMAKE_INSTALL_LIBEXECDIR="$libexecdir" \
        -DCMAKE_DISABLE_FIND_PACKAGE_LerpKit=ON \
        -DLERPDEV_BUILD_TESTS=OFF
    cmake --build "$build_root/build-lerp-dev" -j"$jobs"

    cmake -S "$src_root/lerpkit" -B "$build_root/build-lerpkit" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr \
        -DCMAKE_INSTALL_LIBDIR=lib \
        -DLERPKIT_BUILD_TESTS=OFF \
        -DLERPKIT_BUILD_SHOWCASE=OFF
    cmake --build "$build_root/build-lerpkit" -j"$jobs"
    DESTDIR="$sysroot" cmake --install "$build_root/build-lerpkit"

    cmake -S "$src_root/shell" -B "$build_root/build-shell" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr \
        -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_PREFIX_PATH="$sys_usr" \
        -DCMAKE_EXE_LINKER_FLAGS="$rpath_link" \
        -DLerpKit_DIR="$sys_usr/lib/cmake/LerpKit" \
        -DLerpCore_DIR="$sys_usr/lib/cmake/LerpCore" \
        -DLERP_CORE_PREFIX="$sys_usr" \
        -DBUILD_TESTING=OFF
    cmake --build "$build_root/build-shell" -j"$jobs"

    cmake -S "$src_root/lerp/greeter" -B "$build_root/build-greeter" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr \
        -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_PREFIX_PATH="$sys_usr" \
        -DCMAKE_EXE_LINKER_FLAGS="$rpath_link" \
        -DLerpKit_DIR="$sys_usr/lib/cmake/LerpKit" \
        -DBUILD_TESTING=OFF
    cmake --build "$build_root/build-greeter" -j"$jobs"

    cmake -S "$src_root/settings" -B "$build_root/build-settings" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr \
        -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_PREFIX_PATH="$sys_usr" \
        -DCMAKE_SHARED_LINKER_FLAGS="$rpath_link" \
        -DCMAKE_MODULE_LINKER_FLAGS="$rpath_link" \
        -DLerpKit_DIR="$sys_usr/lib/cmake/LerpKit" \
        -DLerpCore_DIR="$sys_usr/lib/cmake/LerpCore" \
        -DLERP_CORE_PREFIX="$sys_usr" \
        -DBUILD_TESTING=OFF
    cmake --build "$build_root/build-settings" -j"$jobs"
}

install_hyprlerp() {
    local build_root=$1 destdir=$2
    DESTDIR="$destdir" cmake --install "$build_root/build-hyprlerp"
    rm -f "$destdir/usr/lib/hyprlerp/share/hypr"/wall*.png
    install -d "$destdir/usr/lib/hyprlerp/lib"
    cp -a "$build_root/_hyprdeps/lib"/lib*.so* "$destdir/usr/lib/hyprlerp/lib/"
}

install_greetlerp() {
    local src_root=$1 destdir=$2
    local tdir="$src_root/lerp/packaging/templates/session"
    install -Dm755 "$src_root/greetlerp/target/release/greetd" "$destdir/usr/lib/greetlerp/bin/greetd"
    install -Dm755 "$src_root/greetlerp/target/release/agreety" "$destdir/usr/lib/greetlerp/bin/agreety"
    render_template \
        "$tdir/greetlerp.service.in" \
        "$destdir/usr/lib/systemd/system/greetlerp.service" \
        644 \
        "GREETD_EXEC=/usr/lib/greetlerp/bin/greetd"
    install -Dm644 "$tdir/greetlerp.sysusers.conf" "$destdir/usr/lib/sysusers.d/greetlerp.conf"
}

install_lerp_core() {
    local src_root=$1 build_root=$2 destdir=$3
    DESTDIR="$destdir" cmake --install "$build_root/build-core"
    DESTDIR="$destdir" cmake --install "$build_root/build-lerp-dev"
    install -d "$destdir/usr/bin"
    for f in "$src_root/lerp/core/bin/"*; do
        [ -f "$f" ] && install -Dm755 "$f" "$destdir/usr/bin/$(basename -- "$f")"
    done
}

install_lerpkit() {
    local build_root=$1 destdir=$2
    DESTDIR="$destdir" cmake --install "$build_root/build-lerpkit"
}

install_lerp_shell() {
    local src_root=$1 build_root=$2 destdir=$3
    DESTDIR="$destdir" cmake --install "$build_root/build-shell"
    DESTDIR="$destdir" cmake --install "$build_root/build-greeter"

    # Stage settings separately so its launcher symlink and desktop entry do not
    # collide with the lerp package's /usr/bin/lerp-settings and desktop file.
    local settings_stage
    settings_stage=$(mktemp -d "${TMPDIR:-/tmp}/lerp-settings-stage.XXXXXX")
    DESTDIR="$settings_stage" cmake --install "$build_root/build-settings"
    install -d "$destdir/usr/lib/lerpkit"
    for plugin in "$settings_stage/usr/lib/lerpkit"/liblerpkit-*.so; do
        [ -e "$plugin" ] && cp -a "$plugin" "$destdir/usr/lib/lerpkit/"
    done
    rm -rf "$settings_stage"

    install -d "$destdir/usr/share/lerp/greeter"
    for sub in config bin scripts; do
        if [ -d "$src_root/lerp/greeter/$sub" ]; then
            cp -a "$src_root/lerp/greeter/$sub" "$destdir/usr/share/lerp/greeter/"
        fi
    done
}

install_lerp() {
    local src_root=$1 destdir=$2 pam_include=$3 version=$4
    local tdir="$src_root/lerp/packaging/templates/session"

    install -d \
        "$destdir/usr/bin" \
        "$destdir/usr/share/lerp/lib" \
        "$destdir/usr/share/lerp/themes" \
        "$destdir/usr/share/lerp/defaults/config/hypr/conf.d" \
        "$destdir/usr/share/lerp/defaults/share/applications" \
        "$destdir/usr/share/applications" \
        "$destdir/usr/share/wayland-sessions" \
        "$destdir/etc/pam.d"

    for f in "$src_root/lerp/bin/"*; do
        [ -f "$f" ] && install -Dm755 "$f" "$destdir/usr/bin/$(basename -- "$f")"
    done
    install -Dm755 "$src_root/lerp/compositor/hyprlerp-session" "$destdir/usr/bin/hyprlerp-session"
    install -Dm644 "$src_root/lerp/lib/lerp-common.sh" "$destdir/usr/share/lerp/lib/lerp-common.sh"

    cp -a "$src_root/lerp/config/hypr/." "$destdir/usr/share/lerp/defaults/config/hypr/"
    if [ -f "$destdir/usr/share/lerp/defaults/config/hypr/user/99-local.lua" ]; then
        cp -a "$destdir/usr/share/lerp/defaults/config/hypr/user/99-local.lua" \
              "$destdir/usr/share/lerp/defaults/config/hypr/conf.d/99-local.lua"
        rm -rf "$destdir/usr/share/lerp/defaults/config/hypr/user"
    fi
    if [ -d "$src_root/lerp/config/hypr-lerp" ]; then
        cp -a "$src_root/lerp/config/hypr-lerp" "$destdir/usr/share/lerp/defaults/config/hypr-lerp"
    fi
    if [ -d "$src_root/lerp/config/themes" ]; then
        cp -a "$src_root/lerp/config/themes/." "$destdir/usr/share/lerp/themes/"
    fi
    if [ -d "$src_root/lerp/assets/wallpapers" ]; then
        install -d "$destdir/usr/share/lerp/wallpapers"
        cp -a "$src_root/lerp/assets/wallpapers/." "$destdir/usr/share/lerp/wallpapers/"
    fi

    install -Dm644 "$src_root/lerp/applications/org.lerp.Settings.desktop" \
        "$destdir/usr/share/applications/org.lerp.Settings.desktop"
    install -Dm644 "$src_root/lerp/applications/mimeapps.list" \
        "$destdir/usr/share/lerp/defaults/share/applications/mimeapps.list"
    install -Dm644 "$src_root/lerp/applications/xdg-terminals.list" \
        "$destdir/usr/share/lerp/defaults/share/xdg-terminals.list"

    render_template \
        "$tdir/lerp.desktop.in" \
        "$destdir/usr/share/wayland-sessions/lerp.desktop" \
        644 \
        "COMMENT=Lerp desktop session (hyprlerp)" \
        "EXEC=/usr/bin/hyprlerp-session" \
        "TRY_EXEC_LINE="

    render_template \
        "$tdir/lerp-lock.pam.in" \
        "$destdir/etc/pam.d/lerp-lock" \
        644 \
        "MANAGER=lerp" \
        "PAM_INCLUDE=$pam_include"

    if [ -n "$version" ]; then
        printf '%s\n' "$version" > "$destdir/usr/share/lerp/.version"
    fi
}

cmd_install() {
    local component="" src_root="" build_root="" destdir="" pam_include="system-auth" version=""

    while [ "$#" -gt 0 ]; do
        case "$1" in
            --component)   component="${2:?--component requires a value}"; shift 2 ;;
            --src-root)    src_root="${2:?--src-root requires a directory}"; shift 2 ;;
            --build-root)  build_root="${2:?--build-root requires a directory}"; shift 2 ;;
            --destdir)     destdir="${2:?--destdir requires a directory}"; shift 2 ;;
            --pam-include) pam_include="${2:?--pam-include requires a value}"; shift 2 ;;
            --version)     version="${2:?--version requires a value}"; shift 2 ;;
            -h|--help)     usage; exit 0 ;;
            *)             die "unknown install option: $1" ;;
        esac
    done

    [ -n "$component" ] && [ -n "$src_root" ] && [ -n "$build_root" ] && [ -n "$destdir" ] \
        || { usage >&2; exit 2; }

    case "$component" in
        hyprlerp)   install_hyprlerp "$build_root" "$destdir" ;;
        greetlerp)  install_greetlerp "$src_root" "$destdir" ;;
        lerp-core)  install_lerp_core "$src_root" "$build_root" "$destdir" ;;
        lerpkit)    install_lerpkit "$build_root" "$destdir" ;;
        lerp-shell) install_lerp_shell "$src_root" "$build_root" "$destdir" ;;
        lerp)       install_lerp "$src_root" "$destdir" "$pam_include" "$version" ;;
        all)
            install_hyprlerp "$build_root" "$destdir"
            install_greetlerp "$src_root" "$destdir"
            install_lerp_core "$src_root" "$build_root" "$destdir"
            install_lerpkit "$build_root" "$destdir"
            install_lerp_shell "$src_root" "$build_root" "$destdir"
            install_lerp "$src_root" "$destdir" "$pam_include" "$version"
            ;;
        *)
            die "unknown component: $component"
            ;;
    esac
}

subcmd="${1:-}"
[ -n "$subcmd" ] || { usage >&2; exit 2; }
shift
case "$subcmd" in
    build)     cmd_build "$@" ;;
    install)   cmd_install "$@" ;;
    -h|--help) usage ;;
    *)         die "unknown command: $subcmd" ;;
esac
