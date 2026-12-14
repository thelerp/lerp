# AGENTS.md

**greeter** — presentation-agnostic `greetd` Wayland greeter backend (`qml/LerpGreeterBackend/`, minimal `qml/fallback/`, `config/hyprland.lua`, `bin/lerp-greeter-*`, and `scripts/install.sh`). Visual frontends live in shell repos (e.g. `../mac/config/quickshell/LerpGreeter`).

## Map & Verify

| Area | Path | Verify |
| --- | --- | --- |
| Backend logic | `qml/LerpGreeterBackend/*.js` | `sh tests/core.test.sh` |
| Backend QML & isolation | `qml/LerpGreeterBackend/GreeterBackend.qml`, `qml/fallback/` | `sh tests/hardening.test.sh` |
| Compositor, sync, install | `config/hyprland.lua`, `bin/*`, `scripts/install.sh` | `sh tests/install.test.sh` |

Full offline gate: `sh tests/run.sh < /dev/null`.

## Invariants

1. **Presentation-agnostic backend**: zero shell-specific themes, fonts, or shaders in `greeter`.
2. **Zero `$HOME` dependency at runtime**: read only `/usr/share/lerp-greeter`, `/etc/lerp-greeter`, `/var/cache/lerp-greeter`, `/var/lib/lerp-greeter`, and system session directories.
3. **Strict debug gating**: preview and mock flags are ignored unless `LERP_GREETER_DEBUG=1`; `bin/lerp-greeter-session` unsets all debug env vars.
4. **Safe system install**: `scripts/install.sh` backs up `/etc/greetd/config.toml` before writing and never silently disables another DM.
5. **Evidence only**: run `sh tests/run.sh < /dev/null` before reporting done. Commit only when asked.
