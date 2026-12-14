# Offline-buildable Fedora/COPR spec for hyprlerp (Lerp's Hyprland compositor fork).
# Build order: 1 of 5 (parallel with quicklerp & greetlerp).
%global _lto_cflags %{nil}
%global __provides_exclude_from ^%{_libdir}/hyprlerp/.*$
%global __requires_exclude ^lib(aquamarine|hyprutils|hyprgraphics|hyprlang|hyprwire|hyprtoolkit|hyprtoolkit-lua|hyprcursor)\.so.*$

Name:           hyprlerp
Version:        0.1.0
Release:        1%{?dist}
Summary:        Wayland compositor for the Lerp desktop (Hyprland fork)
License:        BSD-3-Clause AND MIT
URL:            https://github.com/thelerp/hyprlerp
ExclusiveArch:  x86_64

# All sources are fetched ahead of time into SRPM (zero network access in %build).
Source0:        hyprlerp-%{version}.tar.gz
Source1:        hyprlerp-%{version}-hyprdeps.tar.zst

Provides:       bundled(hyprutils)
Provides:       bundled(hyprwayland-scanner)
Provides:       bundled(hyprland-protocols)
Provides:       bundled(hyprlang)
Provides:       bundled(hyprcursor)
Provides:       bundled(hyprgraphics)
Provides:       bundled(hyprwire)
Provides:       bundled(aquamarine)
Provides:       bundled(hyprtoolkit)
Provides:       bundled(hyprtoolkit-lua)

BuildRequires:  cmake >= 3.30
BuildRequires:  gcc-c++
BuildRequires:  meson
BuildRequires:  ninja-build
BuildRequires:  pkgconf-pkg-config
BuildRequires:  cairo-devel
BuildRequires:  glslang
BuildRequires:  hwdata-devel
BuildRequires:  iniparser-devel
BuildRequires:  lcms2-devel
BuildRequires:  libdisplay-info-devel
BuildRequires:  libdrm-devel
BuildRequires:  libei-devel
BuildRequires:  libeis-devel
BuildRequires:  libglvnd-devel
BuildRequires:  libinput-devel
BuildRequires:  libjpeg-turbo-devel
BuildRequires:  libliftoff-devel
BuildRequires:  libpng-devel
BuildRequires:  librsvg2-devel
BuildRequires:  libseat-devel
BuildRequires:  libspng-devel
BuildRequires:  libuuid-devel
BuildRequires:  libwebp-devel
BuildRequires:  libXcursor-devel
BuildRequires:  libxcb-devel
BuildRequires:  libxkbcommon-devel
BuildRequires:  libzip-devel
BuildRequires:  lua-devel
BuildRequires:  mesa-libEGL-devel
BuildRequires:  mesa-libgbm-devel
BuildRequires:  muParser-devel
BuildRequires:  pango-devel
BuildRequires:  pixman-devel
BuildRequires:  pugixml-devel
BuildRequires:  re2-devel
BuildRequires:  sdbus-cpp-devel
BuildRequires:  tomlplusplus-devel
BuildRequires:  wayland-devel
BuildRequires:  wayland-protocols-devel
BuildRequires:  xcb-util-devel
BuildRequires:  xcb-util-errors-devel
BuildRequires:  xcb-util-image-devel
BuildRequires:  xcb-util-wm-devel

%description
hyprlerp is the Lerp desktop's Wayland compositor, based on Hyprland with
in-tree titlebar decorations and the lerp-blur-v1 Wayland protocol.

%prep
%autosetup -n hyprlerp-%{version}
mkdir -p _deps_src
tar -xf %{SOURCE1} -C _deps_src

%build
DEPS_PREFIX="%{_builddir}/hyprlerp-%{version}/_deps_prefix"
export PKG_CONFIG_PATH="${DEPS_PREFIX}/%{_lib}/pkgconfig:${DEPS_PREFIX}/share/pkgconfig:${PKG_CONFIG_PATH:-}"
export CMAKE_PREFIX_PATH="${DEPS_PREFIX}:${CMAKE_PREFIX_PATH:-}"
export PATH="${DEPS_PREFIX}/bin:${PATH}"

for dep in hyprutils hyprwayland-scanner hyprland-protocols hyprlang hyprcursor \
           hyprgraphics hyprwire aquamarine hyprtoolkit hyprtoolkit-lua; do
    if [ -d "_deps_src/${dep}" ]; then
        cmake -S "_deps_src/${dep}" -B "_deps_build/${dep}" -G Ninja \
            -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_INSTALL_PREFIX="${DEPS_PREFIX}" \
            -DCMAKE_INSTALL_LIBDIR="%{_lib}" \
            -DBUILD_TESTING=OFF
        cmake --build "_deps_build/${dep}" %{?_smp_mflags}
        cmake --install "_deps_build/${dep}"
    fi
done

cmake -S . -B _build -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=%{_prefix} \
    -DCMAKE_INSTALL_LIBDIR=%{_libdir} \
    -DCMAKE_INSTALL_RPATH="%{_libdir}/hyprlerp" \
    -DNO_HYPRPM=ON \
    -DNO_UWSM=ON \
    -DBUILD_TESTING=OFF
cmake --build _build %{?_smp_mflags}

%install
DESTDIR=%{buildroot} cmake --install _build
install -d %{buildroot}%{_libdir}/hyprlerp
cp -a "%{_builddir}/hyprlerp-%{version}/_deps_prefix/%{_lib}"/lib*.so* %{buildroot}%{_libdir}/hyprlerp/ || true

%files
%license LICENSE LICENSES/MIT-Hugeicons.txt
%{_bindir}/Hyprland
%{_bindir}/hyprctl
%{_bindir}/hyprland
%{_libdir}/hyprlerp/
%{_datadir}/hypr/
%{_datadir}/wayland-sessions/hyprland.desktop

%changelog
* Mon Dec 14 2026 dpejoh <me@dpejoh.com> - 0.1.0-1
- Initial offline-buildable COPR spec with bundled hyprdeps provides
