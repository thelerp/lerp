# Offline-buildable Fedora/COPR spec for the consolidated Lerp platform
# (session + core QML SDK + greeter backend).
# Build order: 2 of 5 (after hyprlerp, quicklerp, greetlerp).
Name:           lerp
Version:        0.1.0
Release:        1%{?dist}
Summary:        Wayland desktop engine, QML SDK, and greeter backend for Lerp
License:        GPL-3.0-or-later AND MIT
URL:            https://github.com/thelerp/lerp
ExclusiveArch:  x86_64

Source0:        lerp-%{version}.tar.gz

BuildRequires:  cmake >= 3.25
BuildRequires:  gcc-c++
BuildRequires:  ninja-build
BuildRequires:  pkgconf-pkg-config
BuildRequires:  libnl3-devel
BuildRequires:  pam-devel
BuildRequires:  polkit-devel
BuildRequires:  qt6-qtbase-devel
BuildRequires:  qt6-qtbase-private-devel
BuildRequires:  qt6-qtdeclarative-devel
BuildRequires:  qt6-qtwayland-devel
BuildRequires:  systemd-rpm-macros
BuildRequires:  tomlplusplus-devel
BuildRequires:  wayland-devel
BuildRequires:  wayland-protocols-devel

Requires:       %{name}-core = %{version}-%{release}
Requires:       %{name}-desktop = %{version}-%{release}

%description
Lerp is a Wayland desktop engine built on Hyprland (hyprlerp) and Quickshell
(quicklerp), cleanly separated into engine + SDK + swappable Look packages.

%package core
Summary:        Lerp C++23 core libraries, daemons, and Polkit system helper
Requires:       polkit

%description core
Provides the pure C++23 core libraries (liblerp-settings-core, liblerp-files-core,
liblerp-system-core, liblerp-system-bridges), daemons (lerp-settingsd,
lerp-syshelper), and native CLI helpers (lerp-config-ctl, lerp-sync-toolkits,
lerp-icon-cache).

%package greeter
Summary:        Lerp login greeter backend and fallback UI
Requires:       %{name}-core = %{version}-%{release}
Requires:       greetlerp
Requires:       hyprlerp
Requires:       quicklerp

%description greeter
Provides Lerp.Greeter QML backend, session launcher, greeter sync helpers,
and the minimal fallback login UI.

%package desktop
Summary:        Lerp Wayland session, compositor configuration, and CLI tools
Requires:       %{name}-core = %{version}-%{release}
Requires:       hyprlerp
Requires:       quicklerp
Requires:       dbus-daemon
Requires:       pipewire
Requires:       polkit
Requires:       wireplumber
Requires:       xdg-desktop-portal
Requires:       xdg-desktop-portal-gtk
Recommends:     lerp-look-mac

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
    -DBUILD_TESTING=OFF
cmake --build _build/tools %{?_smp_mflags}

%install
DESTDIR=%{buildroot} cmake --install _build/core

install -Dm755 _build/tools/lerp-dev %{buildroot}%{_libexecdir}/lerp/lerp-dev
install -Dm755 _build/tools/lerp-portal %{buildroot}%{_libexecdir}/lerp/lerp-portal

install -d %{buildroot}%{_bindir} %{buildroot}%{_libexecdir}/lerp
for bin in bin/*; do
    [ -f "$bin" ] || continue
    name="$(basename "$bin")"
    case "$name" in
        lerp|lerp-start|lerp-settings|lerp-user-setup|hyprlerp-session)
            install -Dm755 "$bin" "%{buildroot}%{_bindir}/${name}"
            ;;
        *)
            install -Dm755 "$bin" "%{buildroot}%{_libexecdir}/lerp/${name}"
            ;;
    esac
done

install -d %{buildroot}%{_datadir}/lerp
cp -a config %{buildroot}%{_datadir}/lerp/config
install -d %{buildroot}%{_libdir}/lerp/qml/Lerp/Greeter
cp -a greeter/qml/LerpGreeter/* %{buildroot}%{_libdir}/lerp/qml/Lerp/Greeter/ 2>/dev/null || \
    cp -a greeter/qml/* %{buildroot}%{_libdir}/lerp/qml/Lerp/Greeter/

install -d %{buildroot}%{_datadir}/lerp/greeter
cp -a greeter/config greeter/qml %{buildroot}%{_datadir}/lerp/greeter/
for gbin in greeter/bin/*; do
    [ -f "$gbin" ] || continue
    install -Dm755 "$gbin" "%{buildroot}%{_libexecdir}/lerp/$(basename "$gbin")"
done

install -Dm644 packaging/templates/session/lerp.desktop %{buildroot}%{_datadir}/wayland-sessions/lerp.desktop
install -Dm644 packaging/templates/pam/lerp-lock.pam %{buildroot}%{_sysconfdir}/pam.d/lerp-lock

%files
%license LICENSE THIRD_PARTY_NOTICES.md

%files core
%license LICENSE
%{_libdir}/liblerp-settings-core.so*
%{_libdir}/liblerp-files-core.so*
%{_libdir}/liblerp-system-core.so*
%{_libdir}/liblerp-system-bridges.so*
%{_includedir}/lerp/core
%{_bindir}/lerp-settingsd
%{_bindir}/lerp-sync-toolkits
%{_bindir}/lerp-config-ctl
%{_bindir}/lerp-icon-cache
%{_libexecdir}/lerp-syshelper
%{_datadir}/dbus-1/system-services/org.lerp.SysHelper.service
%{_datadir}/dbus-1/system.d/org.lerp.SysHelper.conf
%{_datadir}/polkit-1/actions/org.lerp.syshelper.policy

%files greeter
%license LICENSE
%{_datadir}/lerp/greeter/
%{_libexecdir}/lerp/lerp-greeter-*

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
%exclude %{_libexecdir}/lerp/lerp-greeter-*
%{_datadir}/lerp/config/
%{_datadir}/wayland-sessions/lerp.desktop
%config(noreplace) %{_sysconfdir}/pam.d/lerp-lock

%changelog
* Mon Dec 14 2026 dpejoh <me@dpejoh.com> - 0.1.0-1
- Initial offline-buildable split COPR spec (lerp-core, lerp-greeter, lerp-desktop)
