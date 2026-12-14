# Offline-buildable Fedora/COPR spec for greetlerp (Lerp's greetd fork).
# Build order: 1 of 5 (parallel with hyprlerp & quicklerp).
Name:           greetlerp
Version:        0.1.0
Release:        1%{?dist}
Summary:        Minimal Wayland login manager daemon for Lerp (greetd fork)
License:        GPL-3.0-only
URL:            https://github.com/thelerp/greetlerp
ExclusiveArch:  x86_64

Source0:        greetlerp-%{version}.tar.gz
Source1:        greetlerp-%{version}-vendor.tar.zst

BuildRequires:  cargo
BuildRequires:  rust
BuildRequires:  pam-devel
BuildRequires:  systemd-rpm-macros
Provides:       greetd = %{version}-%{release}
Conflicts:      greetd
Requires(post): systemd
Requires(preun): systemd
Requires(postun): systemd

%description
greetlerp is the Lerp desktop's login manager daemon, forked from greetd with
Wayland-only opt-in seamless compositor handover (GREETD_SEAMLESS_READY_FD).

%package selinux
Summary:        SELinux policy integration for greetlerp
BuildArch:      noarch
Requires:       %{name} = %{version}-%{release}
Requires(post): policycoreutils
Requires(postun): policycoreutils

%description selinux
SELinux file contexts and transition metadata allowing greetlerp to launch
Wayland greeter sessions cleanly on Fedora with SELinux enforcing.

%prep
%autosetup -n greetlerp-%{version}
tar -xf %{SOURCE1}
mkdir -p .cargo
cat > .cargo/config.toml <<'EOF'
[source.crates-io]
replace-with = "vendored-sources"

[source.vendored-sources]
directory = "vendor"
EOF

%build
cargo build --release --offline --locked --bin greetd

%check
cargo test --workspace --offline --locked

%install
install -Dm755 target/release/greetd %{buildroot}%{_bindir}/greetd
install -Dm644 greetd.service %{buildroot}%{_unitdir}/greetlerp.service
install -Dm644 config.toml %{buildroot}%{_sysconfdir}/greetd/config.toml

install -d %{buildroot}%{_datadir}/selinux/packages/%{name}
cat > %{buildroot}%{_datadir}/selinux/packages/%{name}/greetlerp.fc <<'EOF'
/usr/bin/greetd -- system_u:object_r:xdm_exec_t:s0
/usr/libexec/lerp/lerp-greeter-session -- system_u:object_r:xdm_exec_t:s0
EOF

%post
%systemd_post greetlerp.service

%preun
%systemd_preun greetlerp.service

%postun
%systemd_postun_with_restart greetlerp.service

%post selinux
if [ -x /usr/sbin/restorecon ]; then
    /usr/sbin/restorecon -F %{_bindir}/greetd 2>/dev/null || :
fi

%files
%license LICENSE
%{_bindir}/greetd
%{_unitdir}/greetlerp.service
%config(noreplace) %{_sysconfdir}/greetd/config.toml

%files selinux
%license LICENSE
%{_datadir}/selinux/packages/%{name}/greetlerp.fc

%changelog
* Mon Dec 14 2026 dpejoh <me@dpejoh.com> - 0.1.0-1
- Initial offline-buildable COPR spec with cargo vendor, GPL-3.0-only, systemd macros, and selinux subpackage
