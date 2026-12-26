# SettingsCore (`settings-core`)

Pure headless C++23 native libraries, daemons, and CLI tools for the Lerp desktop backend (zero QML/QtQuick dependencies):

- `liblerp-settings-core.so` (plus static `settings_core`): schema/defaults loading, `ConfigStore`, `SettingsClient`, `TypedSettings`, and `HyprSocketBridge`.
- `lerp-settingsd`: dedicated headless single-writer settings daemon owning `$XDG_CONFIG_HOME/lerp/config.json` and per-monitor overlays.
- `lerp-config-ctl`: CLI client for reading and mutating desktop configuration via `lerp-settingsd`.
- `lerp-sync-toolkits`: crash-isolated async one-way GTK / GSettings (`dlopen`) / Fontconfig / Qt6ct projection helper.
- `liblerp-files-core.so`: native MIME/icon/freedesktop thumbnail lookup (`PathInfo`), 768 px photo thumbnail cache (`Thumbnails`), watched desktop directory and file actions (`DesktopFiles`), user-dirs/username lookup (`XdgDirs`), freedesktop Trash (`Trash`), atomic file writes (`AtomicFile`), and themed icon PNG cache (`IconCache`).
- `lerp-icon-cache`: out-of-process themed icon PNG cache builder (installed to `${CMAKE_INSTALL_BINDIR}`).
- `liblerp-system-core.so`: freedesktop color-scheme portal listener (`PortalSettings`), portal dialogs (`PortalDialogs`), sysfs backlight watcher (`Brightness`), Caps Lock watcher (`CapsLock`), logind idle/sleep inhibitor (`SystemInhibitor`), Hyprland IPC socket helper (`HyprlandRequest`), audio/clipboard/UDisks2/IME/recorder/GSettings/system info bridges.
- `liblerp-system-bridges.so`: desktop backend bridges for systemd, accounts, network, Bluetooth, security, firewall, power, printers, accessibility, updates, shortcuts, and asynchronous plugin manifest scanning (`PluginScanner`).
- `lerp-syshelper`: privileged D-Bus helper (optional install via `-DSETTINGSCORE_INSTALL_SYSHELPER=ON`).

Third-party notices live in [`THIRD_PARTY_NOTICES.md`](../THIRD_PARTY_NOTICES.md).

Build requirements: CMake 3.21+, Ninja, C++23 compiler, Qt 6.4+ Core/Gui/Network/DBus, zlib (plus QtTest when tests are enabled). Optional pkg-config dependencies enable Wayland data-control, GIO, PulseAudio, CUPS, SANE, libalpm, Flatpak, and libavcodec features.

## Schema

Canonical defaults and validation rules live in `schema/defaults.json` and `schema/schema.json` and are embedded at build time via `EmbeddedData.h.in` (override with `-DSETTINGSCORE_SCHEMA_DIR=DIR`). `cmake/GenerateSchemaKeys.cmake` and `cmake/GenerateTypedSettings.cmake` generate `SchemaKeys.h` and `TypedSettingsSections.{h,cpp}` during configure.

## Build & Install

```sh
cmake -S . -B build -G Ninja
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$HOME/.local"
```

Public headers are installed to `<prefix>/include/lerp/core`, shared libraries to `<prefix>/lib`, and daemons/CLI tools to `<prefix>/bin`.

## Runtime rules

- Construction loads `config.json` synchronously. A missing file yields defaults and is not created; malformed JSON keeps defaults, records a `config.parse` diagnostic, pauses saves, and retries up to five times (plus on watcher events).
- Every section merges with `defaults.json`, validates/clamps against `schema.json`, and preserves unknown keys in a quarantine map.
- Writes debounce 450 ms, serialize with 2-space indentation, and commit atomically with `QSaveFile`. External edits merge with pending local changes; self-writes are ignored by byte comparison.
- `Brightness` watches `/sys/class/backlight` and the active device attributes via `QFileSystemWatcher` (50 ms coalesce) and also supports synchronous `refresh()`. `LERP_BACKLIGHT_ROOT` overrides the sysfs root for tests.
- Per-monitor overlays read and write `$XDG_CONFIG_HOME/lerp/monitors/<screen>/config.json`, forwarding global-only keys to the global store.

## Tests

`ctest --test-dir build --output-on-failure` runs the headless QtTest suites (`tst_defaults`, `tst_pathinfo`, `tst_thumbnails`, `tst_iconcache`, `tst_pluginscan`, `tst_desktop_files`, `tst_system_core`, `tst_system_platform`, `tst_system_security`, `tst_system_devices`, `tst_system_async`, `tst_config_store`, `tst_typed_settings`) plus `tst_arch_contract` using temporary `XDG_CONFIG_HOME` / `XDG_DATA_HOME` directories without touching live user state.
