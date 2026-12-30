# Generated from packaging/fedora/lerp.spec.in by packaging/sync.py — do not edit directly.
%global _lto_cflags %{nil}
%global __provides_exclude_from ^/usr/lib/hyprlerp/lib/.*$
%global __requires_exclude ^lib(aquamarine|hyprutils|hyprgraphics|hyprlang|hyprwire|hyprtoolkit|hyprtoolkit-lua|hyprcursor)\.so.*$

# Pinned commits synchronized with channels/stable.lock via packaging/sync.py
%global lerp_commit     fe8ac6b501156ffd096a567ab8668684d53a9c49
%global lerpkit_commit  5368bf1ff06a1ab1fb7365ad2ac89a368f5bce5d
%global shell_commit    4b4d26a6d20a613aa38fde79b69324fd00d9df3b
%global settings_commit 327de33a3cc3016c222b5f19ff6571ec00518e92
%global hyprlerp_commit 5f241a4fe78dd0fa85a4f11c75f599fe329b3d67
%global greetlerp_commit 4475ce6b9ddd7e218017d12bb1a7b92fcaeb0350

Name:           lerp
Version:        0.1.0
Release:        1%{?dist}
Summary:        Native C++23 Wayland desktop environment built on hyprlerp and LerpKit
License:        GPL-3.0-or-later AND MIT AND BSD-3-Clause
URL:            https://github.com/thelerp/lerp
ExclusiveArch:  x86_64

%if ! %{defined local_src_root}
Source0:        https://github.com/thelerp/lerp/archive/%{lerp_commit}/lerp-%{lerp_commit}.tar.gz
Source1:        https://github.com/thelerp/lerpkit/archive/%{lerpkit_commit}/lerpkit-%{lerpkit_commit}.tar.gz
Source2:        https://github.com/thelerp/shell/archive/%{shell_commit}/shell-%{shell_commit}.tar.gz
Source3:        https://github.com/thelerp/settings/archive/%{settings_commit}/settings-%{settings_commit}.tar.gz
Source4:        https://github.com/thelerp/hyprlerp/archive/%{hyprlerp_commit}/hyprlerp-%{hyprlerp_commit}.tar.gz
Source5:        https://github.com/thelerp/greetlerp/archive/%{greetlerp_commit}/greetlerp-%{greetlerp_commit}.tar.gz
%endif

BuildRequires:  cargo
BuildRequires:  cmake
BuildRequires:  gcc-c++
BuildRequires:  git
BuildRequires:  meson
BuildRequires:  pkgconf-pkg-config
BuildRequires:  python3
BuildRequires:  rust
BuildRequires:  abseil-cpp-devel
BuildRequires:  cairo-devel
BuildRequires:  cli11-devel
BuildRequires:  file-devel
BuildRequires:  giflib-devel
BuildRequires:  glib2-devel
%if 0%{?suse_version}
BuildRequires:  freetype2-devel
BuildRequires:  glslang-devel
BuildRequires:  liblcms2-devel
BuildRequires:  libpixman-1-0-devel
BuildRequires:  libpulse-devel
BuildRequires:  ninja
BuildRequires:  glaze-devel
BuildRequires:  hwdata
BuildRequires:  libiniparser-devel
BuildRequires:  libei-devel
BuildRequires:  libjpeg62-devel
BuildRequires:  libgbm-devel
BuildRequires:  lua55-devel
BuildRequires:  Mesa-libEGL-devel
BuildRequires:  Mesa-libGLESv2-devel
BuildRequires:  Mesa-libGLESv3-devel
BuildRequires:  muparser-devel
BuildRequires:  qt6-base-devel
BuildRequires:  qt6-base-private-devel
BuildRequires:  qt6-declarative-devel
BuildRequires:  qt6-declarative-private-devel
BuildRequires:  qt6-shadertools-devel
BuildRequires:  qt6-svg-devel
BuildRequires:  qt6-wayland-devel
BuildRequires:  qt6-wayland-private-devel
BuildRequires:  qt6-waylandclient-private-devel
BuildRequires:  seatd-devel
%else
BuildRequires:  freetype-devel
BuildRequires:  hwdata-devel
BuildRequires:  iniparser-devel
BuildRequires:  libei-devel
BuildRequires:  libeis-devel
BuildRequires:  libjpeg-turbo-devel
BuildRequires:  libglvnd-gles
BuildRequires:  lua-devel
BuildRequires:  mesa-libEGL-devel
BuildRequires:  mesa-libgbm-devel
BuildRequires:  muParser-devel
BuildRequires:  pulseaudio-libs-devel
BuildRequires:  qt6-qtbase-devel
BuildRequires:  qt6-qtbase-private-devel
BuildRequires:  qt6-qtdeclarative-devel
BuildRequires:  qt6-qtshadertools-devel
BuildRequires:  qt6-qtsvg-devel
BuildRequires:  qt6-qtwayland-devel
BuildRequires:  libseat-devel
BuildRequires:  glslang
BuildRequires:  lcms2-devel
BuildRequires:  ninja-build
BuildRequires:  pixman-devel
%endif
BuildRequires:  libcanberra-devel
BuildRequires:  libdisplay-info-devel
BuildRequires:  libdrm-devel
BuildRequires:  libglvnd-devel
BuildRequires:  libheif-devel
BuildRequires:  libinput-devel
BuildRequires:  libjxl-devel
BuildRequires:  libliftoff-devel
BuildRequires:  libpng-devel
BuildRequires:  librsvg2-devel
BuildRequires:  libspng-devel
BuildRequires:  libuuid-devel
BuildRequires:  libwebp-devel
BuildRequires:  libXcursor-devel
BuildRequires:  libxcb-devel
BuildRequires:  libxkbcommon-devel
BuildRequires:  libzip-devel
BuildRequires:  pam-devel
BuildRequires:  pango-devel
BuildRequires:  pipewire-devel
BuildRequires:  polkit-devel
BuildRequires:  pugixml-devel
BuildRequires:  re2-devel
BuildRequires:  readline-devel
BuildRequires:  sdbus-cpp-devel
BuildRequires:  systemd-devel
BuildRequires:  tomlplusplus-devel
BuildRequires:  vulkan-headers
BuildRequires:  wayland-devel
BuildRequires:  wayland-protocols-devel
BuildRequires:  xcb-util-devel
BuildRequires:  xcb-util-errors-devel
BuildRequires:  xcb-util-image-devel
BuildRequires:  xcb-util-renderutil-devel
BuildRequires:  xcb-util-wm-devel
BuildRequires:  zlib-ng-compat-devel

Requires:       hyprlerp = %{version}-%{release}
Requires:       lerpkit = %{version}-%{release}
Requires:       lerp-core = %{version}-%{release}
Requires:       lerp-shell = %{version}-%{release}
Requires:       bluez
Requires:       curl
Requires:       gnome-keyring
Requires:       gnome-keyring-pam
Requires:       grim
Requires:       gvfs
Requires:       iproute
Requires:       jq
Requires:       NetworkManager
Requires:       pipewire
Requires:       polkit
Requires:       power-profiles-daemon
Requires:       slurp
Requires:       upower
Requires:       wireplumber
Requires:       wl-clipboard
Requires:       xdg-desktop-portal
Requires:       xdg-desktop-portal-gtk
Requires:       xdg-user-dirs
%if 0%{?suse_version}
Requires:       dbus-1
Requires:       libnotify-tools
Requires:       libQt6Svg6
Requires:       pipewire-pulseaudio
Requires:       xwayland
%else
Requires:       dbus
Requires:       libnotify
Requires:       pipewire-pulseaudio
Requires:       qt6-qtsvg
Requires:       xorg-x11-server-Xwayland
%endif
Recommends:     greetlerp = %{version}-%{release}

%description
Native C++23 Wayland desktop environment built on hyprlerp and LerpKit,
linked against system Qt 6 and system libraries.

%package -n hyprlerp
Summary:        Lerp compositor (Hyprland fork with native titlebars, Liquid Glass, and Lua config)
License:        BSD-3-Clause

%description -n hyprlerp
Lerp Wayland compositor fork installed cleanly into /usr/lib/hyprlerp so stock
Hyprland remains co-installable.

%package -n greetlerp
Summary:        Lerp greetd fork with 2-VT KD_GRAPHICS seamless handover
License:        GPL-3.0-only

%description -n greetlerp
Lerp greetd login daemon installed into /usr/lib/greetlerp alongside
greetlerp.service.

%package -n lerp-core
Summary:        Lerp pure C++23 core libraries, settings daemon, and native CLI/portal helpers
License:        GPL-3.0-or-later

%description -n lerp-core
Core C++23 native libraries (liblerp-settings-core, liblerp-files-core,
liblerp-system-core, liblerp-system-bridges), lerp-settingsd, lerp-icon-cache,
and lerp-dev / lerp-portal / lerp-syshelper.

%package -n lerpkit
Summary:        Lerp pure C++23 UI SDK, pre-warmed worker pool, and Wayland shim
License:        MIT

%description -n lerpkit
GPU-accelerated C++23 desktop UI toolkit (liblerpkit, liblerpkit-qt-shim),
pre-warmed worker pool (lerpkit-pool, lerpkit-worker, lerpkit-launch),
and thumbnail worker.

%package -n lerp-shell
Summary:        Lerp pure C++23 desktop shell, greeter, lockscreen, and Settings plugin
License:        GPL-3.0-or-later
Requires:       lerp-core = %{version}-%{release}
Requires:       lerpkit = %{version}-%{release}
Requires:       jq

%description -n lerp-shell
Native C++23 desktop shell (lerp-shell, lerp-shell-ctl), Wayland greeter
and lockscreen (lerp-greeter, lerp-lock), and Settings LerpKit plugin.

%prep
rm -rf src-tree
mkdir -p src-tree
%if %{defined local_src_root}
for r in lerp lerpkit shell settings hyprlerp greetlerp; do
    mkdir -p "src-tree/$r"
    tar -C "%{local_src_root}/$r" --exclude=.git --exclude='./build*' --exclude='./target*' -cf - . \
        | tar -C "src-tree/$r" -xf -
done
%else
tar -xf %{SOURCE0} -C src-tree && mv src-tree/lerp-* src-tree/lerp
tar -xf %{SOURCE1} -C src-tree && mv src-tree/lerpkit-* src-tree/lerpkit
tar -xf %{SOURCE2} -C src-tree && mv src-tree/shell-* src-tree/shell
tar -xf %{SOURCE3} -C src-tree && mv src-tree/settings-* src-tree/settings
tar -xf %{SOURCE4} -C src-tree && mv src-tree/hyprlerp-* src-tree/hyprlerp
tar -xf %{SOURCE5} -C src-tree && mv src-tree/greetlerp-* src-tree/greetlerp
%endif

%build
bash src-tree/lerp/packaging/native/build-native-stack.sh build \
    --src-root "$PWD/src-tree" \
    --build-root "$PWD/_build" \
    --libexecdir libexec

%install
%if 0%{?suse_version}
pam_include="common-auth"
%else
pam_include="system-auth"
%endif
bash src-tree/lerp/packaging/native/build-native-stack.sh install \
    --component all \
    --src-root "$PWD/src-tree" \
    --build-root "$PWD/_build" \
    --destdir "%{buildroot}" \
    --pam-include "$pam_include" \
    --version "%{version}-%{release}"

%post -n greetlerp
if [ -d /sys/fs/selinux ]; then
    if command -v semanage >/dev/null 2>&1; then
        semanage fcontext -a -t xdm_exec_t '/usr/lib/greetlerp/bin/greetd' >/dev/null 2>&1 \
            || semanage fcontext -m -t xdm_exec_t '/usr/lib/greetlerp/bin/greetd' >/dev/null 2>&1 || :
    fi
    if command -v restorecon >/dev/null 2>&1; then
        restorecon -F /usr/lib/greetlerp/bin/greetd >/dev/null 2>&1 || :
    elif command -v chcon >/dev/null 2>&1; then
        chcon -t xdm_exec_t /usr/lib/greetlerp/bin/greetd >/dev/null 2>&1 || :
    fi
fi

%preun -n greetlerp
if [ "$1" -eq 0 ] && command -v systemctl >/dev/null 2>&1; then
    systemctl disable greetlerp.service >/dev/null 2>&1 || :
    systemctl daemon-reload >/dev/null 2>&1 || :
fi

%postun -n greetlerp
if [ "$1" -eq 0 ]; then
    if [ -d /sys/fs/selinux ] && command -v semanage >/dev/null 2>&1; then
        semanage fcontext -d '/usr/lib/greetlerp/bin/greetd' >/dev/null 2>&1 || :
    fi
    if command -v systemctl >/dev/null 2>&1; then
        systemctl daemon-reload >/dev/null 2>&1 || :
    fi
fi

%files -n hyprlerp
%license src-tree/hyprlerp/LICENSE
/usr/lib/hyprlerp

%files -n greetlerp
%license src-tree/greetlerp/LICENSE
/usr/lib/greetlerp
/usr/lib/systemd/system/greetlerp.service
/usr/lib/sysusers.d/greetlerp.conf

%files -n lerp-core
%license src-tree/lerp/LICENSE
/usr/lib/liblerp-settings-core.so*
/usr/lib/liblerp-files-core.so*
/usr/lib/liblerp-system-core.so*
/usr/lib/liblerp-system-bridges.so*
/usr/lib/cmake/LerpCore
/usr/include/lerp/core
/usr/bin/lerp-settingsd
/usr/bin/lerp-sync-toolkits
/usr/bin/lerp-config-ctl
/usr/bin/lerp-icon-cache
/usr/libexec/lerp
/usr/libexec/lerp-syshelper
/usr/share/dbus-1/system.d/org.lerp.SysHelper.conf
/usr/share/dbus-1/system-services/org.lerp.SysHelper.service
/usr/share/polkit-1/actions/org.lerp.syshelper.policy
/usr/bin/lerp-appearance
/usr/bin/lerp-keybinds
/usr/bin/lerp-monitor
/usr/bin/lerp-plugin
/usr/bin/lerp-share
/usr/bin/lerp-window
/usr/bin/lerp-workspace

%files -n lerpkit
%license src-tree/lerpkit/LICENSE
/usr/lib/liblerpkit.so*
/usr/lib/liblerpkit-qt-shim.so*
/usr/lib/cmake/LerpKit
/usr/include/lerp/kit
/usr/bin/lerpkit-pool
/usr/bin/lerpkit-worker
/usr/bin/lerpkit-launch
/usr/bin/lerp-thumb-worker
/usr/share/systemd/user/lerpkit-pool.service

%files -n lerp-shell
%license src-tree/shell/LICENSE
/usr/bin/lerp-shell
/usr/bin/lerp-shell-ctl
/usr/bin/lerp-greeter
/usr/bin/lerp-lock
/usr/bin/lerp-greeter-run
/usr/bin/lerp-greeter-session
/usr/bin/lerp-greeter-sync
/usr/lib/lerpkit/liblerpkit-settings.so
/usr/lib/cmake/LerpPluginSDK
/usr/include/lerp/shell
/usr/share/lerp/presets
/usr/share/lerp/greeter
/usr/share/lerp-greeter

%files
%license src-tree/lerp/LICENSE
%license src-tree/lerp/THIRD_PARTY_NOTICES.md
/usr/bin/hypr-titlebars
/usr/bin/hyprlerp-session
/usr/bin/lerp
/usr/bin/lerp-a11y
/usr/bin/lerp-battery
/usr/bin/lerp-bootstrap
/usr/bin/lerp-brightness-keyboard
/usr/bin/lerp-config
/usr/bin/lerp-dialog
/usr/bin/lerp-hook
/usr/bin/lerp-ime
/usr/bin/lerp-portal-globalshortcuts
/usr/bin/lerp-portal-setup
/usr/bin/lerp-profile
/usr/bin/lerp-reload
/usr/bin/lerp-repo
/usr/bin/lerp-restore
/usr/bin/lerp-scale-fix
/usr/bin/lerp-sensors
/usr/bin/lerp-session
/usr/bin/lerp-settings
/usr/bin/lerp-setup
/usr/bin/lerp-share-picker
/usr/bin/lerp-start
/usr/bin/lerp-theme
/usr/bin/lerp-titlebars
/usr/bin/lerp-update
/usr/bin/lerp-user-setup
/usr/bin/lerp-window-doctor
/usr/bin/nvim-help
/usr/share/lerp/lib
/usr/share/lerp/themes
/usr/share/lerp/wallpapers
/usr/share/lerp/defaults/config/hypr
/usr/share/lerp/defaults/config/hypr-lerp
/usr/share/lerp/defaults/share
/usr/share/lerp/.version
/usr/share/applications/org.lerp.Settings.desktop
/usr/share/wayland-sessions/lerp.desktop
%config(noreplace) /etc/pam.d/lerp-lock

%changelog
* Wed Dec 30 2026 dpejoh <me@dpejoh.com> - 0.1.0-1
- Pure C++23 native /usr packaging (zero QML)
