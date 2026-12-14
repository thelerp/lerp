# Fedora COPR Split Specs

These five specs are offline-buildable (zero network access inside `%build`) and follow Fedora Packaging Guidelines (`%{_libdir}`, `%{_libexecdir}`, `%{_unitdir}`, `%systemd_*`, `%license`, `Provides: bundled(...)`, and accurate per-package SPDX licenses).

## Build Order

1. **Upstream forks (parallel):**
   - `hyprlerp.spec` (`BSD-3-Clause AND MIT`, bundles pinned `hyprdeps` from `hyprlerp/flake.lock` with `Provides: bundled(...)`)
   - `quicklerp.spec` (`LGPL-3.0-only`)
   - `greetlerp.spec` (`GPL-3.0-only`, uses `cargo vendor` tarball + `greetlerp-selinux` subpackage)
2. **Desktop engine:**
   - `lerp.spec` (`GPL-3.0-or-later AND MIT`, builds `lerp-core`, `lerp-greeter`, `lerp-desktop` from the consolidated `thelerp/lerp` tarball)
3. **Look packages:**
   - `lerp-look-mac.spec` (`GPL-3.0-or-later AND OFL-1.1`, `noarch`, provides `lerp-look`)

## Validating Specs Locally

```sh
rpmlint packaging/copr/*.spec
```

> Note: `packaging/fedora/lerp.spec.in` remains intact as the multi-distro single-SRPM template shared with openSUSE Tumbleweed (`verify-native.sh`).
