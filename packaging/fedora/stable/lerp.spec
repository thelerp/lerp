# Generated from packaging/fedora/lerp.spec.in by packaging/sync.py — do not edit directly.
%global _lto_cflags %{nil}
%global __provides_exclude_from ^/usr/lib/hyprlerp/lib/.*$
%if 0%{?suse_version}
%global __requires_exclude ^((lib(aquamarine|hyprutils|hyprgraphics|hyprlang|hyprwire|hyprtoolkit|hyprtoolkit-lua|hyprcursor)\\.so.*)|(qt6qmlimport\\(.*\\)))$
%else
%global __requires_exclude ^lib(aquamarine|hyprutils|hyprgraphics|hyprlang|hyprwire|hyprtoolkit|hyprtoolkit-lua|hyprcursor)\\.so.*$
%endif

# Pinned commits synchronized with channels/stable.lock via packaging/sync.py
%global lerp_commit     3f1bb34585d949b93ebadd713af4aed84bb58749
%global mac_commit      24e6a52d1e5deefe4190c3098bd1846cd6226fcc
%global hyprlerp_commit 45d974f61d0b12dc8d4f098d365a60685e9af750
%global quicklerp_commit 766c133f4bb607a5acb3aff3a708f5a65265bd7c
%global greetlerp_commit c75f8784ffc8a7bdd5b832c3d3663637be2f0d89

Name:           lerp
Version:        0.1.0
Release:        1%{?dist}
Summary:        macOS-inspired Wayland desktop environment built on hyprlerp and quicklerp
License:        GPL-3.0-or-later AND MIT AND BSD-3-Clause AND OFL-1.1
URL:            https://github.com/thelerp/lerp
ExclusiveArch:  x86_64

%if ! %{defined local_src_root}
Source0:        https://github.com/thelerp/lerp/archive/%{lerp_commit}/lerp-%{lerp_commit}.tar.gz
Source1:        https://github.com/thelerp/mac/archive/%{mac_commit}/mac-%{mac_commit}.tar.gz
Source2:        https://github.com/thelerp/hyprlerp/archive/%{hyprlerp_commit}/hyprlerp-%{hyprlerp_commit}.tar.gz
Source3:        https://github.com/thelerp/quicklerp/archive/%{quicklerp_commit}/quicklerp-%{quicklerp_commit}.tar.gz
Source4:        https://github.com/thelerp/greetlerp/archive/%{greetlerp_commit}/greetlerp-%{greetlerp_commit}.tar.gz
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
BuildRequires:  glslang-devel
BuildRequires:  liblcms2-devel
BuildRequires:  libpixman-1-0-devel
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
BuildRequires:  qt6-multimedia-devel
BuildRequires:  qt6-shadertools-devel
BuildRequires:  qt6-svg-devel
BuildRequires:  qt6-wayland-devel
BuildRequires:  qt6-wayland-private-devel
BuildRequires:  qt6-waylandclient-private-devel
BuildRequires:  seatd-devel
%else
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
BuildRequires:  qt6-qtbase-devel
BuildRequires:  qt6-qtbase-private-devel
BuildRequires:  qt6-qtdeclarative-devel
BuildRequires:  qt6-qtmultimedia-devel
BuildRequires:  qt6-qtshadertools-devel
BuildRequires:  qt6-qtsvg-devel
BuildRequires:  qt6-qtwayland-devel
BuildRequires:  libseat-devel
BuildRequires:  glslang
BuildRequires:  lcms2-devel
BuildRequires:  ninja-build
BuildRequires:  pixman-devel
%endif
BuildRequires:  jemalloc-devel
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
Requires:       quicklerp = %{version}-%{release}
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
Requires:       pipewire-pulseaudio
Requires:       xwayland
%else
Requires:       dbus
Requires:       libnotify
Requires:       pipewire-pulseaudio
Requires:       xorg-x11-server-Xwayland
%endif
Recommends:     greetlerp = %{version}-%{release}

%description
macOS-inspired Wayland desktop environment built on hyprlerp and quicklerp,
linked against Fedora system Qt 6 and system libraries.

%package -n hyprlerp
Summary:        Lerp compositor (Hyprland fork with native titlebars, Liquid Glass, and Lua config)
License:        BSD-3-Clause

%description -n hyprlerp
Lerp Wayland compositor fork installed cleanly into /usr/lib/hyprlerp so stock
Hyprland remains co-installable.

%package -n quicklerp
Summary:        Lerp Quickshell fork with SharedRhiRenderLoop, linked against system Qt 6
License:        LGPL-3.0-only

%description -n quicklerp
Lerp Quickshell runtime installed into /usr/lib/quicklerp and linked dynamically
against Fedora system Qt 6.

%package -n greetlerp
Summary:        Lerp greetd fork with 2-VT KD_GRAPHICS seamless handover
License:        GPL-3.0-only

%description -n greetlerp
Lerp greetd login daemon installed into /usr/lib/greetlerp alongside
greetlerp.service.

%package -n lerp-core
Summary:        Lerp C++ QML modules, LerpCore services, and native CLI/portal helpers
License:        GPL-3.0-or-later

%description -n lerp-core
Core C++ QML plugins under /usr/lib/lerp/qml, LerpCore QML services, and
lerp-dev / lerp-portal / lerp-syshelper.

%package -n lerp-shell
Summary:        Lerp Quickshell UI modules and LerpGreeter backend
License:        GPL-3.0-or-later
Requires:       lerp-core = %{version}-%{release}
Requires:       quicklerp = %{version}-%{release}
Requires:       jq

%description -n lerp-shell
Quickshell configuration modules (Mac, LerpSettings, LerpLock, LerpGreeter,
LerpSurfaceKit) and LerpGreeter backend.

%prep
rm -rf src-tree
mkdir -p src-tree
%if %{defined local_src_root}
for r in lerp mac hyprlerp quicklerp greetlerp; do
    mkdir -p "src-tree/$r"
    tar -C "%{local_src_root}/$r" --exclude=.git --exclude='./build*' --exclude='./target*' -cf - . \
        | tar -C "src-tree/$r" -xf -
done
%else
tar -xf %{SOURCE0} -C src-tree && mv src-tree/lerp-* src-tree/lerp
tar -xf %{SOURCE1} -C src-tree && mv src-tree/mac-* src-tree/mac
tar -xf %{SOURCE2} -C src-tree && mv src-tree/hyprlerp-* src-tree/hyprlerp
tar -xf %{SOURCE3} -C src-tree && mv src-tree/quicklerp-* src-tree/quicklerp
tar -xf %{SOURCE4} -C src-tree && mv src-tree/greetlerp-* src-tree/greetlerp
%endif

%build
mkdir -p _hyprdeps
bash src-tree/lerp/packaging/native/build-hyprlerp-deps.sh \
    --hyprlerp-src "$PWD/src-tree/hyprlerp" \
    --prefix "$PWD/_hyprdeps"

(
    export PKG_CONFIG_PATH="$PWD/_hyprdeps/lib/pkgconfig:$PWD/_hyprdeps/share/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
    export CMAKE_PREFIX_PATH="$PWD/_hyprdeps${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
    export PATH="$PWD/_hyprdeps/bin:$PATH"
    cmake -S src-tree/hyprlerp -B build-hyprlerp -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr/lib/hyprlerp \
        -DCMAKE_INSTALL_LIBDIR=/usr/lib/hyprlerp/lib \
        -DCMAKE_INSTALL_RPATH='$ORIGIN/../lib' \
        -DCMAKE_BUILD_WITH_INSTALL_RPATH=ON \
        -DNO_HYPRPM=ON \
        -DNO_UWSM=ON \
        -DBUILD_TESTING=OFF
    cmake --build build-hyprlerp %{?_smp_mflags}
)

cmake -S src-tree/quicklerp -B build-quicklerp -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr/lib/quicklerp \
    -DCMAKE_INSTALL_LIBDIR=lib \
    -DDISTRIBUTOR="Lerp Native (Fedora)" \
    -DDISTRIBUTOR_DEBUGINFO_AVAILABLE=NO \
    -DINSTALL_QML_PREFIX=qml \
    -DX11=OFF \
    -DI3=OFF \
    -DCRASH_HANDLER=OFF \
    -DBUILD_TESTING=OFF
cmake --build build-quicklerp %{?_smp_mflags}

(
    cd src-tree/greetlerp
    cargo build --release --locked -p greetd -p agreety
)

cmake -S src-tree/lerp/core/settings-core -B build-settings-core -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DCMAKE_INSTALL_LIBDIR=lib \
    -DCMAKE_INSTALL_LIBEXECDIR=libexec \
    -DSETTINGSCORE_QML_INSTALL_DIR=/usr/lib/lerp/qml \
    -DSETTINGSCORE_INSTALL_SYSHELPER=ON \
    -DSETTINGSCORE_BUILD_TESTS=OFF \
    -DSETTINGSCORE_SCHEMA_DIR="$PWD/src-tree/lerp/core/qml/Lerp/Core/settings/schema"
cmake --build build-settings-core %{?_smp_mflags}

cmake -S src-tree/lerp/tools/lerp-dev -B build-lerp-dev -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DCMAKE_INSTALL_LIBEXECDIR=libexec \
    -DLERPDEV_BUILD_TESTS=OFF
cmake --build build-lerp-dev %{?_smp_mflags}

%install
DESTDIR="%{buildroot}" cmake --install build-hyprlerp
rm -f %{buildroot}/usr/lib/hyprlerp/share/hypr/wall*.png
install -d %{buildroot}/usr/lib/hyprlerp/lib
cp -a _hyprdeps/lib/lib*.so* %{buildroot}/usr/lib/hyprlerp/lib/

DESTDIR="%{buildroot}" cmake --install build-quicklerp
if [ -e %{buildroot}/usr/lib/quicklerp/bin/quickshell ] && [ ! -e %{buildroot}/usr/lib/quicklerp/bin/qs ]; then
    ln -sfn quickshell %{buildroot}/usr/lib/quicklerp/bin/qs
fi

install -Dm755 src-tree/greetlerp/target/release/greetd %{buildroot}/usr/lib/greetlerp/bin/greetd
install -Dm755 src-tree/greetlerp/target/release/agreety %{buildroot}/usr/lib/greetlerp/bin/agreety
install -d %{buildroot}/usr/lib/systemd/system %{buildroot}/usr/lib/sysusers.d
cat > %{buildroot}/usr/lib/systemd/system/greetlerp.service <<'EOF'
[Unit]
Description=Greeter daemon (greetlerp)
After=systemd-user-sessions.service systemd-logind.service accounts-daemon.service plymouth-quit-wait.service
After=getty@tty1.service kmsconvt@tty1.service
Conflicts=greetd.service gdm.service sddm.service getty@tty1.service kmsconvt@tty1.service
PartOf=graphical.target
OnFailure=plymouth-quit.service
StartLimitBurst=5
StartLimitIntervalSec=30

[Service]
Type=simple
ExecStart=/usr/lib/greetlerp/bin/greetd
KillMode=mixed
IgnoreSIGPIPE=no
SendSIGHUP=yes
TimeoutStopSec=30s
KeyringMode=shared
Restart=always
RestartSec=1

[Install]
Alias=display-manager.service
EOF
cat > %{buildroot}/usr/lib/sysusers.d/greetlerp.conf <<'EOF'
u greeter - "Lerp greeter user" - -
m greeter video
m greeter render
m greeter input
EOF

DESTDIR="%{buildroot}" cmake --install build-settings-core
DESTDIR="%{buildroot}" cmake --install build-lerp-dev
install -d %{buildroot}/usr/share/lerp/qml/Lerp %{buildroot}/usr/bin
cp -a src-tree/lerp/core/qml/Lerp/Core %{buildroot}/usr/share/lerp/qml/Lerp/Core
for f in src-tree/lerp/core/bin/*; do
    [ -f "$f" ] && install -Dm755 "$f" %{buildroot}/usr/bin/"$(basename -- "$f")"
done

install -d %{buildroot}/usr/share/lerp/defaults/config/quickshell %{buildroot}/usr/share/lerp/greeter %{buildroot}/usr/share/lerp-greeter/themes
if [ -d "src-tree/mac/desktop" ]; then
    cp -a src-tree/mac/desktop %{buildroot}/usr/share/lerp/defaults/config/quickshell/Mac
    [ -d src-tree/mac/settings ] && cp -a src-tree/mac/settings %{buildroot}/usr/share/lerp/defaults/config/quickshell/LerpSettings
    [ -d src-tree/mac/lock ] && cp -a src-tree/mac/lock %{buildroot}/usr/share/lerp/defaults/config/quickshell/LerpLock
    [ -d src-tree/mac/greeter ] && cp -a src-tree/mac/greeter %{buildroot}/usr/share/lerp/defaults/config/quickshell/LerpGreeter
    [ -d src-tree/mac/greeter ] && cp -a src-tree/mac/greeter %{buildroot}/usr/share/lerp-greeter/themes/mac
    [ -d src-tree/mac/surface ] && cp -a src-tree/mac/surface %{buildroot}/usr/share/lerp/defaults/config/quickshell/LerpSurfaceKit
else
    for shell in Mac LerpSettings LerpLock LerpGreeter LerpSurfaceKit; do
        if [ -d "src-tree/mac/config/quickshell/$shell" ]; then
            cp -a "src-tree/mac/config/quickshell/$shell" %{buildroot}/usr/share/lerp/defaults/config/quickshell/
        fi
    done
fi
for sub in qml config bin scripts; do
    if [ -d "src-tree/lerp/greeter/$sub" ]; then
        cp -a "src-tree/lerp/greeter/$sub" %{buildroot}/usr/share/lerp/greeter/
    fi
done
for f in src-tree/lerp/greeter/bin/*; do
    [ -f "$f" ] && install -Dm755 "$f" %{buildroot}/usr/bin/"$(basename -- "$f")"
done

install -d %{buildroot}/usr/share/lerp/lib \
           %{buildroot}/usr/share/lerp/themes \
           %{buildroot}/usr/share/lerp/defaults/config/hypr/conf.d \
           %{buildroot}/usr/share/lerp/defaults/share/applications \
           %{buildroot}/usr/share/applications \
           %{buildroot}/usr/share/wayland-sessions \
           %{buildroot}/etc/pam.d

for f in src-tree/lerp/bin/*; do
    [ -f "$f" ] && install -Dm755 "$f" %{buildroot}/usr/bin/"$(basename -- "$f")"
done
install -Dm755 src-tree/lerp/compositor/hyprlerp-session %{buildroot}/usr/bin/hyprlerp-session
install -Dm644 src-tree/lerp/lib/lerp-common.sh %{buildroot}/usr/share/lerp/lib/lerp-common.sh
cp -a src-tree/lerp/config/hypr/. %{buildroot}/usr/share/lerp/defaults/config/hypr/
if [ -f %{buildroot}/usr/share/lerp/defaults/config/hypr/user/99-local.lua ]; then
    cp -a %{buildroot}/usr/share/lerp/defaults/config/hypr/user/99-local.lua %{buildroot}/usr/share/lerp/defaults/config/hypr/conf.d/99-local.lua
    rm -rf %{buildroot}/usr/share/lerp/defaults/config/hypr/user
fi
if [ -d src-tree/lerp/config/hypr-lerp ]; then
    cp -a src-tree/lerp/config/hypr-lerp %{buildroot}/usr/share/lerp/defaults/config/hypr-lerp
fi
if [ -d src-tree/lerp/config/themes ]; then
    cp -a src-tree/lerp/config/themes/. %{buildroot}/usr/share/lerp/themes/
fi
install -Dm644 src-tree/lerp/applications/org.lerp.Settings.desktop %{buildroot}/usr/share/applications/org.lerp.Settings.desktop
install -Dm644 src-tree/lerp/applications/mimeapps.list %{buildroot}/usr/share/lerp/defaults/share/applications/mimeapps.list
install -Dm644 src-tree/lerp/applications/xdg-terminals.list %{buildroot}/usr/share/lerp/defaults/share/xdg-terminals.list

cat > %{buildroot}/usr/share/wayland-sessions/lerp.desktop <<'EOF'
[Desktop Entry]
Name=Lerp
Comment=Lerp desktop session (hyprlerp)
Exec=/usr/bin/hyprlerp-session
Type=Application
DesktopNames=Hyprland
EOF

%if 0%{?suse_version}
cat > %{buildroot}/etc/pam.d/lerp-lock <<'EOF'
#%PAM-1.0
# Lerp lockscreen PAM configuration (managed by lerp)
auth        include     common-auth
EOF
%else
cat > %{buildroot}/etc/pam.d/lerp-lock <<'EOF'
#%PAM-1.0
# Lerp lockscreen PAM configuration (managed by lerp)
auth        include     system-auth
EOF
%endif

printf '%s-%s\n' "%{version}" "%{release}" > %{buildroot}/usr/share/lerp/.version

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

%files -n quicklerp
%license src-tree/quicklerp/LICENSE
/usr/lib/quicklerp

%files -n greetlerp
%license src-tree/greetlerp/LICENSE
/usr/lib/greetlerp
/usr/lib/systemd/system/greetlerp.service
/usr/lib/sysusers.d/greetlerp.conf

%files -n lerp-core
%license src-tree/lerp/LICENSE
/usr/lib/lerp/qml
/usr/lib/liblerp-settings-core.so*
/usr/lib/liblerp-system-core.so*
/usr/lib/liblerp-system-bridges.so*
/usr/bin/lerp-settingsd
/usr/bin/lerp-sync-toolkits
/usr/bin/lerp-config-ctl
/usr/libexec/lerp
/usr/libexec/lerp-syshelper
/usr/share/dbus-1/system.d/org.lerp.SysHelper.conf
/usr/share/dbus-1/system-services/org.lerp.SysHelper.service
/usr/share/polkit-1/actions/org.lerp.syshelper.policy
/usr/share/lerp/qml/Lerp/Core
/usr/bin/lerp-appearance
/usr/bin/lerp-keybinds
/usr/bin/lerp-monitor
/usr/bin/lerp-plugin
/usr/bin/lerp-share
/usr/bin/lerp-window
/usr/bin/lerp-workspace

%files -n lerp-shell
%license src-tree/mac/LICENSE
/usr/share/lerp/defaults/config/quickshell
/usr/share/lerp/greeter
/usr/share/lerp-greeter/themes
/usr/bin/lerp-greeter-run
/usr/bin/lerp-greeter-session
/usr/bin/lerp-greeter-sync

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
/usr/bin/lerp-capture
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
/usr/bin/lerp-shell-select
/usr/bin/lerp-start
/usr/bin/lerp-theme
/usr/bin/lerp-titlebars
/usr/bin/lerp-update
/usr/bin/lerp-user-setup
/usr/bin/lerp-window-doctor
/usr/bin/nvim-help
/usr/share/lerp/lib
/usr/share/lerp/themes
/usr/share/lerp/defaults/config/hypr
/usr/share/lerp/defaults/config/hypr-lerp
/usr/share/lerp/defaults/share
/usr/share/lerp/.version
/usr/share/applications/org.lerp.Settings.desktop
/usr/share/wayland-sessions/lerp.desktop
%config(noreplace) /etc/pam.d/lerp-lock

%changelog
* Fri Dec 11 2026 dpejoh <me@dpejoh.com> - 0.1.0-1
- Native /usr dual-mode packaging for Fedora
