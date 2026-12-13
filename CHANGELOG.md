# Changelog

All notable changes to Lerp are documented here.

## [Unreleased]

## [0.1.0] - 2026-12-14

First public preview release of Lerp (`x86_64` Linux).

### Added

- **Seven-repository architecture**:
  - `lerp`: Hyprland Lua configuration, themes, unified `lerp` CLI, XDG portal helpers, `lerp-up` installer, multi-distro packaging specs, and test suites.
  - `core`: Shared `LerpCore` QML services and C++ `SettingsCore` / `LerpFiles` / `LerpPlugins` / `LerpSystem` / `LerpSettingsBackend` modules, plus plugin host and built-ins.
  - `mac`: macOS-inspired desktop shell (`Mac`), standalone `LerpSettings` app, isolated `LerpLock` lock screen, and `LerpGreeter` UI.
  - `greeter`: `greetd` Wayland greeter backend (`LerpGreeterBackend`), PAM keyring integration, and multi-DE session discovery.
  - `hyprlerp`: Hyprland fork (`v0.57.2.1`, `45d974f61`) with native floating window management, title bars, genie minimize, shared stacking, and compositor-side Liquid Glass.
  - `quicklerp`: Quickshell fork (`766c133f4`) with shared RHI rendering, memory trimming, and PAM/Wayland hardening.
  - `greetlerp`: Bundled `greetd` + `agreety` login daemon fork (`c75f8784f`) with opt-in seamless 2-VT Wayland handover for Lerp and GDM/SDDM-aligned VT recovery.
- **Universal multi-distro installer (`lerp-up`) & release channels**:
  - Static `x86_64-linux-musl` `lerp-up` installer with SHA-256 verification, atomic layout under `/opt/lerp`, `stable` and `nightly` channel switching, rollback (`lerp-up rollback`), and clean uninstall (`lerp-up uninstall`).
  - Automated CI verification across Ubuntu 24.04, Ubuntu 26.04, Debian 13, Fedora, Arch Linux, and openSUSE Tumbleweed, plus a local QEMU/KVM session & coexistence test harness (`tests/vm/`).
- **Desktop & session features**:
  - Unified `lerp` CLI (`config`, `shell`, `theme`, `wallpaper`, `screenshot`, `record`, `settings`, `reload`, `doctor`, `plugin`, `profile`, `restore`) with shell completions.
  - Wallpaper-aware theming (`lerp-theme`), Light/Dark wallpaper pairs, screen capture/OCR/color/QR tools, `Super + .` emoji picker, and `lerp-profile lite | full` Liquid Glass fallback.
  - Cross-DE coexistence hardening: Hyprland-scoped portal units (`lerp-session.target`), Plasma-style `systemd --user` environment snapshot/restore on session exit, Debian/Ubuntu PAM session & keyring stack (`pam_loginuid`, `pam_kwallet5`, `pam_gnome_keyring`), and GDM-style `Xorg vt$XDG_VTNR -keeptty` binding for sibling X11 desktops.

### Known Limitations

- Prebuilt releases currently target `x86_64` Linux only.
- When enabling the bundled greeter (`--greeter`), reboot cleanly to switch display managers rather than live-switching from an active graphical session.
- Third-party native repositories (AUR, COPR, OBS, Ubuntu PPA) are packaged under `packaging/` for local builds and will be published separately after `v0.1.0`.
