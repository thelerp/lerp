# Contributing to greeter

`thelerp/greeter` provides the `greetd` backend (`LerpGreeterBackend`), session launcher scripts, Hyprland greeter config, fallback shell, and installer for Lerp's login screen. Visual UI changes for the Mac theme live in `thelerp/mac` (`config/quickshell/LerpGreeter/`).

## Ground rules

1. **Minimal privilege.** The greeter runs as an unprivileged distro user (`greeter`, `_greetd`, or `greetd`). Never widen permissions on `/var/lib/lerp-greeter` or leak user secrets.
2. **Distro-agnostic defaults.** Support both `/opt/lerp/current/bin` runtime bundles and system-installed `Hyprland`/`qs`, and auto-detect distro `greetd` users.
3. **Never silently disable another display manager.** Warn when `gdm`/`sddm`/`lightdm` is already enabled.
4. **Keep fallback shell working.** Changes to `LerpGreeterBackend` must keep `qml/fallback/shell.qml` functional without `thelerp/mac`.

## Style

- **QML / JS:** four spaces.
- **Shell:** POSIX `sh` for runtime launchers (`bin/*`); `bash` for `scripts/install.sh`.
- **Lua (`config/hyprland.lua`):** four spaces, valid `luac -p`.
- **Commits:** `area: short summary` (for example `greeter:`, `install:`, `a11y:`, `sessions:`).

## Running tests

```sh
sh tests/run.sh
```
