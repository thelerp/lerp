# Offline-buildable Fedora/COPR spec for the Lerp macOS-inspired Look package.
# Build order: 3 of 5 (after lerp).
Name:           lerp-look-mac
Version:        0.1.0
Release:        1%{?dist}
Summary:        macOS-inspired Look package for the Lerp Wayland desktop
License:        GPL-3.0-or-later AND OFL-1.1
URL:            https://github.com/thelerp/mac
BuildArch:      noarch

Source0:        mac-%{version}.tar.gz

Requires:       lerp-core >= %{version}
Requires:       lerp-desktop >= %{version}
Provides:       lerp-look = %{version}-%{release}

%description
Installs the macOS-inspired Look (desktop shell, settings UI, lock screen,
greeter skin, Look.Surface kit, and compositor visual overrides) for Lerp.

%prep
%autosetup -n mac-%{version}

%build
# QML + shader look package; precompiled .qsb fallbacks are shipped in-tree.

%install
install -d %{buildroot}%{_datadir}/lerp/looks/mac
install -Dm644 look.toml %{buildroot}%{_datadir}/lerp/looks/mac/look.toml
for dir in desktop settings lock greeter surface compositor; do
    if [ -d "$dir" ]; then
        cp -a "$dir" %{buildroot}%{_datadir}/lerp/looks/mac/
    fi
done

%files
%license LICENSE THIRD_PARTY_NOTICES.md
%{_datadir}/lerp/looks/mac/

%changelog
* Mon Dec 14 2026 dpejoh <me@dpejoh.com> - 0.1.0-1
- Initial offline-buildable COPR spec for lerp-look-mac (look.toml layout)
