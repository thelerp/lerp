# greeter

Pure C++23 [LerpKit](https://github.com/thelerp/lerpkit) Wayland [`greetlerp`](https://github.com/thelerp/greetlerp) / `greetd` greeter for [Lerp](https://github.com/thelerp/lerp) — zero QML, zero V4 JS, GPU-accelerated Liquid Glass.

| Path | Contents |
| --- | --- |
| `src/core/` | Headless `lerp-greeter-core` static library (`GreeterState`, `GreetdClient`, `GreeterDiscovery`, `GreeterSettings`, `GreeterController`) |
| `src/ui/` | Native C++23 LerpKit frontend (`GreeterWindow`, `GreeterMenus`, `GreeterOsk`, `main`) |
| `config/hyprland.lua` | Locked-down Hyprland config run under the `greeter` user |
| `bin/` | `lerp-greeter-session`, `lerp-greeter-run` (crash fallback runner), `lerp-greeter-sync` (appearance sync) |
| `scripts/install.sh` | System installer (`--seamless`, `--dry-run`, `--uninstall`), configures `pam_gnome_keyring` in `/etc/pam.d/greetd` |
| `tests/` | CTest headless core suite (`tst_greeter_core`) + offline hardening, sync, and staging installer tests (`tests/run.sh`) |

## Build & Install Locally

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j$(nproc)
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$HOME/.local"
```

## Preview

Preview safely in a 1280×800 desktop window with mock authentication (empty password or `demo` succeeds; any other input triggers error shake) without touching `/etc/greetd`:

```sh
lerp-greeter --preview
```

Additional preview flags: `--light`, `--dark`, `--menu <power|kb|a11y|session>`, `--osk`, `--clock 09:41`, and `--screenshot <path.png>`.

## System Install

Needs `greetd`, `Hyprland`, and `jq`:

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

`GPL-3.0-or-later`, see [`LICENSE`](../LICENSE).
