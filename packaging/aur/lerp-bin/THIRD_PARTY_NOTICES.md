# Third-party notices

This repository (`lerp`: Hyprland Lua config, session/CLI helpers, `lerp-dev`, installer,
`setup.sh`, `compositor/` scripts, and docs) is authored for Lerp and licensed under the
GNU General Public License v3.0 or later (`GPL-3.0-or-later`); see [`LICENSE`](https://github.com/thelerp/lerp/blob/main/LICENSE).

`lerp` contains in-tree `core/` notices (`core/THIRD_PARTY_NOTICES.md` and `core/LICENSES/`)
alongside sibling repositories, each with its own `THIRD_PARTY_NOTICES.md` and `LICENSES/`:

- [`core/`](https://github.com/thelerp/lerp/blob/main/core/THIRD_PARTY_NOTICES.md) (in-tree under `thelerp/lerp`) — `gemoji` emoji metadata (MIT) and derived core QML/JS helpers & translations (MIT)
- [`mac`](https://github.com/thelerp/mac) — derived Mac shell, Settings, and Lock UI components (MIT), Open Runde fonts (SIL OFL-1.1), Hugeicons outlines (MIT)
- [`hyprlerp`](https://github.com/thelerp/hyprlerp) — Hyprland fork (BSD-3-Clause); includes native title bars with Hugeicons button outlines (MIT)

## Runtime dependencies (not vendored)

| Dependency | License | Use | Obligation |
| --- | --- | --- | --- |
| [Quickshell](https://github.com/quickshell-mirror/quickshell) | LGPL-3.0 | Shell and lock runtime | Runtime dependency; GPL-3.0 compatible. |
| [Hyprland](https://github.com/hyprwm/Hyprland) | BSD-3-Clause | Compositor; `hyprlerp` fork | Retain `LICENSES/BSD-3-Hyprland.txt`; do not imply endorsement. |
| [greetd](https://git.sr.ht/~kennylevinsen/greetd) | GPL-3.0-only | Login daemon; `greetlerp` fork | Compatible with GPL-3.0-or-later (`GPL-3.0-only` on `greetlerp` binary). |
| [Scrimas/MacOS-Like](https://github.com/Scrimas/MacOS-Like) | GPL-3.0 | Bundled icon pack in `lerp-assets` (`mac` Look) | Retain upstream GPL-3.0 license and attribution in release assets. |
| [Inter](https://rsms.me/inter/) & [JetBrains Mono](https://www.jetbrains.com/lp/mono/) | SIL OFL-1.1 | Bundled UI & monospace fonts in `lerp-assets` | Retain SIL OFL-1.1 license text in release assets. |
| `ext-data-control-v1.xml` & `wlr-data-control-unstable-v1.xml` | MIT (`wayland-protocols` / `wlr-protocols`) | Clipboard protocol XML definitions used by `SettingsCore` | Retain MIT copyright notice in protocol XML files. |
| Qt 6 | LGPL-3.0 / GPL-3.0 | QML and C++ runtime | Compatible with GPL-3.0-or-later. |
| PipeWire, BlueZ, NetworkManager, UPower, PAM | Various system licenses | System services over documented interfaces | No code incorporation. |

## Rules

1. Do not introduce GPL-3.0-incompatible code (`GPL-2.0-only`, `AGPL`, or proprietary material).
2. Keep upstream notices in the repository that actually contains the derived files; `manifest.toml` installs each repo's notices into `$XDG_DATA_HOME/lerp/licenses/`.
3. Verify with `build/tools/lerp-dev license-check`.
