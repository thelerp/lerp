# core

Shared backend for the Lerp desktop, used by [`mac`](https://github.com/thelerp/mac) and [`lerp`](https://github.com/thelerp/lerp).

| Path | Contents |
| --- | --- |
| `settings-core/` | C++17/Qt6 QML modules (`Lerp.Settings`, `Lerp.Files`, `Lerp.Plugins`, `Lerp.System`, `Lerp.SettingsBackend`) and `lerp-icon-cache` |
| `qml/Lerp/Core/` | Shared `Lerp.Core` QML services, plugin host and built-ins, settings schema, helper scripts, `lib/` |
| `bin/` | Core CLI helpers (`lerp-appearance`, `lerp-keybinds`, `lerp-monitor`, `lerp-plugin`, `lerp-share`, `lerp-window`, `lerp-workspace`) |

## Install

Build and install the C++ modules and `Lerp.Core` into `${XDG_DATA_HOME:-$HOME/.local/share}/lerp/qml`:

```sh
sh scripts/install-core.sh
```

Looks add that directory to `QML_IMPORT_PATH` and import `Lerp.Core` / `Lerp.Settings`.

## Test

```sh
sh tests/run.sh
```

## License

`GPL-3.0-or-later`, see [`LICENSE`](../LICENSE), [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md), and [`LICENSES/`](LICENSES/).
