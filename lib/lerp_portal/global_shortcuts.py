"""GlobalShortcuts v2 portal implementation."""

from __future__ import annotations

import uuid
from typing import Any

import gi

gi.require_version("Gio", "2.0")
gi.require_version("GLib", "2.0")
from gi.repository import GLib  # noqa: E402

from .dbus_xml import GLOBAL_APPID, GS_IFACE, OBJECT_PATH
from .keymaps import lua_quote, parse_trigger, safe_global_key
from .stores import hypr_request, log, resolve_app_info


class GlobalShortcutsMixin:
    def _active_bindings_list(self) -> list[dict[str, str]]:
        seen: dict[str, dict[str, str]] = {}
        for sess in self.gs_sessions.values():
            app_id = sess["app_id"]
            for sid, info in sess["shortcuts"].items():
                xdg, hypr, disp = parse_trigger(info.get("trigger", ""))
                if not hypr:
                    continue
                gkey = safe_global_key(app_id, sid)
                seen[gkey] = {
                    "key": gkey,
                    "appId": app_id,
                    "shortcutId": sid,
                    "description": info.get("description") or sid,
                    "trigger": xdg,
                    "hyprChord": hypr,
                    "display": disp,
                }
        return list(seen.values())

    def _sync_hyprland(self, bindings: list[dict[str, str]]) -> None:
        desired = {b["key"]: b["hyprChord"] for b in bindings}
        for gkey, old_chord in list(self.bound_chords.items()):
            if desired.get(gkey) != old_chord:
                if old_chord not in desired.values():
                    hypr_request(f"eval hl.unbind({lua_quote(old_chord)})")
                del self.bound_chords[gkey]
        for gkey, new_chord in desired.items():
            if self.bound_chords.get(gkey) != new_chord:
                target = f"{GLOBAL_APPID}:{gkey}"
                res = hypr_request(f"eval hl.bind({lua_quote(new_chord)}, hl.dsp.global({lua_quote(target)}))")
                if res != "ok":
                    log(f"hl.bind({new_chord} -> {target}) returned: {res}")
                self.bound_chords[gkey] = new_chord

    def _sync_to_shell(self) -> None:
        bindings = self._active_bindings_list()
        self._sync_hyprland(bindings)
        self._send_shell({"type": "sync", "bindings": bindings})

    def _on_gs_get_prop(self, _c, _s, _p, _i, prop: str) -> GLib.Variant | None:
        return GLib.Variant("u", 2) if prop == "version" else None

    def _on_gs_call(self, _c, _s, _p, _i, method, params, inv) -> None:
        try:
            if method == "CreateSession":
                self._gs_create_session(*params.unpack(), inv)
            elif method == "ListShortcuts":
                self._gs_list_shortcuts(*params.unpack(), inv)
            elif method == "BindShortcuts":
                self._gs_bind_shortcuts(*params.unpack(), inv)
            elif method == "ConfigureShortcuts":
                self._gs_configure_shortcuts(*params.unpack(), inv)
            else:
                inv.return_dbus_error("org.freedesktop.DBus.Error.UnknownMethod", method)
        except Exception as exc:
            log(f"GlobalShortcuts.{method} error: {exc}")
            inv.return_dbus_error("org.freedesktop.portal.Error.Failed", str(exc))

    def _format_dbus_shortcuts(self, shortcuts_map: dict[str, dict[str, str]]) -> list[tuple[str, dict[str, GLib.Variant]]]:
        return [
            (
                sid,
                {
                    "description": GLib.Variant("s", info.get("description") or sid),
                    "trigger_description": GLib.Variant("s", parse_trigger(info.get("trigger", ""))[2]),
                },
            )
            for sid, info in shortcuts_map.items()
        ]

    def _gs_create_session(self, _handle, session_handle, app_id, _options, inv) -> None:
        app_key = app_id or "default"
        shortcuts = {
            sid: {"description": str(entry.get("description") or sid), "trigger": str(entry.get("trigger") or "")}
            for sid, entry in self.store.get_app(app_key).items()
        }
        self.gs_sessions[session_handle] = {"app_id": app_key, "shortcuts": shortcuts}
        self._register_session_obj(session_handle, "gs")
        self._sync_to_shell()
        inv.return_value(GLib.Variant("(ua{sv})", (0, {})))

    def _gs_list_shortcuts(self, _handle, session_handle, inv) -> None:
        sess = self.gs_sessions.get(session_handle)
        if not sess:
            inv.return_value(GLib.Variant("(ua{sv})", (2, {})))
            return
        sc_list = self._format_dbus_shortcuts(sess["shortcuts"])
        inv.return_value(GLib.Variant("(ua{sv})", (0, {"shortcuts": GLib.Variant("a(sa{sv})", sc_list)})))

    def _gs_bind_shortcuts(self, handle, session_handle, shortcuts, _parent, _options, inv) -> None:
        sess = self.gs_sessions.get(session_handle)
        if not sess:
            inv.return_value(GLib.Variant("(ua{sv})", (2, {})))
            return
        if not shortcuts:
            sc_list = self._format_dbus_shortcuts(sess["shortcuts"])
            inv.return_value(GLib.Variant("(ua{sv})", (0, {"shortcuts": GLib.Variant("a(sa{sv})", sc_list)})))
            return

        app_id = sess["app_id"]
        saved = self.store.get_app(app_id)
        requested: list[dict[str, str]] = []
        has_new = False

        for sid, props in shortcuts:
            desc = str(props.get("description") or sid)
            pref_xdg = parse_trigger(str(props.get("preferred_trigger") or ""))[0]
            if sid in saved:
                cur_xdg = parse_trigger(saved[sid].get("trigger", ""))[0]
            else:
                has_new = True
                cur_xdg = pref_xdg
            requested.append({"id": sid, "description": desc, "trigger": cur_xdg, "preferred": pref_xdg})

        if not has_new and requested:
            new_map = {item["id"]: {"description": item["description"], "trigger": item["trigger"]} for item in requested}
            self.store.replace_app(app_id, new_map)
            self.store.save()
            sess["shortcuts"] = new_map
            self._sync_to_shell()
            sc_list = self._format_dbus_shortcuts(sess["shortcuts"])
            inv.return_value(GLib.Variant("(ua{sv})", (0, {"shortcuts": GLib.Variant("a(sa{sv})", sc_list)})))
            return

        req_id = uuid.uuid4().hex
        self._register_request_obj(handle, req_id)
        pend = {
            "kind": "gs",
            "invocation": inv,
            "request_path": handle,
            "session_handle": session_handle,
            "app_id": app_id,
            "shortcuts": requested,
            "configure_only": False,
            "sent": False,
        }
        self.pending_prompts[req_id] = pend
        self._send_gs_prompt_to_shell(req_id, pend)

    def _gs_configure_shortcuts(self, session_handle, _parent, _options, inv) -> None:
        inv.return_value(None)
        sess = self.gs_sessions.get(session_handle)
        if not sess or not sess["shortcuts"]:
            return
        requested = [
            {"id": sid, "description": info.get("description") or sid, "trigger": info.get("trigger") or "", "preferred": ""}
            for sid, info in sess["shortcuts"].items()
        ]
        req_id = uuid.uuid4().hex
        pend = {
            "kind": "gs",
            "invocation": None,
            "request_path": None,
            "session_handle": session_handle,
            "app_id": sess["app_id"],
            "shortcuts": requested,
            "configure_only": True,
            "sent": False,
        }
        self.pending_prompts[req_id] = pend
        self._send_gs_prompt_to_shell(req_id, pend)

    def _send_gs_prompt_to_shell(self, req_id: str, pend: dict[str, Any]) -> None:
        app_name, icon = resolve_app_info(pend["app_id"])
        items = []
        for item in pend["shortcuts"]:
            xdg, _, disp = parse_trigger(item["trigger"])
            items.append({
                "id": item["id"],
                "description": item["description"],
                "trigger": xdg,
                "display": disp,
                "preferred": item["preferred"],
            })
        sent = self._send_shell(
            {"type": "prompt", "requestId": req_id, "appId": pend["app_id"], "appName": app_name, "icon": icon, "shortcuts": items},
            queue_if_offline=True,
        )
        pend["sent"] = sent
        if not sent:
            GLib.timeout_add_seconds(5, self._timeout_unsent_prompt, req_id)

    def _finish_gs_prompt(self, req_id: str, accepted: bool, triggers: dict[str, Any]) -> None:
        pend = self.pending_prompts.pop(req_id, None)
        if not pend:
            return
        self._unregister_request_obj(pend.get("request_path"))
        sess = self.gs_sessions.get(pend["session_handle"])
        if not accepted or not sess:
            if pend.get("invocation") is not None:
                pend["invocation"].return_value(GLib.Variant("(ua{sv})", (1, {})))
            return

        app_id = pend["app_id"]
        new_map = dict(sess["shortcuts"]) if pend["configure_only"] else {}
        for item in pend["shortcuts"]:
            sid = item["id"]
            xdg = parse_trigger(str(triggers.get(sid, item["trigger"]) or ""))[0]
            new_map[sid] = {"description": item["description"], "trigger": xdg}
        if pend["configure_only"]:
            for sid, info in new_map.items():
                self.store.set_app_shortcut(app_id, sid, info["description"], info["trigger"])
        else:
            self.store.replace_app(app_id, new_map)
        self.store.save()
        sess["shortcuts"] = new_map
        self._sync_to_shell()

        sc_list = self._format_dbus_shortcuts(sess["shortcuts"])
        if pend.get("invocation") is not None:
            pend["invocation"].return_value(GLib.Variant("(ua{sv})", (0, {"shortcuts": GLib.Variant("a(sa{sv})", sc_list)})))
        else:
            self.conn.emit_signal(
                None, OBJECT_PATH, GS_IFACE, "ShortcutsChanged",
                GLib.Variant("(oa(sa{sv}))", (pend["session_handle"], sc_list)),
            )

    def _emit_shortcut_event(self, app_id: str, shortcut_id: str, pressed: bool, ts: int) -> None:
        sig = "Activated" if pressed else "Deactivated"
        for session_handle, sess in list(self.gs_sessions.items()):
            if sess["app_id"] == app_id and shortcut_id in sess["shortcuts"]:
                self.conn.emit_signal(
                    None, OBJECT_PATH, GS_IFACE, sig,
                    GLib.Variant("(osta{sv})", (session_handle, shortcut_id, ts, {})),
                )
