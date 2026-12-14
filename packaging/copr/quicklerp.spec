# Offline-buildable Fedora/COPR spec for quicklerp (Lerp's Quickshell fork).
# Build order: 1 of 5 (parallel with hyprlerp & greetlerp).
Name:           quicklerp
Version:        0.1.0
Release:        1%{?dist}
Summary:        Qt6/QML Wayland shell runtime for the Lerp desktop (Quickshell fork)
License:        LGPL-3.0-only
URL:            https://github.com/thelerp/quicklerp
ExclusiveArch:  x86_64

Source0:        quicklerp-%{version}.tar.gz

BuildRequires:  cmake >= 3.25
BuildRequires:  gcc-c++
BuildRequires:  ninja-build
BuildRequires:  pkgconf-pkg-config
BuildRequires:  cli11-devel
BuildRequires:  jemalloc-devel
BuildRequires:  libdrm-devel
BuildRequires:  mesa-libgbm-devel
BuildRequires:  pam-devel
BuildRequires:  pipewire-devel
BuildRequires:  polkit-devel
BuildRequires:  qt6-qtbase-devel
BuildRequires:  qt6-qtbase-private-devel
BuildRequires:  qt6-qtdeclarative-devel
BuildRequires:  qt6-qtshadertools-devel
BuildRequires:  qt6-qtsvg-devel
BuildRequires:  qt6-qtwayland-devel
BuildRequires:  spirv-tools
BuildRequires:  wayland-devel
BuildRequires:  wayland-protocols-devel

%description
quicklerp is the Lerp desktop's Qt6/QML Wayland shell runtime, based on
Quickshell with Lerp session, PAM, and Hyprland IPC fixes.

%prep
%autosetup -n quicklerp-%{version}

%build
%cmake -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_LIBDIR=%{_libdir} \
    -DINSTALL_QML_PREFIX=%{_libdir}/qt6/qml \
    -DCRASH_REPORTER=OFF \
    -DBUILD_TESTING=OFF
%cmake_build

%install
%cmake_install

%files
%license LICENSE
%{_bindir}/qs
%{_bindir}/quickshell
%{_libdir}/qt6/qml/Quickshell/

%changelog
* Mon Dec 14 2026 dpejoh <me@dpejoh.com> - 0.1.0-1
- Initial offline-buildable COPR spec for quicklerp
