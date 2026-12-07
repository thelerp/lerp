# Lerp

A Wayland desktop built on **Hyprland** (`hyprlerp`) and **Quickshell** (`quicklerp`).

Includes a menu bar, dock, Control Center, Spotlight, notifications, desktop icons, a standalone Settings app, an isolated lock screen (`LerpLock`), a `greetd` greeter, compositor-side title bars and genie minimize (`hyprdecor`), and Liquid Glass (`hyprlerp`).

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/desktop-mac-dark.webp">
  <source media="(prefers-color-scheme: light)" srcset="docs/assets/desktop-mac-light.webp">
  <img alt="Lerp desktop (mac shell variant)" src="docs/assets/desktop-mac-dark.webp">
</picture>

<p align="center">
  <sub><a href="https://github.com/thelerp/mac"><code>mac</code></a> shell: <a href="docs/assets/desktop-mac-dark.webp">Dark</a> · <a href="docs/assets/desktop-mac-light.webp">Light</a></sub>
</p>

## Install

Prebuilt multi-distro release (Ubuntu 24.04/26.04, Debian 13, Fedora, Arch Linux, openSUSE Tumbleweed):

```sh
curl -fsSL https://github.com/thelerp/lerp/releases/download/nightly/install.sh | LERP_TAG=nightly sh
```

Dry run or extra flags after `--`:

```sh
curl -fsSL https://github.com/thelerp/lerp/releases/download/nightly/install.sh | LERP_TAG=nightly sh -s -- --dry-run
```

> Rolling `nightly` prerelease; once a tagged `v*` release is published, `https://github.com/thelerp/lerp/releases/latest/download/install.sh` works directly.

Build from source on Arch Linux:

```sh
bash <(curl -fsSL https://raw.githubusercontent.com/thelerp/lerp/main/setup.sh)
```

For manual non-root setup or local clones, see [`docs/install.md`](docs/install.md).

## Repositories

Lerp is split across seven repos under [github.com/thelerp](https://github.com/thelerp):

| Repo | Role |
| --- | --- |
| [**`lerp`**](https://github.com/thelerp/lerp) | Hyprland Lua config, themes, session & CLI helpers, installer, docs |
| [**`core`**](https://github.com/thelerp/core) | Shared `LerpCore` QML services, C++ `SettingsCore` modules, plugin runtime |
| [**`mac`**](https://github.com/thelerp/mac) | Desktop shell, Settings app, `LerpLock`, `LerpGreeter` |
| [**`greeter`**](https://github.com/thelerp/greeter) | `greetd` Wayland greeter backend and PAM keyring setup |
| [**`hyprdecor`**](https://github.com/thelerp/hyprdecor) | C++ Hyprland plugin for title bars, tinting, and genie minimize |
| [**`hyprlerp`**](https://github.com/thelerp/hyprlerp) | Hyprland fork with native floating window management and Liquid Glass |
| [**`quicklerp`**](https://github.com/thelerp/quicklerp) | Quickshell fork with shared RHI rendering, memory trimming, and runtime fixes |

`core` is shared across swappable shell frontends (`mac` ships today; `shell` is planned).

## Highlights

- Liquid Glass refraction in `hyprlerp` and per-app title-bar tinting + genie minimize in `hyprdecor` (`lerp-profile lite` falls back to flat frost)
- Standalone Settings app backed by C++ `SettingsCore` (typed schema, atomic writes) and `lerp-config`
- Isolated lock screen (`LerpLock`) running as its own process, plus a native `greetd` greeter with automatic `gnome-keyring` unlock
- Wallpaper-aware theming (`lerp-theme`) for GTK 3/4, terminals, and Qt, default `mimeapps.list` and `xdg-terminals.list` under `XDG_DATA_HOME`, and 10 built-in plugins
- Guarded updates and rollback via `lerp-update` and `lerp-restore`; local overrides stay in `~/.config/hypr/conf.d/99-local.lua`

## Quick commands

```sh
lerp reload                # guarded zero-flicker reload (avoid bare `hyprctl reload`)
lerp profile lite | full   # switch between Frost and Liquid Glass
lerp capture ocr|color|qr  # screen OCR, color picker, or QR scanner
lerp plugin list           # manage built-in and user plugins
lerp restore --latest      # restore previous config backup
./uninstall.sh --dry-run   # preview uninstall
```

## Docs & tests

- Docs index: [`docs/README.md`](docs/README.md) ([install](docs/install.md), [architecture](docs/architecture.md), [keybinds](docs/keybinds.md), [session](docs/session.md), [release](docs/release.md))
- Offline tests in any repo: `sh tests/run.sh` (`bash tests/run.sh` in `hyprdecor`)

## License

`GPL-3.0-or-later`, see [`LICENSE`](LICENSE) and [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md). `hyprlerp` stays under Hyprland's `BSD-3-Clause` license and `quicklerp` under Quickshell's `LGPL-3.0-only` license; sibling repos carry their own notices.
