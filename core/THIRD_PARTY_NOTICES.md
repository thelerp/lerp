# Third-party notices

This file records imported or derived material, bundled data, and runtime dependencies used
by `core`. Full license texts live in [`LICENSES/`](LICENSES/).

`core` (including the C++ `settings-core/` QML modules `SettingsCore`, `LerpFiles`,
`LerpPlugins`, and `LerpSystem`, schema definitions, and Lerp-authored QML services) is
licensed under the GNU General Public License v3.0 or later (`GPL-3.0-or-later`); see
[`LICENSE`](../LICENSE). Upstream MIT-licensed material included in `qml/Lerp/Core/` retains
its copyright notices below.

## Imported or derived material

| Component | Origin | License | Notes | Notice |
| --- | --- | --- | --- | --- |
| Derived QML/JS helpers & translations (`qml/Lerp/Core/`) | Derived in part from [`0-ss/MacShell`](https://github.com/0-ss/MacShell) | MIT, Copyright (c) 2026 Rickky (0-ss) and contributors | Translations (`lib/lang/{es,ru}.js`), plugin runtime helpers, gallery plugin, and adapted service/asset scripts retain the MIT notice alongside Lerp-authored services and `settings-core/` C++. | `LICENSES/MIT-MacShell.txt` |
| gemoji emoji metadata | [gemoji](https://github.com/github/gemoji) | MIT, Copyright (c) 2019 GitHub, Inc. | Data derived in `qml/Lerp/Core/lib/EmojiData.js`. | `LICENSES/MIT-gemoji.txt` |

## Runtime dependencies (not vendored)

| Dependency | License | Use |
| --- | --- | --- |
| [Quickshell](https://github.com/quickshell-mirror/quickshell) | LGPL-3.0 | QML runtime |
| Qt 6 | LGPL-3.0 / GPL-3.0 | QML and `SettingsCore` C++ modules (used under LGPL) |
| PipeWire, BlueZ, NetworkManager, UPower, systemd-logind | Various system licenses | Desktop services over standard system interfaces |

Keep these notices with redistributed copies and do not remove copyright lines.
