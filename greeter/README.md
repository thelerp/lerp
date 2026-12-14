# greeter

Wayland [`greetlerp`](https://github.com/thelerp/greetlerp) / `greetd` greeter backend for [Lerp](https://github.com/thelerp). Pairs with a visual frontend like [`mac/config/quickshell/LerpGreeter`](https://github.com/thelerp/mac), or falls back to a minimal built-in UI.

| Path | Contents |
| --- | --- |
| `qml/LerpGreeterBackend/` | `LerpGreeterBackend` QML module (`GreeterBackend.qml`, `GreeterState.js`, `SessionDiscovery.js`, `UserDiscovery.js`, `GreeterSettings.js`, `discover.sh`) |
| `qml/fallback/` | Minimal fallback UI when no theme is installed |
| `config/hyprland.lua` | Locked-down Hyprland config run under the `greeter` user |
| `bin/` | `lerp-greeter-session`, `lerp-greeter-run` (crash fallback runner), `lerp-greeter-sync` (appearance sync) |
| `scripts/install.sh` | System installer (`--theme DIR`, `--seamless`, `--dry-run`, `--uninstall`), also configures `pam_gnome_keyring` in `/etc/pam.d/greetd` |
| `tests/` | Offline backend, lint, sync, and staging installer tests (`tests/run.sh`) |

## Preview

Preview without touching `/etc/greetd`:

```sh
QML_IMPORT_PATH=$PWD/qml:$PWD/../mac/config/quickshell LERP_GREETER_DEBUG=1 LERP_GREETER_PREVIEW=1 \
  qs -p ../mac/config/quickshell/LerpGreeter
```

## Install

Needs `greetd`, `quickshell` (`>= 0.3.2`), `hyprland`, and `jq`. Picks up `../mac/config/quickshell/LerpGreeter` automatically (or pass `--theme DIR`):

```sh
./scripts/install.sh --dry-run
./scripts/install.sh
```

Pass `--seamless` (or `--seamless <user>`) for single-user LUKS auto-login. Mirror your wallpaper, avatar, dark mode, and monitor/keyboard settings with `lerp-greeter-sync --system`.

## Test

```sh
sh tests/run.sh
```

## License

`GPL-3.0-or-later`, see [`LICENSE`](LICENSE).
