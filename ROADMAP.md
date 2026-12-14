# Lerp Roadmap

This roadmap tracks Lerp's path from pre-release engineering hardening to `v0.1.0` and beyond.

## v0.1.0 — Public Alpha (Current Target)

- **Consolidated Platform Engine (`thelerp/lerp`):** Single engine repo housing the Wayland session, compositor config, `lerp-portal`, `lerp-up`, `core/` (`Lerp.*` dotted QML SDK + Polkit `SysHelper`), and `greeter/` (`Lerp.Greeter` + fallback UI).
- **Swappable Look Contract (`look.toml`):** Clean separation between the desktop engine and Look repos (`thelerp/mac` as the first Look).
- **Supply-Chain & Release Hardening:** Audited `ring` TLS and `minisign-verify` in `lerp-up`, GitHub build provenance attestations (`actions/attest-build-provenance`), 100% SHA-pinned GitHub Actions, `SOURCE_DATE_EPOCH` deterministic tarballs.
- **Native Packaging:** Offline-buildable split Fedora COPR specs (`hyprlerp`, `quicklerp`, `greetlerp`, `lerp`, `lerp-look-mac`), openSUSE Tumbleweed RPMs, Arch AUR (`lerp-bin` with automated SHA-256 checksums), and `firewalld` + `ufw` support.
- **Config Safety & Accessibility:** Versioned `SettingsStore` migrations with `config.json.bak` and downgrade guard; keyboard navigation and `Accessible.*` semantics in fallback greeter, lock screen, and greeter UIs.

## v0.2.0 — Native Brand & Polish

- **Native Lerp Look:** Original visual identity in a peer Look repo implementing `look.toml` (with zero third-party OS trademarks or icons), leaving `thelerp/mac` as an optional Look.
- **`thelerp/artwork`:** Dedicated media repository with SPDX provenance manifest for native wallpapers, icons, and branding.
- **Internationalization (`qsTr` + `.ts`):** Standard Qt Linguist translation pipeline across `Lerp.Core` and Look packages.
- **Performance Budgets in CI:** Automated VM boot/frame-time regression checks on nightly runs.

## v0.3.0+ — Upstreaming & `thelerp/lerp-os`

- **Upstream Fork Reduction:** Submit clean standalone fixes from `quicklerp` and `greetlerp` upstream to Quickshell and `greetd` to minimize long-term rebase maintenance.
- **`thelerp/lerp-os`:** Immutable Fedora `bootc`/OCI image and live ISO consuming signed COPR RPMs with Cosign signatures and build provenance attestations.
