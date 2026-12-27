# Lerp

A native C++23 Wayland desktop built on **Hyprland** (`hyprlerp`), **LerpKit** (`lerpkit`), and **`lerp-shell`** (`shell`).

Includes a modular multi-look desktop shell (top bar, floating dock, taskbars, Control Center, Spotlight, notifications, desktop icons, and preset layouts), a standalone Settings app, an isolated `ext-session-lock-v1` lock screen (`lerp-lock`), a native `greetd` greeter (`lerp-greeter`), and compositor-side title bars, genie minimize, and Liquid Glass (`hyprlerp`).

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/desktop-mac-dark.webp">
  <source media="(prefers-color-scheme: light)" srcset="docs/assets/desktop-mac-light.webp">
  <img alt="Lerp desktop (default layout)" src="docs/assets/desktop-mac-dark.webp">
</picture>

<p align="center">
  <sub>Default desktop layout: <a href="docs/assets/desktop-mac-dark.webp">Dark</a> · <a href="docs/assets/desktop-mac-light.webp">Light</a></sub>
</p>

## Install

Prebuilt multi-distro **`nightly`** release for `x86_64` Linux (Ubuntu 24.04/26.04, Debian 13, Fedora, Arch Linux, openSUSE Tumbleweed). Stable `v0.1.0` is upcoming once pre-release stabilization completes:

```sh
curl -fsSL https://github.com/thelerp/lerp/releases/download/nightly/install.sh | sh
```

Dry run or optional greeter (`--greeter`, reboot to activate):

```sh
curl -fsSL https://github.com/thelerp/lerp/releases/download/nightly/install.sh | sh -s -- --dry-run
curl -fsSL https://github.com/thelerp/lerp/releases/download/nightly/install.sh | sh -s -- --greeter
```

Build from source on Arch Linux:

```sh
bash <(curl -fsSL https://raw.githubusercontent.com/thelerp/lerp/main/setup.sh)
```

For manual non-root setup, rollback/uninstall (`lerp-up rollback` / `lerp-up uninstall`), or NixOS, see [`docs/install.md`](docs/install.md).

## Repositories

Lerp is organized as a modular C++23 desktop stack under [github.com/thelerp](https://github.com/thelerp):

| Repo | Role |
| --- | --- |
| [**`lerp`**](https://github.com/thelerp/lerp) | Desktop platform: Hyprland Lua config, `core/` (`liblerp-settings-core`, `liblerp-system-core`, `liblerp-files-core`, `lerp-settingsd`, `lerp-syshelper`), `greeter/` (`lerp-greeter`, `lerp-lock`), `lerp-portal`, `lerp-dev`, `lerp-up`, packaging, docs |
| [**`hyprlerp`**](https://github.com/thelerp/hyprlerp) | Hyprland fork with native floating window management, in-tree title bars, genie minimize, `lerp-blur-v1`, and Liquid Glass |
| [**`lerpkit`**](https://github.com/thelerp/lerpkit) | Pure C++23 GPU-rendered UI toolkit (no QML), Landlock TSYNC sandboxing, standby worker pool (`lerpkit-pool`), and declarative `ui::` builders |
| [**`shell`**](https://github.com/thelerp/shell) | Modular C++23 desktop shell (`lerp-shell`, `lerp-shell-ctl`), built-in bar/dock/taskbar modules, native C++23 plugin SDK, and JSON presets (`lerp-default`, `windows`, `gnome`, `ubuntu`, `tiling`) |
| [**`settings`**](https://github.com/thelerp/settings) | Native C++23 Settings application backed by `lerp-settingsd` and `lerp-shell` layout IPC |
| [**`files`**](https://github.com/thelerp/files) | Native file manager and file chooser built on LerpKit |
| [**`greetlerp`**](https://github.com/thelerp/greetlerp) | `greetd` + `agreety` login daemon fork with opt-in seamless Wayland VT handover |

Additional experimental LerpKit apps live in [`capture`](https://github.com/thelerp/capture), [`photos`](https://github.com/thelerp/photos), [`calculator`](https://github.com/thelerp/calculator), [`editor`](https://github.com/thelerp/editor), and [`archive`](https://github.com/thelerp/archive).

> **Legacy QML repositories:** [`mac`](https://github.com/thelerp/mac) and [`quicklerp`](https://github.com/thelerp/quicklerp) were the earlier Quickshell/QML prototypes and are being retired in favor of `lerpkit` + `shell` + `settings`.

## Highlights

- Liquid Glass refraction, per-app title-bar tinting, and genie minimize in `hyprlerp` (`lerp-profile lite` falls back to flat frost)
- Pure C++23 modular `lerp-shell` with data-driven JSON presets (`lerp-shell-ctl preset apply ...`) and a native C++23 plugin SDK
- Standalone `lerp-settings` backed by `lerp-settingsd` (typed schema, atomic writes, per-monitor overrides) and `lerp-config`
- Isolated `lerp-lock` process over `ext-session-lock-v1` and a native `lerp-greeter` with automatic keyring unlock
- Wallpaper-aware theming (`lerp-theme`) for GTK 3/4, terminals, and Qt, default `mimeapps.list` and `xdg-terminals.list` under `XDG_DATA_HOME`
- Atomic updates and rollback via `lerp-up` / `lerp-update` and `lerp-restore`; local overrides stay in `~/.config/hypr/conf.d/99-local.lua`

## Quick commands

```sh
lerp reload                # guarded zero-flicker reload (avoid bare `hyprctl reload`)
lerp-shell-ctl preset list # list and switch modular desktop layout presets
lerp profile lite | full   # switch between Frost and Liquid Glass
lerp capture ocr|color|qr  # screen OCR, color picker, or QR scanner
lerp-shell-ctl plugins list # manage native C++23 and built-in shell plugins
lerp restore --latest      # restore previous config backup
lerp-up uninstall --dry-run # preview bundled uninstall (or ./uninstall.sh --dry-run for checkouts)
```

## Docs & tests

- Docs index: [`docs/README.md`](docs/README.md) ([install](docs/install.md), [architecture](docs/architecture.md), [keybinds](docs/keybinds.md), [session](docs/session.md), [release](docs/release.md))
- Offline tests in `lerp`: `sh tests/run.sh`

## License

`GPL-3.0-or-later`, see [`LICENSE`](LICENSE) and [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md). `lerpkit`, `files`, and `editor` are MIT-licensed; `hyprlerp` stays under Hyprland's `BSD-3-Clause` license; `greetlerp` stays under `greetd`'s `GPL-3.0-only` license; sibling repos carry their own notices.
