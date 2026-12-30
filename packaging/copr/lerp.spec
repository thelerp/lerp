# Offline-buildable Fedora/COPR spec for the consolidated Lerp platform
# (session, pure C++23 core libraries/daemons, and greeter installer/configs).
# Build order: 2 of 2 (after hyprlerp, greetlerp, lerpkit).
Name:           lerp
Version:        0.1.0
Release:        1%{?dist}
Summary:        Native C++23 Wayland desktop engine, core libraries, and session tools for Lerp
License:        GPL-3.0-or-later AND MIT
URL:            https://github.com/thelerp/lerp
ExclusiveArch:  x86_64

Source0:        lerp-%{version}.tar.gz

BuildRequires:  cmake >= 3.25
BuildRequires:  gcc-c++
BuildRequires:  ninja-build
BuildRequires:  pkgconf-pkg-config
BuildRequires:  glib2-devel
BuildRequires:  pam-devel
BuildRequires:  polkit-devel
BuildRequires:  pulseaudio-libs-devel
BuildRequires:  qt6-qtbase-devel
BuildRequires:  qt6-qtwayland-devel
BuildRequires:  systemd-rpm-macros
BuildRequires:  wayland-devel
BuildRequires:  wayland-protocols-devel
BuildRequires:  zlib-ng-compat-devel

Requires:       %{name}-core = %{version}-%{release}
Requires:       %{name}-desktop = %{version}-%{release}

%description
Lerp is a pure C++23 Wayland desktop built on hyprlerp and LerpKit.

%package core
Summary:        Lerp C++23 core libraries, daemons, and Polkit system helper
Requires:       polkit
Requires:       qt6-qtsvg

%description core
Provides the pure C++23 core libraries (liblerp-settings-core, liblerp-files-core,
liblerp-system-core, liblerp-system-bridges), daemons (lerp-settingsd,
lerp-syshelper), and native CLI helpers (lerp-config-ctl, lerp-sync-toolkits,
lerp-icon-cache).

%package desktop
Summary:        Lerp Wayland session, compositor configuration, and CLI tools
Requires:       %{name}-core = %{version}-%{release}
Requires:       hyprlerp
Requires:       lerpkit
Requires:       lerp-shell
Requires:       dbus-daemon
Requires:       pipewire
Requires:       polkit
Requires:       wireplumber
Requires:       xdg-desktop-portal
Requires:       xdg-desktop-portal-gtk

%description desktop
Installs the Lerp Wayland session entry, compositor Lua configuration,
lerp-portal D-Bus portal, and user CLI tools.

%prep
%autosetup -n lerp-%{version}

%build
cmake -S core -B _build/core -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=%{_prefix} \
    -DCMAKE_INSTALL_LIBDIR=%{_libdir} \
    -DCMAKE_INSTALL_LIBEXECDIR=%{_libexecdir} \
    -DSETTINGSCORE_INSTALL_SYSHELPER=ON \
    -DSETTINGSCORE_BUILD_TESTS=OFF
cmake --build _build/core %{?_smp_mflags}

cmake -S tools/lerp-dev -B _build/tools -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=%{_prefix} \
    -DCMAKE_INSTALL_LIBEXECDIR=%{_libexecdir} \
    -DCMAKE_DISABLE_FIND_PACKAGE_LerpKit=ON \
    -DLERPDEV_BUILD_TESTS=OFF
cmake --build _build/tools %{?_smp_mflags}

%install
DESTDIR=%{buildroot} cmake --install _build/core
DESTDIR=%{buildroot} cmake --install _build/tools

install -d %{buildroot}%{_bindir} %{buildroot}%{_libexecdir}/lerp
for bin in bin/*; do
    [ -f "$bin" ] || continue
    name="$(basename "$bin")"
    case "$name" in
        lerp|lerp-start|lerp-settings|lerp-user-setup)
            install -Dm755 "$bin" "%{buildroot}%{_bindir}/${name}"
            ;;
        *)
            install -Dm755 "$bin" "%{buildroot}%{_libexecdir}/lerp/${name}"
            ;;
    esac
done
install -Dm755 compositor/hyprlerp-session %{buildroot}%{_bindir}/hyprlerp-session

install -d %{buildroot}%{_datadir}/lerp
cp -a config %{buildroot}%{_datadir}/lerp/config
[ -d assets/wallpapers ] && cp -a assets/wallpapers %{buildroot}%{_datadir}/lerp/wallpapers

install -Dm644 packaging/templates/session/lerp.desktop.in %{buildroot}%{_datadir}/wayland-sessions/lerp.desktop
sed -i \
    -e 's|@COMMENT@|Lerp desktop session (hyprlerp)|g' \
    -e 's|@EXEC@|/usr/bin/hyprlerp-session|g' \
    -e 's|@TRY_EXEC_LINE@||g' \
    %{buildroot}%{_datadir}/wayland-sessions/lerp.desktop

install -Dm644 packaging/templates/session/lerp-lock.pam.in %{buildroot}%{_sysconfdir}/pam.d/lerp-lock
sed -i \
    -e 's|@MANAGER@|lerp|g' \
    -e 's|@PAM_INCLUDE@|system-auth|g' \
    %{buildroot}%{_sysconfdir}/pam.d/lerp-lock

%files
%license LICENSE THIRD_PARTY_NOTICES.md

%files core
%license LICENSE
%{_libdir}/liblerp-settings-core.so*
%{_libdir}/liblerp-files-core.so*
%{_libdir}/liblerp-system-core.so*
%{_libdir}/liblerp-system-bridges.so*
%{_libdir}/cmake/LerpCore
%{_includedir}/lerp/core
%{_bindir}/lerp-settingsd
%{_bindir}/lerp-sync-toolkits
%{_bindir}/lerp-config-ctl
%{_bindir}/lerp-icon-cache
%{_libexecdir}/lerp-syshelper
%{_datadir}/dbus-1/system-services/org.lerp.SysHelper.service
%{_datadir}/dbus-1/system.d/org.lerp.SysHelper.conf
%{_datadir}/polkit-1/actions/org.lerp.syshelper.policy

%files desktop
%license LICENSE THIRD_PARTY_NOTICES.md
%{_bindir}/lerp
%{_bindir}/lerp-start
%{_bindir}/lerp-settings
%{_bindir}/lerp-user-setup
%{_bindir}/hyprlerp-session
%{_libexecdir}/lerp/lerp-dev
%{_libexecdir}/lerp/lerp-portal
%{_libexecdir}/lerp/*
%exclude %{_libexecdir}/lerp/lerp-syshelper
%{_datadir}/lerp/config/
%{_datadir}/lerp/wallpapers/
%{_datadir}/wayland-sessions/lerp.desktop
%config(noreplace) %{_sysconfdir}/pam.d/lerp-lock

%changelog
* Wed Dec 30 2026 dpejoh <me@dpejoh.com> - 0.1.0-1
- Pure C++23 offline-buildable split COPR spec (zero QML)
