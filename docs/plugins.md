# Lerp Plugin SDK

Plugins run in-process inside `quicklerp` (`SharedRhiRenderLoop`, single shared `QRhi` on the GUI thread). Check every plugin with `lerp plugin validate`, `lerp-dev plugin-lint --strict --json`, and `lerp plugin look --json` before shipping.

## Quick Start

```sh
# Scaffold a starter plugin
lerp plugin create org.example.weather --kind bar-widget

# Validate manifest and entry points
lerp plugin validate ~/.config/lerp/plugins/org.example.weather

# Run static safety and performance lint
lerp-dev plugin-lint --strict --json ~/.config/lerp/plugins/org.example.weather

# Render headlessly and inspect layout + QML warnings
lerp plugin look --json ~/.config/lerp/plugins/org.example.weather --set label="London 18°"

# Place a bar widget (left, centerBegin, center, centerEnd, rightBegin/tray, right)
lerp plugin place org.example.weather tray 0

# Hot-reload one plugin in a running shell
lerp plugin reload org.example.weather
```

## Directory Layout

User plugins live in `~/.config/lerp/plugins/<plugin-id>/`:

```text
org.example.weather/
  manifest.json
  BarWidget.qml        # or Panel.qml, Service.qml, etc.
  translations/
    en.json            # optional localization catalog
```

Symlinks are not allowed inside a plugin directory, and every entry path must stay inside the plugin root.

## `manifest.json`

Schema: [`manifest.schema.json`](./manifest.schema.json).

```json
{
  "schemaVersion": 1,
  "apiVersion": 1,
  "id": "org.example.weather",
  "name": "Weather",
  "description": "Current weather pill for the menu bar",
  "version": "1.0.0",
  "homepage": "https://github.com/example/lerp-weather",
  "minLerpVersion": "1.0.0",
  "kinds": ["bar-widget", "panel"],
  "entryPoints": {
    "barWidget": "BarWidget.qml",
    "panel": "Panel.qml"
  },
  "barWidget": {
    "displayName": "Weather",
    "category": "Utility",
    "defaultSection": "rightBegin"
  },
  "panel": {
    "width": 360,
    "height": 420,
    "style": "popover"
  },
  "capabilities": ["network"],
  "sessionModes": ["user"],
  "startupCheck": {
    "binaries": ["curl"]
  },
  "settings": {
    "schema": [
      { "key": "city", "type": "string", "label": "City" },
      { "key": "apiKey", "type": "string", "label": "API Key", "secret": true },
      { "key": "unit", "type": "enum", "values": ["C", "F"], "label": "Unit" }
    ],
    "defaults": {
      "city": "London",
      "apiKey": "",
      "unit": "C"
    }
  }
}
```

### Supported `kinds` & `entryPoints`

| Kind | `entryPoints` key | Host surface |
|---|---|---|
| `bar-widget` | `barWidget` | Menu bar slot (`PluginLoader`, default sections: `left`, `centerBegin`, `center`, `centerEnd`, `rightBegin`/`tray`, `right`) |
| `dock-item` | `dockItem` | Dock tile slot (`PluginLoader`, `fillItem: true`) |
| `desktop-widget` | `desktopWidget` | Desktop widget layer |
| `control-tile` | `controlTile` | Control Center tile (`tile()`, `toggle()`, `setValue()`) |
| `panel` | `panel` | Anchored bar popover (`style: "popover"`, default when paired with `bar-widget`) or frameless floating window (`style: "window"`) |
| `overlay` | `overlay` | Managed `PluginOverlay` layer |
| `menu` | `menu` | Managed `PluginMenu` popover (`menu()`) |
| `settings-page` | `settingsPage` | LerpSettings plugin page |
| `command` | `command` | Command palette actions (`commands()`) |
| `search-provider` | `searchProvider` | Spotlight search provider |
| `service` | `service` | Background headless `QtObject`/`Scope` |
| `ipc` | `ipc` | Global `IpcHandler` (unique, non-reserved `target`) |
| `theme` | `theme` | Theme contribution |

### Declared `capabilities`

Direct `Quickshell.*` usage requires the matching capability in `manifest.json`:

- `exec`: `Quickshell.Io` (`Process`), `Quickshell.execDetached`
- `files`: `Quickshell.Io` (`FileView`)
- `network`: `Quickshell.Io`, `Quickshell.Services.Network`, `ctx.system.network`
- `audio`: `Quickshell.Services.Pipewire` / `Mpris`, `ctx.system.audio`, `QtMultimedia`
- `bluetooth`: `Quickshell.Services.Bluetooth`, `ctx.system.bluetooth`
- `power`: `Quickshell.Services.UPower` / `Power` / `Idle`
- `notifications`: `Quickshell.Services.Notifications`, `ctx.notify(...)`
- `clipboard`: `Quickshell.Io`, clipboard access
- `hyprland`: `Quickshell.Hyprland`
- `capture`: `Quickshell.Wayland` (`ScreencopyView`), `ctx.system.capture`, `QtMultimedia`
- `ipc`: `Quickshell.Io` (`IpcHandler`)

Auth and secret services (`Pam`, `Polkit`, `Secret`, `Secrets`, `Keyring`) are blocked for user plugins.

### Session Modes

Plugins default to `["user"]` and are not mounted on `"lock"` or `"greeter"` surfaces unless declared in `manifest.sessionModes`.

## `ctx` (`PluginContext`) API

Every plugin root declares `property var ctx: null`:

- Identity: `ctx.pluginId`, `ctx.pluginDir`, `ctx.manifest`, `ctx.capabilities`, `ctx.can(name)`
- User settings (`~/.config/lerp/plugins/<id>/config.json`): `ctx.settings`, `ctx.getSetting(key)`, `ctx.setSetting(key, value)`, `ctx.resetSettings()`
- Runtime state (`~/.local/state/lerp/plugins/<id>/state.json`): `ctx.state`, `ctx.getState(key, fallback)`, `ctx.setState(key, value)`, `ctx.clearState()` (use for caches, history, and ephemeral state)
- Shared in-memory store: `ctx.getShared(key, fallback)`, `ctx.setShared(key, value)`, `ctx.clearShared()`, `ctx.sharedGeneration` (syncs state between `service`, `bar-widget`, `panel`, `control-tile`, and `command`)
- Lifecycle: `ctx.live` (`bool`, bind repeating timers to `running: !!(ctx && ctx.live)`), `ctx.surface` (`{ kind, location, orientation, thickness, screen, instanceId }`)
- Theme and system: `ctx.theme` (`dark`, `accent`, `fontFamily`, `reduceMotion`, `highContrast`, `reduceTransparency`), `ctx.system` (`audio`, `network`, `bluetooth`, `capture`, gated by capabilities)
- Translations: `ctx.tr(key, vars)` resolves dotted keys from `translations/<lang>.json` with `en.json` fallback (`ctx.trGeneration`)
- Host actions: `ctx.log(msg)`, `ctx.notify(title, body)`, `ctx.osd(icon, label, value)`, `ctx.openPanel(payload)`, `ctx.togglePanel(payload)`, `ctx.closePanel()`, `ctx.openOverlay()`, `ctx.closeOverlay()`, `ctx.openMenu()`, `ctx.closeMenu()`, `ctx.reportError(detail)`

## Static Checks (`plugin-lint`)

Run `lerp-dev plugin-lint --strict --json <dir>` to catch issues before loading:

| Code | Severity | Rule | Fix |
|---|---|---|---|
| `capability` | error | Undeclared `Quickshell.*` import/call or blocked auth/secret service | Add capability to `manifest.json` or use `ctx` |
| `ipc-reserved` / `ipc-collision` | error | `IpcHandler.target` collides with shell or another plugin | Use a plugin-prefixed target (e.g. `org.example.weather`) |
| `raw-window` | error | Direct `Window`, `PanelWindow`, `FloatingWindow`, `PopupWindow`, `ApplicationWindow` | Declare `panel`, `overlay`, or `menu` in `manifest.json` |
| `sync-xhr` | error | Synchronous `XMLHttpRequest.open(..., false)` blocks the GUI thread | Pass `true` (async) |
| `fast-timer` | error | Repeating `Timer` with `interval < 250` ms | Use `interval >= 250`, `FrameAnimation`, or `Connections` |
| `heavy-import` | error | `QtQuick.Controls` or `QtMultimedia` (without `audio`/`capture`) | Use `import UI` or declare the capability |
| `shell-internals` | error | `Qt.quit()`, `Qt.exit()`, path-escaping imports, or importing `LerpCore`/`LerpSystem`/`SettingsCore` | Use the injected `ctx` API |
| `dynamic-code` | error | `eval()`, `Function()`, `Qt.createQmlObject()` | Write declarative QML |
| `translations` | error | Invalid JSON in `translations/*.json` | Fix JSON syntax |
| `manifest-unknown-key` | warning | Unrecognized top-level key in `manifest.json` | Check `manifest.schema.json` |
| `heavy-canvas` | warning | Ungated `Canvas` keeps a persistent CPU `QImage` backing store | Gate with `Loader { active: visible }` or use `Shape`/`Rectangle` |
| `heavy-effect` | warning | `MultiEffect` or `layer.enabled: true` inside a `Repeater`/`ListView`/`GridView` file | Gate behind a `Loader` |

## CLI Reference

- `lerp plugin create <id> [--kind KIND] [--name NAME] [--dir DIR]`
- `lerp plugin validate <dir>`
- `lerp plugin look <dir> [--kind KIND] [--set key=val]... [--out PNG] [--dark|--light] [--json]`
- `lerp plugin add <git-url> [--enable] [--rev REV] [--expect-id ID]`
- `lerp plugin update [id] [--rev REV]`
- `lerp plugin place [<id> <left|centerBegin|center|centerEnd|rightBegin|tray|right> [index]]`
- `lerp plugin lock [--file PATH]` / `lerp plugin restore [--file PATH] [--prune]`
- `lerp plugin reload [id]` / `lerp plugin status <id>`
- `lerp plugin clone <builtin-id>`
- `lerp plugin doctor`

## Event Hooks (`lerp hook`)

For small shell scripts without QML, put scripts in `~/.config/lerp/hooks/<event>` or `~/.config/lerp/hooks/<event>.d/`:

- Events: `theme-changed`, `wallpaper-changed`, `monitor-changed`, `session-lock`, `session-unlock`, `post-update`
- Scripts receive the event name as `$1` and JSON payload as `$2` (and on stdin), run under `LERP_HOOK_TIMEOUT` (default `10s`), and must not be symlinks or group/world-writable.

## Fault Isolation & Safe Mode

- If a user plugin fails to load or logs 5 errors within 60 seconds, Lerp marks it `unhealthy`, swaps its bar slot for a clickable `PluginErrorTile` (click to retry reload), records errors for `lerp plugin status <id>`, and notifies once.
- If `quickshell` crashes twice within 30 seconds at startup, `lerp-start` restarts with `LERP_PLUGINS_SAFE_MODE=1` (pausing third-party plugins while keeping built-ins active) and writes a crash report to `~/.local/state/lerp/crash-*.txt`.
