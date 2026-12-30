# Fedora COPR Split Specs

These specs are offline-buildable (zero network access inside `%build`) and follow Fedora Packaging Guidelines (`%{_libdir}`, `%{_libexecdir}`, `%{_unitdir}`, `%systemd_*`, `%license`, `Provides: bundled(...)`, and accurate per-package SPDX licenses).

## Build Order

1. **Upstream forks (parallel):**
   - `hyprlerp.spec` (`BSD-3-Clause AND MIT`, bundles pinned `hyprdeps` from `hyprlerp/flake.lock` with `Provides: bundled(...)`)
   - `greetlerp.spec` (`GPL-3.0-only`, uses `cargo vendor` tarball + `greetlerp-selinux` subpackage)
2. **Desktop engine:**
   - `lerp.spec` (`GPL-3.0-or-later AND MIT`, builds `lerp-core` and `lerp-desktop` from `thelerp/lerp`)

## Validating Specs Locally

```sh
rpmlint packaging/copr/*.spec
```

> Note: `packaging/fedora/lerp.spec.in` is the unified multi-distro SRPM template shared across Fedora and openSUSE Tumbleweed (`verify-native.sh`) and builds the complete C++23 stack (`hyprlerp`, `greetlerp`, `lerp-core`, `lerpkit`, `lerp-shell`, `lerp`).
