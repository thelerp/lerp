---
name: lerp-plugin-dev
description: Build, lint, preview, and debug Lerp desktop plugins on quicklerp (SharedRhiRenderLoop).
---

# Lerp Plugin Development

## Build & Verify Loop

1. Scaffold a starter plugin:
   ```sh
   lerp plugin create org.example.myplugin --kind bar-widget
   ```
   Starter kinds: `bar-widget`, `panel`, `control-tile`, `search-provider`, `command`, `service`, `desktop-widget`.

2. Validate manifest and files:
   ```sh
   lerp plugin validate <plugin-dir>
   ```

3. Run strict lint (must exit 0 with 0 errors and 0 warnings):
   ```sh
   lerp-dev plugin-lint --strict --json <plugin-dir>
   ```

4. Preview visual kinds headlessly in the sandbox:
   ```sh
   lerp plugin look --json <plugin-dir> --set label="Preview"
   ```
   Inspect the returned `screenshot` path, verify `"ok": true`, and check `implicitWidth > 0 && implicitHeight > 0`.

5. Hot-reload in a live shell:
   ```sh
   lerp plugin reload <plugin-id>
   lerp plugin status <plugin-id>
   ```

## References

- SDK & API: `lerp/docs/plugins.md`
- Manifest schema: `lerp/docs/manifest.schema.json`

## Rules & Pitfalls

1. **No raw windows** (`Window`, `PanelWindow`, `PopupWindow`, `FloatingWindow`): declare `panel`, `overlay`, or `menu` in `manifest.json`. Bar-widget + panel plugins automatically open as anchored bar popovers (`panel.style: "popover"`).
2. **Always set `implicitWidth` and `implicitHeight` on `bar-widget`**: otherwise the slot collapses to `0px` (`lerp plugin look` checks this).
3. **Separate config from state**: `ctx.settings` writes user config (`~/.config/lerp/plugins/<id>/config.json`); use `ctx.getState`/`ctx.setState` (`~/.local/state/lerp/plugins/<id>/state.json`) for caches/history and `ctx.getShared`/`ctx.setShared` for in-memory cross-surface sync.
4. **Gate timers on `ctx.live`**: bind repeating `Timer` to `running: !!(root.ctx && root.ctx.live)` and keep `interval >= 250` ms.
5. **Never block the GUI thread**: no synchronous `XMLHttpRequest.open(..., false)` (`sync-xhr`).
6. **No heavy or internal imports**: `QtQuick.Controls`, `LerpCore`, `LerpSystem`, `LerpFiles`, `LerpPlugins`, `SettingsCore`, and path-escaping `../` imports are rejected. Use `import UI` and `ctx`.
7. **Declare every capability**: any `Quickshell.*` import needs a matching entry in `manifest.capabilities`. Auth/secret services (`Pam`, `Polkit`, `Secret`, `Keyring`) and `eval`/`Qt.createQmlObject` are blocked.
8. **No symlinks or `lerp.*` IDs**: rejected by `validate` and `add`.
9. **Check top-level keys**: unknown manifest keys trigger `manifest-unknown-key`.
10. **Gate `Canvas` and delegate effects**: wrap `Canvas` or `MultiEffect`/`layer.enabled: true` in a `Loader { active: visible }` (or use `QtQuick.Shapes` / `Rectangle`).
