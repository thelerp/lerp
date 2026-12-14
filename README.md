# Lerp

A Wayland desktop built on **Hyprland** (`hyprlerp`) and **Quickshell** (`quicklerp`).

Includes a menu bar, dock, Control Center, Spotlight, notifications, desktop icons, a standalone Settings app, an isolated lock screen (`LerpLock`), a `greetd` greeter, and compositor-side title bars, genie minimize, and Liquid Glass (`hyprlerp`).

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/desktop-mac-dark.webp">
  <source media="(prefers-color-scheme: light)" srcset="docs/assets/desktop-mac-light.webp">
  <img alt="Lerp desktop (mac shell variant)" src="docs/assets/desktop-mac-dark.webp">
</picture>

<p align="center">
  <sub><a href="https://github.com/thelerp/mac"><code>mac</code></a> shell: <a href="docs/assets/desktop-mac-dark.webp">Dark</a> · <a href="docs/assets/desktop-mac-light.webp">Light</a></sub>
</p>

## Install

Prebuilt multi-distro **`nightly`** release for `x86_64` Linux (Ubuntu 24.04/26.04, Debian 13, Fedora, Arch Linux, openSUSE Tumbleweed). Stable `v0.1.0` is upcoming once pre-release hardening completes:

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

Lerp follows a **One Desktop Engine + Swappable Look Repos + Isolated Upstream Forks** topology under [github.com/thelerp](https://github.com/thelerp):

| Repo | Role |
| --- | --- |
| [**`lerp`**](https://github.com/thelerp/lerp) | Desktop engine: Hyprland Lua config, `core/` (`Lerp.*` QML SDK, `SettingsCore`, `SysHelper`), `greeter/` (`Lerp.Greeter` backend & installer), `lerp-portal`, `lerp-up`, packaging, docs |
| [**`mac`**](https://github.com/thelerp/mac) | Swappable macOS-inspired Look (`look.toml`: `desktop/`, `settings/`, `lock/`, `greeter/`, `surface/` → `Look.Surface`, `compositor/`) |
| [**`hyprlerp`**](https://github.com/thelerp/hyprlerp) | Hyprland fork with native floating window management, in-tree title bars, genie minimize, `lerp-blur-v1`, and Liquid Glass |
| [**`quicklerp`**](https://github.com/thelerp/quicklerp) | Quickshell fork with shared RHI rendering, memory trimming, and runtime fixes |
| [**`greetlerp`**](https://github.com/thelerp/greetlerp) | `greetd` + `agreety` login daemon fork with opt-in seamless Wayland VT handover |

Any future Look (e.g., Lerp's native look or a Windows-style look) ships as its own peer repo implementing `look.toml` against `thelerp/lerp` without duplicating engine code.

## Highlights

- Liquid Glass refraction, per-app title-bar tinting, and genie minimize in `hyprlerp` (`lerp-profile lite` falls back to flat frost)
- Standalone Settings app backed by C++ `SettingsCore` (typed schema, atomic writes) and `lerp-config`
- Isolated lock screen (`LerpLock`) running as its own process, plus a native `greetd` greeter with automatic keyring unlock
- Wallpaper-aware theming (`lerp-theme`) for GTK 3/4, terminals, and Qt, default `mimeapps.list` and `xdg-terminals.list` under `XDG_DATA_HOME`, and 10 built-in plugins
- Guarded updates and rollback via `lerp-up` / `lerp-update` and `lerp-restore`; local overrides stay in `~/.config/hypr/conf.d/99-local.lua`

## Quick commands

```sh
lerp reload                # guarded zero-flicker reload (avoid bare `hyprctl reload`)
lerp profile lite | full   # switch between Frost and Liquid Glass
lerp capture ocr|color|qr  # screen OCR, color picker, or QR scanner
lerp plugin list           # manage built-in and user plugins
lerp restore --latest      # restore previous config backup
lerp-up uninstall --dry-run # preview bundled uninstall (or ./uninstall.sh --dry-run for checkouts)
```

## Docs & tests

- Docs index: [`docs/README.md`](docs/README.md) ([install](docs/install.md), [architecture](docs/architecture.md), [keybinds](docs/keybinds.md), [session](docs/session.md), [release](docs/release.md))
- Offline tests in any repo: `sh tests/run.sh`

## License

`GPL-3.0-or-later`, see [`LICENSE`](LICENSE) and [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md). `hyprlerp` stays under Hyprland's `BSD-3-Clause` license, `quicklerp` under Quickshell's `LGPL-3.0-only` license, and `greetlerp` under `greetd`'s `GPL-3.0-only` license; sibling repos carry their own notices.
