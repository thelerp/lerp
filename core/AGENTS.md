# AGENTS.md

**core** — presentation-agnostic backend for Lerp: C++ Qt6 QML plugins (`settings-core/`), shared `LerpCore` QML services/plugins/schema/assets (`qml/Lerp/Core/`), and core CLI helpers (`bin/`).

## Map & Verify

| Area | Path | Verify |
| --- | --- | --- |
| C++ QML modules | `settings-core/` (`SettingsCore`, `LerpFiles`, `LerpPlugins`, `LerpSystem`) | `cd settings-core && sh build.sh --test` |
| Shared QML & schema | `qml/Lerp/Core/` (`Paths.qml`, services, `settings/schema/`, `plugins/`) | `sh tests/run.sh` |
| Helper scripts & CLI | `qml/Lerp/Core/assets/`, `bin/` | `sh -n qml/Lerp/Core/assets/*.sh && bash -n bin/*` |

Full offline gate: `sh tests/run.sh < /dev/null`.

## File map — settings-core bridges

| Bridge / file | Owns | QML consumers | Test |
| --- | --- | --- | --- |
| `NetworkBridge` | NetworkManager Wi-Fi, VPN, profiles | `WifiPage`, `WifiDetailsPage`, `VpnPage`, `WiredVpnPage` | `tst_system_platform/devices/async` |
| `NmDBus` / `NmQueries` (internal) | NM D-Bus demarshal, device/AP/VPN queries | via `NetworkBridge` | same |
| `BluetoothBridge` | BlueZ metadata, trust state | `BluetoothDevicePage` | `tst_system_async/platform` |
| `SecurityBridge` | portal permissions, LUKS, Secure Boot, fingerprint | `PrivacyPage`, `PasswordPage` | `tst_system_security/async` |
| `FirewallBridge` | firewalld/ufw/nftables status and control | `FirewallPage`, `WiredVpnPage` | `tst_system_security/async` |
| `SecurityInternal` (internal) | shared interactive security D-Bus call helper | via security bridges | `tst_system_security` |
| `AudioBridge` | sound facts, balance, mono audio, default node | `SoundPage`, `AudioPage`, `AudioService` | `tst_system_platform/devices/async` |
| `SystemInfo` | hardware/OS facts, XKB layouts | `AboutPage`, `KeyboardBackend` | `tst_system_platform/async` |
| `SystemdBridge` | time, hostname, locale, services | `DateTimePage`, `GeneralPage`, `SharingPage`, `SoftwareUpdatePage` | `tst_system_platform/async` |
| `AccountsBridge` | users, passwords, avatars | `UsersPage` | `tst_system_platform/async` |
| `PowerBridge` | battery, charge thresholds, power profiles | `BatteryPage` | `tst_system_security/async` |
| `PrintersBridge` | CUPS printers, SANE scanners | `PrintersPage` | `tst_system_devices/async` |
| `A11yBridge` | zoom, speech, display, keyboard a11y | `DisplayPage`, `ShortcutPage`, `SpeechPage`, `ZoomPage` | `tst_system_devices/async` |
| `UDisks2Bridge` | disks, mounts, encryption | `StoragePage`, `StorageService` | `tst_system_devices/async` |
| `ClipboardBridge` | clipboard history, emoji picker facade | `ClipboardService` | `tst_system_security/async` |
| `EmojiData` (internal) | CLDR annotations, emoji-test parsing | via `ClipboardBridge` | `tst_system_security` |
| `RecorderBridge` | screen recording | `PrivacyService` | `tst_system_devices` |
| `UpdatesBridge` | distro/package update detection | `SoftwareUpdatePage` | `tst_system_platform` |
| `ShortcutsBridge` | shortcut persistence, Hyprland IPC | `KeyboardBackend` | `tst_system_platform/devices/async` |
| `GSettingsBridge` | allowlisted GSettings reads/writes | `AppearancePage`, `AudioPage`, `KeyboardBackend`, `WifiDetailsPage` | `tst_system_core/platform` |
| `ImeBridge` | input-method state/actions | `ImeService` | `tst_system_devices` |
| `PathInfo` | file facts, icons, recent files, tones | `DesktopFileOps`, `DesktopToolsService`, `DockFolderStore`, `ToneService`, `WallpaperPage` | `tst_pathinfo`, `tst_thumbnails` |
| `ThumbnailService` (internal) | freedesktop thumbnail cache/thumbnailers | via `PathInfo` | `tst_pathinfo` |

## Anti-Slop Rules

- **No banners or prose walls**: never write `// ── ... ──`, `/* === ... === */`, or multi-sentence headers restating signatures.
- **Comment *why*, never *what***: brief one-liners only for non-obvious invariants, Qt/Wayland quirks, or ownership rules.
- **No impossible guards**: never write `typeof root !== "undefined"`, `typeof Qt !== "undefined"`, or null checks on same-module QML singletons.
- **Reuse shared helpers**: use `Paths.{asset,assetUrl,fileUrl,fromFileUrl}` in QML, `AppHelpers.runTool()` in built-in plugins, `qml/Lerp/Core/assets/_common.sh` in shell helpers, and `settings-core/src/{FileUtils,Json}.{h,cpp}` in C++.
- **Zero dead code**: remove unused properties, signals, methods, schema keys, and shims immediately instead of keeping pass-through wrappers.
- **No doc sprawl**: do not create new `.md` files unless asked. Keep diffs tight and warning-free.

## Invariants

1. **Presentation-agnostic core**: zero shell-specific UI chrome or brand-specific presentation strings in `LerpCore` or `settings-core`.
2. **One writer for `config.json`**: `SettingsStore` owns atomic writes; never write `config.json` from shell scripts directly.
3. **Atomic file writes**: write via `QSaveFile` or temp-file + `rename` — never `remove` the target before renaming.
4. **XDG paths only**: use `Paths.*` / `XdgDirs` / `${XDG_*:-...}`; zero personal paths or secrets.
5. **Evidence only**: run `sh tests/run.sh` before reporting done. Commit only when asked.
