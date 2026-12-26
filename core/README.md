# core

Shared pure C++23 backend for the Lerp desktop, used by `lerp-shell`, [`lerp`](https://github.com/thelerp/lerp), and native LerpKit desktop apps.

| Path | Contents |
| --- | --- |
| `settings/` | `liblerp-settings-core.so`, `lerp-settingsd`, `lerp-config-ctl`, `lerp-sync-toolkits`, and canonical `schema/{defaults,schema}.json` |
| `files/` | `liblerp-files-core.so` and `lerp-icon-cache` (MIME/icons, thumbnails, desktop entries, trash, Clear icon generator) |
| `system/` | `liblerp-system-core.so`, `liblerp-system-bridges.so`, and `lerp-syshelper` (Polkit/D-Bus hardware & desktop bridges) |
| `settings-core/` | Backwards-compatible CMake/build wrapper (`build.sh`, `CMakeLists.txt`) delegating to `core/CMakeLists.txt` |
| `bin/` | Core CLI helpers (`lerp-appearance`, `lerp-keybinds`, `lerp-monitor`, `lerp-plugin`, `lerp-share`, `lerp-window`, `lerp-workspace`) |

## Install

Build and install the C++23 libraries, headers, and daemons into `${HOME}/.local`:

```sh
sh settings-core/build.sh --prefix "$HOME/.local"
```

## Test

```sh
sh tests/run.sh
```

## License

`GPL-3.0-or-later`, see [`LICENSE`](../LICENSE), [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md), and [`LICENSES/`](LICENSES/).
