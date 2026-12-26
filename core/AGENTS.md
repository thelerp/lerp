# AGENTS.md

**lerp/core** — presentation-agnostic pure C++23 backend for Lerp, organized into modular Qt6 libraries and headless daemons/CLI tools under `common/`, `settings/`, `files/`, and `system/`, plus CLI helpers in `bin/`. Zero QML or Qt Quick.

## Modules & Build

Top-level CMake entry point: `CMakeLists.txt` (requires C++23, enables `-fhardened` when supported, outputs all binaries/libraries to `${CMAKE_BINARY_DIR}`). `settings-core/CMakeLists.txt` is a thin compatibility wrapper forwarding to `../CMakeLists.txt`.

| Module | Outputs | Dependencies | Tests |
| --- | --- | --- | --- |
| `common/` | `lerp_core_common` (`INTERFACE`) | Header-only (`PosixHelpers.h`) | Covered by consumers |
| `settings/` | `liblerp-settings-core.so`, `lerp-settingsd`, `lerp-sync-toolkits`, `lerp-config-ctl` | `Qt6::Core`, `Qt6::DBus` only (no `Gui`, `Network`, or `gio`) | `tst_defaults`, `tst_config_store`, `tst_typed_settings`, `tst_reactive_settings` (when `LerpKit` found) |
| `files/` | `liblerp-files-core.so`, `lerp-icon-cache` | `Qt6::Core`, `Qt6::Gui`, `ZLIB` | `tst_pathinfo`, `tst_thumbnails`, `tst_iconcache`, `tst_desktop_files` |
| `system/` | `liblerp-system-core.so`, `liblerp-system-bridges.so`, `lerp-syshelper` | `Qt6::Core`, `Qt6::DBus`, `Qt6::Gui`, `Qt6::Network`; optional `wayland-client`, `gio-2.0`, `libpulse`; heavy deps (`cups`, `sane`, `alpm`, `flatpak`, `avcodec`) loaded via `dlopen` only | `tst_system_types`, `tst_pluginscan`, `tst_system_core`, `tst_system_platform`, `tst_system_security`, `tst_system_devices`, `tst_system_async` |
| `bin/` | `lerp-appearance`, `lerp-keybinds`, `lerp-monitor`, `lerp-plugin`, `lerp-share`, `lerp-window`, `lerp-workspace` | Shell helpers | `bash -n bin/*` |

Build, test, and architecture check:

```sh
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
sh tests/arch-contract.sh build .
```

All public headers install to `${CMAKE_INSTALL_INCLUDEDIR}/lerp/core/`.

## Source Map

### `settings/`
- `schema/{defaults,schema}.json` — canonical defaults and schema; code-generated into `EmbeddedData.h`, `SchemaKeys.h`, and `TypedSettingsSections.{h,cpp}` via `cmake/Generate{SchemaKeys,TypedSettings}.cmake`.
- `src/` — `Defaults`, `Schema`, `ConfigStore`, `HyprSocketBridge`, `SettingsClient`, `Setting.hpp`, `TypedSettings`, `ReactiveSettings.hpp`.
- `daemon/` — `lerp-settingsd` (`main.cpp`, `SettingsDaemon.{h,cpp}`), `lerp-sync-toolkits` (`sync_toolkits_main.cpp`), `lerp-config-ctl` (`lerp_config_ctl.cpp`).

### `files/`
- `src/` — `AtomicFile`, `FileUtils`, `XdgDirs`, `DesktopFiles`, `Trash`, `PathInfo`, `Thumbnails`, `ThumbnailService`, `ThemeIconCache`, `IconCache`, `ClearIconBuilder` + `clear/`, `iconcache_main.cpp`.

### `system/`
- Core (`lerp_system_core`): `AsyncTask.h`, `SystemTypes.hpp`, `DBusHelpers.h`, `DlopenHelpers.h`, `HyprIpcHelpers.h`, `PortalSettings`, `PortalDialogs`, `Brightness`, `CapsLock`, `SystemInhibitor`, `HyprlandRequest`, `NetworkHelpers`, `ProcessInfo`, `GSettingsBridge`, `SystemInfo`, `AudioBridge`, `ClipboardBridge`, `EmojiData`, `UDisks2Bridge`, `ImeBridge`, `RecorderBridge`.
- Wayland protocols (`protocols/`): `ext-data-control-v1`, `wlr-data-control-unstable-v1` (generated via `wayland-scanner` when available).
- Bridges (`lerp_system_bridges`): `SystemdBridge`, `AccountsBridge`, `NetworkBridge` (`NmDBus`, `NmQueries`), `BluetoothBridge`, `SecurityBridge`, `FirewallBridge` (`SecurityInternal`), `PowerBridge`, `PrintersBridge`, `A11yBridge`, `UpdatesBridge`, `ShortcutsBridge`, `PluginScanner`.
- Privileged helper: `syshelper/` (`lerp-syshelper`, D-Bus/Polkit files installed when `SETTINGSCORE_INSTALL_SYSHELPER=ON`).

## Architecture Contract (`tests/arch-contract.sh`)

- Zero `Qt6Qml` / `Qt6Quick` linkage or `QT_QML_ELEMENT` / `QML_SINGLETON` references.
- Zero `Qt_6_PRIVATE_API` symbols in any output binary or library.
- Zero `libcups`, `libsane`, `libalpm`, `libflatpak`, `libavcodec`, or `libavutil` in `DT_NEEDED` (use `dlopen` via `DlopenHelpers.h`).
- Zero `libQt6Network`, `libQt6Gui`, or `libgio-2.0` in `liblerp-settings-core.so`, `lerp-settingsd`, `lerp-sync-toolkits`, or `lerp-config-ctl`.
- Zero `Q_PROPERTY` / `Q_INVOKABLE` in `settings/src`, `files/src`, and `system/src` (except classes declaring `Q_CLASSINFO("D-Bus Interface", ...)`), and zero `Q_OBJECT` / `Q_PROPERTY` in `GenerateTypedSettings.cmake`.
- Zero `#include` drift referencing `settings-core/`.
- No legacy `qml/` directory or QML plugin artifacts.

## Code Standards & Invariants

- **Presentation-agnostic core**: zero shell-specific UI chrome or branding strings.
- **Single writer for `config.json`**: `ConfigStore` via `lerp-settingsd` owns writes; never mutate `config.json` directly from shell scripts.
- **Atomic file writes**: use `AtomicFile` / `QSaveFile` or temp-file + `rename` — never remove the target before renaming.
- **XDG paths only**: use `XdgDirs` / `${XDG_*:-...}`; zero hardcoded personal paths or secrets.
- **Shared helpers & zero slop**: reuse `common/PosixHelpers.h`, `files/src/FileUtils.{h,cpp}`, and `system/src/{DBusHelpers,DlopenHelpers,HyprIpcHelpers}.h`; no banner comments or dead shims; comment *why*, not *what*.
- **Evidence only**: verify builds, tests, and `arch-contract.sh` before reporting done.
