#!/usr/bin/env bash
# End-to-end headless verification of native /usr packaging (Arch, Fedora, openSUSE, Ubuntu) in containers.
# Usage: verify-native.sh --distro <arch|fedora|opensuse|ubuntu> --channel <stable|nightly> [--src-root /src]
set -euo pipefail

DISTRO=""
CHANNEL=""
SRC_ROOT="/src"

usage() {
    cat <<'EOF'
Usage: verify-native.sh --distro <arch|fedora|opensuse|ubuntu> --channel <stable|nightly> [--src-root <dir>]
EOF
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --distro)
            DISTRO="${2:?--distro requires arch or fedora}"
            shift 2
            ;;
        --channel)
            CHANNEL="${2:?--channel requires stable or nightly}"
            shift 2
            ;;
        --src-root)
            SRC_ROOT="${2:?--src-root requires a directory}"
            shift 2
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            printf 'verify-native.sh: unknown option: %s\n' "$1" >&2
            exit 2
            ;;
    esac
done

case "$DISTRO" in
    arch|fedora|opensuse|ubuntu) ;;
    *) printf 'verify-native.sh: --distro must be arch, fedora, opensuse, or ubuntu\n' >&2; exit 2 ;;
esac
case "$CHANNEL" in
    stable|nightly) ;;
    *) printf 'verify-native.sh: --channel must be stable or nightly\n' >&2; exit 2 ;;
esac

LERP_DIR="$SRC_ROOT/lerp"
[ -d "$LERP_DIR/packaging" ] || { printf 'verify-native.sh: missing %s/packaging\n' "$LERP_DIR" >&2; exit 1; }

build_rpms_into() {
    local -n _out_rpms=$1
    local spec="$LERP_DIR/packaging/fedora/$CHANNEL/lerp.spec"
    echo "=== [verify-native:$DISTRO] Building RPMs ($CHANNEL) ==="
    rpmbuild -bb --define "local_src_root $SRC_ROOT" --define "debug_package %{nil}" "$spec"
    echo "=== [verify-native:$DISTRO] Installing built RPMs ==="
    local rpmdir
    rpmdir=$(rpm --eval '%{_rpmdir}')
    mapfile -t _out_rpms < <(find "$rpmdir/x86_64" -name '*.rpm' ! -name '*-debug*.rpm' | sort)
    [ "${#_out_rpms[@]}" -ge 6 ] || { printf 'verify-native: expected >= 6 RPMs, got %d\n' "${#_out_rpms[@]}" >&2; exit 1; }
}

if [ "$DISTRO" = "arch" ]; then
    echo "=== [verify-native:arch] Installing build deps + stock hyprland/aquamarine/quickshell ==="
    pacman -Syu --noconfirm --needed \
        base-devel sudo git cmake ninja meson pkgconf python cargo rust \
        hyprland aquamarine quickshell \
        cairo cli11 giflib glaze glib2 glslang hyprland-protocols iniparser jemalloc \
        libdisplay-info libdrm libei libglvnd libheif libinput libjxl libliftoff \
        libpipewire librsvg libspng libwebp libxcursor libxkbcommon libzip lua \
        mesa muparser pam pango pixman polkit pugixml \
        qt6-base qt6-declarative qt6-multimedia qt6-shadertools qt6-svg qt6-wayland \
        re2 sdbus-cpp seatd systemd-libs tomlplusplus vulkan-headers \
        wayland wayland-protocols xcb-util xcb-util-errors xcb-util-image \
        xcb-util-renderutil xcb-util-wm xorg-xwayland \
        bluez bluez-utils curl dbus ffmpeg gnome-keyring grim gvfs hypridle \
        iproute2 jq libnotify networkmanager pipewire pipewire-pulse \
        power-profiles-daemon slurp upower wf-recorder wireplumber wl-clipboard \
        xdg-desktop-portal xdg-desktop-portal-gtk xdg-user-dirs

    id -u builder >/dev/null 2>&1 || useradd -m -s /bin/bash builder
    rm -rf /tmp/arch-build
    mkdir -p /tmp/arch-build
    cp -a "$LERP_DIR/packaging/arch/$CHANNEL"/. /tmp/arch-build/
    chown -R builder:builder /tmp/arch-build

    echo "=== [verify-native:arch] Building split packages ($CHANNEL) ==="
    su - builder -c "cd /tmp/arch-build && LERP_LOCAL_SRC_ROOT='$SRC_ROOT' makepkg --noconfirm --skipinteg"

    echo "=== [verify-native:arch] Installing built packages alongside stock hyprland/quickshell ==="
    pacman -U --noconfirm /tmp/arch-build/*.pkg.tar.*
elif [ "$DISTRO" = "fedora" ]; then
    echo "=== [verify-native:fedora] Installing build deps ==="
    dnf install -y \
        rpm-build rpmdevtools git cmake ninja-build meson gcc-c++ pkgconf-pkg-config python3 cargo rust \
        qt6-qtbase-devel qt6-qtbase-private-devel qt6-qtdeclarative-devel \
        qt6-qtmultimedia-devel qt6-qtshadertools-devel qt6-qtsvg-devel qt6-qtwayland-devel \
        abseil-cpp-devel cairo-devel cli11-devel file-devel giflib-devel glib2-devel glslang hwdata-devel iniparser-devel jemalloc-devel \
        lcms2-devel libcanberra-devel libdisplay-info-devel libdrm-devel libei-devel libeis-devel libglvnd-devel \
        libglvnd-gles libheif-devel libinput-devel libjpeg-turbo-devel libjxl-devel libliftoff-devel libpng-devel librsvg2-devel libseat-devel \
        libspng-devel libuuid-devel libwebp-devel libXcursor-devel libxcb-devel libxkbcommon-devel \
        libzip-devel lua-devel mesa-libEGL-devel mesa-libgbm-devel \
        muParser-devel pam-devel pango-devel pipewire-devel pixman-devel polkit-devel \
        pugixml-devel re2-devel readline-devel sdbus-cpp-devel systemd-devel tomlplusplus-devel \
        vulkan-headers wayland-devel wayland-protocols-devel xcb-util-devel \
        xcb-util-errors-devel xcb-util-image-devel xcb-util-renderutil-devel xcb-util-wm-devel \
        zlib-ng-compat-devel xorg-x11-server-Xwayland jq curl

    rpmdev-setuptree
    rpms=()
    build_rpms_into rpms
    dnf install -y "${rpms[@]}"
elif [ "$DISTRO" = "opensuse" ]; then
    echo "=== [verify-native:opensuse] Installing build deps ==="
    opensuse_mirror="${OPENSUSE_MIRROR:-https://cdn.opensuse.org}"
    sed -i "s|https\\?://[^/]*/tumbleweed|${opensuse_mirror}/tumbleweed|g" /etc/zypp/repos.d/*.repo || true
    zypper --non-interactive mr -d repo-openh264 repo-non-oss repo-update 2>/dev/null || true
    zypper --non-interactive refresh repo-oss
    zypper --non-interactive install --no-recommends --force-resolution \
        rpm-build git cmake ninja meson gcc-c++ pkg-config python3 cargo rust \
        qt6-base-devel qt6-base-private-devel qt6-declarative-devel qt6-declarative-private-devel \
        qt6-multimedia-devel qt6-shadertools-devel qt6-svg-devel qt6-wayland-devel \
        qt6-wayland-private-devel qt6-waylandclient-private-devel \
        abseil-cpp-devel cairo-devel cli11-devel file-devel giflib-devel glaze-devel glib2-devel glslang-devel \
        hwdata jemalloc-devel liblcms2-devel libcanberra-devel libdisplay-info-devel libdrm-devel \
        libei-devel libgbm-devel libglvnd-devel libheif-devel libinput-devel libjpeg62-devel \
        libjxl-devel libliftoff-devel libpng-devel librsvg-devel libspng-devel libuuid-devel \
        libwebp-devel libXcursor-devel libxcb-devel libxkbcommon-devel libzip-devel lua55-devel \
        Mesa-libEGL-devel Mesa-libGLESv2-devel Mesa-libGLESv3-devel muparser-devel pam-devel pango-devel pipewire-devel \
        libpixman-1-0-devel polkit-devel pugixml-devel re2-devel readline-devel sdbus-cpp-devel \
        seatd-devel systemd-devel systemd-rpm-macros tomlplusplus-devel vulkan-devel \
        wayland-devel wayland-protocols-devel xcb-util-devel xcb-util-errors-devel \
        xcb-util-image-devel xcb-util-renderutil-devel xcb-util-wm-devel xwayland jq curl \
        libiniparser-devel

    rpms=()
    build_rpms_into rpms
    zypper --non-interactive --no-gpg-checks install --no-recommends --force-resolution "${rpms[@]}"
elif [ "$DISTRO" = "ubuntu" ]; then
    echo "=== [verify-native:ubuntu] Installing build deps ==="
    apt-get update -qq -o Acquire::Retries=3
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        build-essential g++ debhelper dpkg-dev devscripts git cmake ninja-build meson pkgconf python3 cargo rustc \
        qt6-base-dev qt6-base-private-dev qt6-declarative-dev qt6-declarative-private-dev \
        qt6-multimedia-dev qt6-shadertools-dev qt6-svg-dev qt6-wayland-dev qt6-wayland-private-dev \
        libabsl-dev libcairo2-dev libcli11-dev libmagic-dev libgif-dev libglaze-dev libglib2.0-dev glslang-tools glslang-dev \
        hwdata libiniparser-dev libjemalloc-dev liblcms2-dev libcanberra-dev libdisplay-info-dev libdrm-dev \
        libei-dev libeis-dev libgbm-dev libglvnd-dev libheif-dev libinput-dev libjpeg-turbo8-dev libjxl-dev libliftoff-dev \
        libpng-dev librsvg2-dev libseat-dev libspng-dev uuid-dev libwebp-dev libxcursor-dev libxcb1-dev \
        libxkbcommon-dev libzip-dev liblua5.5-dev libegl-dev libgles-dev libmuparser-dev libpam0g-dev \
        libpango1.0-dev libpipewire-0.3-dev libpixman-1-dev libpolkit-agent-1-dev libpolkit-gobject-1-dev libpugixml-dev \
        libre2-dev libreadline-dev libsdbus-c++-dev libsystemd-dev libtomlplusplus-dev libvulkan-dev \
        libwayland-dev wayland-protocols libxcb-util0-dev libxcb-errors-dev libxcb-image0-dev \
        libxcb-render-util0-dev libxcb-icccm4-dev libxcb-composite0-dev libxcb-ewmh-dev libxcb-res0-dev \
        libxcb-xfixes0-dev xwayland jq curl ca-certificates

    rm -rf /tmp/deb-build
    mkdir -p /tmp/deb-build/lerp/src-tree /tmp/deb-build/lerp/debian
    for comp in lerp core mac greeter hyprlerp quicklerp greetlerp; do
        tar -C "$SRC_ROOT" --exclude='.git' --exclude="$comp/build" --exclude="$comp/target" -cf - "$comp" | tar -C /tmp/deb-build/lerp/src-tree -xf -
    done
    cp -a "$LERP_DIR/packaging/debian/common/." /tmp/deb-build/lerp/debian/
    cp "$LERP_DIR/packaging/debian/$CHANNEL/changelog" /tmp/deb-build/lerp/debian/changelog

    echo "=== [verify-native:ubuntu] Building split .deb packages ($CHANNEL) ==="
    (cd /tmp/deb-build/lerp && dpkg-buildpackage -us -uc -b)

    echo "=== [verify-native:ubuntu] Installing built .deb packages ==="
    mapfile -t debs < <(find /tmp/deb-build -maxdepth 1 -name '*.deb' | sort)
    [ "${#debs[@]}" -ge 6 ] || { printf 'verify-native: expected >= 6 .debs, got %d\n' "${#debs[@]}" >&2; exit 1; }
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends "${debs[@]}"
fi

echo "=== [verify-native] 1. Verify ldd resolution (LD_LIBRARY_PATH unset) ==="
unset LD_LIBRARY_PATH || true
for bin in \
    /usr/lib/hyprlerp/bin/Hyprland \
    /usr/lib/hyprlerp/bin/start-hyprland \
    /usr/lib/hyprlerp/bin/hyprctl \
    /usr/lib/quicklerp/bin/qs \
    /usr/lib/greetlerp/bin/greetd \
    /usr/lib/greetlerp/bin/agreety \
    /usr/lib/lerp/qml/Lerp/Settings/libsettingscoreplugin.so \
    /usr/lib/lerp/qml/Lerp/Files/liblerpfilesplugin.so \
    /usr/lib/lerp/qml/Lerp/Files/lerp-icon-cache \
    /usr/lib/lerp/qml/Lerp/Plugins/liblerppluginsplugin.so \
    /usr/lib/lerp/qml/Lerp/System/liblerpsystemplugin.so \
    /usr/lib/lerp/qml/Lerp/SettingsBackend/liblerpsettingsbackendplugin.so; do
    [ -e "$bin" ] || { printf 'ERROR: missing binary/plugin %s\n' "$bin" >&2; exit 1; }
    if ldd "$bin" 2>&1 | grep -q 'not found'; then
        printf 'ERROR: unresolved shared library in %s:\n' "$bin" >&2
        ldd "$bin" | grep 'not found' >&2
        exit 1
    fi
done

lerp_dev_bin=""
for cand in /usr/libexec/lerp/lerp-dev /usr/lib/lerp/lerp-dev; do
    if [ -x "$cand" ]; then
        lerp_dev_bin="$cand"
        break
    fi
done
[ -n "$lerp_dev_bin" ] || { printf 'ERROR: lerp-dev missing from /usr/{libexec,lib}/lerp\n' >&2; exit 1; }

echo "=== [verify-native] 2. Verify system Qt6 linkage & private /usr/lib/hyprlerp/lib ==="
for qt_target in /usr/lib/quicklerp/bin/qs /usr/lib/lerp/qml/Lerp/Settings/libsettingscoreplugin.so; do
    qt_ldd=$(ldd "$qt_target")
    qt_line=$(printf '%s\n' "$qt_ldd" | awk '/libQt6Core\.so\.6/ {if (!seen) {print $3; seen=1}}')
    case "$qt_line" in
        /usr/lib/*|/usr/lib64/*|/lib64/*) ;;
        *)
            printf 'ERROR: %s did not link system libQt6Core.so.6 (got: %s)\n' "$qt_target" "$qt_line" >&2
            exit 1
            ;;
    esac
done

hypr_ldd=$(ldd /usr/lib/hyprlerp/bin/Hyprland)
hypr_libs=$(awk '$2 == "=>" && $3 ~ /^\// {print $3}' <<<"$hypr_ldd" | xargs -r realpath -m)
grep -q '^/usr/lib/hyprlerp/lib/libaquamarine\.so' <<<"$hypr_libs" \
    || { printf 'ERROR: hyprlerp did not resolve libaquamarine from /usr/lib/hyprlerp/lib\n%s\n' "$hypr_libs" >&2; exit 1; }
grep -q '^/usr/lib/hyprlerp/lib/libhyprutils\.so' <<<"$hypr_libs" \
    || { printf 'ERROR: hyprlerp did not resolve libhyprutils from /usr/lib/hyprlerp/lib\n%s\n' "$hypr_libs" >&2; exit 1; }
if grep -qE '^/usr/lib/hyprlerp/lib/lib(wayland|drm|EGL|GL|Qt6)' <<<"$hypr_libs"; then
    printf 'ERROR: forbidden system/Qt library inside /usr/lib/hyprlerp/lib\n%s\n' "$hypr_libs" >&2
    exit 1
fi

echo "=== [verify-native] 3. Headless binary & QML import smoke ==="
/usr/lib/hyprlerp/bin/Hyprland --version
/usr/lib/quicklerp/bin/qs --version
/usr/lib/greetlerp/bin/greetd --help >/dev/null
/usr/lib/lerp/qml/Lerp/Files/lerp-icon-cache --help >/dev/null
"$lerp_dev_bin" sounds --help >/dev/null

qml_smoke_dir=$(mktemp -d /tmp/lerp-qml-smoke.XXXXXX)
cat > "$qml_smoke_dir/shell.qml" <<'EOF'
import QtQuick
import Quickshell
import Lerp.Settings
import Lerp.Files
import Lerp.Plugins
import Lerp.System
import Lerp.SettingsBackend

Scope {
    Component.onCompleted: {
        console.log("NATIVE_QS_OK");
        Qt.quit();
    }
}
EOF
timeout 15 env QT_ASSUME_STDERR_HAS_CONSOLE=1 QT_LOGGING_RULES="qml.debug=true;qml.info=true" QT_QPA_PLATFORM=offscreen \
    QML_IMPORT_PATH="/usr/lib/lerp/qml:/usr/share/lerp/qml" \
    /usr/lib/quicklerp/bin/qs -p "$qml_smoke_dir/shell.qml" >"$qml_smoke_dir/qs.log" 2>&1 || true
if ! grep -q 'NATIVE_QS_OK' "$qml_smoke_dir/qs.log"; then
    cat "$qml_smoke_dir/qs.log" >&2 || true
    rm -rf "$qml_smoke_dir"
    printf 'ERROR: offscreen qs QML module smoke check failed\n' >&2
    exit 1
fi
rm -rf "$qml_smoke_dir"

echo "=== [verify-native] 4. Multi-user provisioning check (testuser2) ==="
id -u testuser2 >/dev/null 2>&1 || useradd -m -s /bin/sh testuser2
su - testuser2 -c '/usr/bin/lerp-user-setup --auto'
for ureq in \
    /home/testuser2/.config/lerp/hypr/hyprland.lua \
    /home/testuser2/.config/quickshell/Lerp/shell.qml \
    /home/testuser2/.local/share/lerp/qml/Lerp/Settings/qmldir \
    /home/testuser2/.local/share/lerp/qml/Lerp/Files/qmldir \
    /home/testuser2/.local/share/lerp/qml/Lerp/Plugins/qmldir \
    /home/testuser2/.local/share/lerp/qml/Lerp/System/qmldir \
    /home/testuser2/.local/share/lerp/qml/Lerp/SettingsBackend/qmldir \
    /home/testuser2/.local/share/lerp/qml/Lerp/Core/qmldir \
    /home/testuser2/.local/state/lerp/synced-version; do
    [ -e "$ureq" ] || { printf 'ERROR: testuser2 missing provisioned file: %s\n' "$ureq" >&2; exit 1; }
done
su - testuser2 -c '/usr/bin/lerp-user-setup --auto'

echo "=== [verify-native] ALL NATIVE CHECKS PASSED ($DISTRO / $CHANNEL) ==="
