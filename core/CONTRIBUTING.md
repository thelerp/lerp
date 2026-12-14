# Contributing to core

`core/` (in-tree under `thelerp/lerp`) provides the shared `Lerp.Core` QML services, the `SettingsCore` C++ plugin (`config.json` store and `ThemeIconCache`), built-in plugins, translations, and core helpers used by `thelerp/mac` and `thelerp/lerp`.

## Ground rules

1. **Keep `config.json` backwards compatible.** New keys need sensible defaults and must not break existing user configs.
2. **Single writer model.** `SettingsCore` inside the main shell owns writes; consumers like `LerpSettings` stay read-only and route changes through IPC.
3. **No shell-specific UI assumptions.** Keep `LerpCore` services decoupled from `mac` layout details so other frontends or greeters can reuse them cleanly.
4. **Use XDG paths only.** Resolve paths via `Paths` and `${XDG_*:-...}` variables.

## Style

- **QML / JS:** four spaces, no raw machine paths, keep service singletons lean.
- **C++ (`settings-core/`):** Qt 6 + CMake/Ninja, cover new logic in `settings-core/tests/`.
- **Shell (`bin/`):** POSIX `sh` where possible (`bash` where arrays or `[[ ]]` are needed), `shellcheck`-clean.
- **Commits:** `area: short summary` (for example `icons:`, `settings:`, `wallpaper:`, `i18n:`).

## Running tests

Build and run the `SettingsCore` QtTest suite:

```sh
sh settings-core/build.sh --test
```

When touching shared QML services, also run the sibling `mac` suite against your local checkout:

```sh
cd ../../mac && sh tests/run.sh
```
