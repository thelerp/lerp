"""RemoteDesktop v1 portal implementation (keyboard injection via wtype)."""

from __future__ import annotations

import uuid
from typing import Any

import gi

gi.require_version("Gio", "2.0")
gi.require_version("GLib", "2.0")
from gi.repository import GLib  # noqa: E402

from .dbus_xml import RD_NOOP_METHODS
from .keymaps import ASCII_PUNCT_KEYSYMS, EVDEV_KEYS, EVDEV_MODS, KEYSYM_MODS, KEYSYM_NAMES
from .stores import log, resolve_app_info, wtype_inject


class RemoteDesktopMixin:
    def _on_rd_get_prop(self, _c, _s, _p, _i, prop: str) -> GLib.Variant | None:
        if prop == "AvailableDeviceTypes":
            return GLib.Variant("u", 1)  # Keyboard only
        return GLib.Variant("u", 1) if prop == "version" else None

    def _on_rd_call(self, _c, _s, _p, _i, method, params, inv) -> None:
        try:
            if method == "CreateSession":
                _handle, session_handle, app_id, _options = params.unpack()
                self.rd_sessions[session_handle] = {
                    "app_id": app_id or "default",
                    "requested_types": 1,
                    "persist_mode": 0,
                    "restore_token": "",
                    "started": False,
                    "held_mods": set(),
                }
                self._register_session_obj(session_handle, "rd")
                inv.return_value(GLib.Variant("(ua{sv})", (0, {})))
            elif method == "SelectDevices":
                _handle, session_handle, _app_id, options = params.unpack()
                sess = self.rd_sessions.get(session_handle)
                if not sess:
                    inv.return_value(GLib.Variant("(ua{sv})", (2, {})))
                    return
                sess["requested_types"] = (int(options.get("types", 1)) & 1) or 1
                sess["persist_mode"] = int(options.get("persist_mode", 0))
                sess["restore_token"] = str(options.get("restore_token", ""))
                inv.return_value(GLib.Variant("(ua{sv})", (0, {})))
            elif method == "Start":
                handle, session_handle, app_id, _parent, _options = params.unpack()
                sess = self.rd_sessions.get(session_handle)
                if not sess:
                    inv.return_value(GLib.Variant("(ua{sv})", (2, {})))
                    return
                effective_app = app_id or sess["app_id"]
                sess["app_id"] = effective_app
                restored = self.rd_grants.lookup(sess["restore_token"], effective_app)
                if restored:
                    granted = (restored & 1) or 1
                    sess["started"] = True
                    inv.return_value(GLib.Variant("(ua{sv})", (0, {
                        "devices": GLib.Variant("u", granted),
                        "restore_token": GLib.Variant("s", sess["restore_token"]),
                    })))
                    return

                req_id = uuid.uuid4().hex
                self._register_request_obj(handle, req_id)
                pend = {
                    "kind": "rd",
                    "invocation": inv,
                    "request_path": handle,
                    "session_handle": session_handle,
                    "app_id": effective_app,
                    "devices": sess["requested_types"],
                    "persist_mode": sess["persist_mode"],
                    "sent": False,
                }
                self.pending_prompts[req_id] = pend
                self._send_rd_prompt_to_shell(req_id, pend)
            elif method == "NotifyKeyboardKeysym":
                session_handle, _options, keysym, state = params.unpack()
                inv.return_value(None)
                self._rd_keyboard_keysym(session_handle, int(keysym), int(state))
            elif method == "NotifyKeyboardKeycode":
                session_handle, _options, keycode, state = params.unpack()
                inv.return_value(None)
                self._rd_keyboard_keycode(session_handle, int(keycode), int(state))
            elif method in RD_NOOP_METHODS:
                inv.return_value(None)
            else:
                inv.return_dbus_error("org.freedesktop.DBus.Error.UnknownMethod", method)
        except Exception as exc:
            log(f"RemoteDesktop.{method} error: {exc}")
            inv.return_dbus_error("org.freedesktop.portal.Error.Failed", str(exc))

    def _send_rd_prompt_to_shell(self, req_id: str, pend: dict[str, Any]) -> None:
        app_name, icon = resolve_app_info(pend["app_id"])
        sent = self._send_shell(
            {
                "type": "remote_prompt",
                "requestId": req_id,
                "appId": pend["app_id"],
                "appName": app_name,
                "icon": icon,
                "canRemember": pend["persist_mode"] > 0,
            },
            queue_if_offline=True,
        )
        pend["sent"] = sent
        if not sent:
            GLib.timeout_add_seconds(5, self._timeout_unsent_prompt, req_id)

    def _finish_rd_prompt(self, req_id: str, accepted: bool, remember: bool) -> None:
        pend = self.pending_prompts.pop(req_id, None)
        if not pend:
            return
        self._unregister_request_obj(pend.get("request_path"))
        sess = self.rd_sessions.get(pend["session_handle"])
        if not accepted or not sess:
            pend["invocation"].return_value(GLib.Variant("(ua{sv})", (1, {})))
            return
        granted = (int(pend["devices"]) & 1) or 1
        sess["started"] = True
        res: dict[str, GLib.Variant] = {"devices": GLib.Variant("u", granted)}
        if remember and pend["persist_mode"] > 0:
            res["restore_token"] = GLib.Variant("s", self.rd_grants.create(pend["app_id"], granted))
        pend["invocation"].return_value(GLib.Variant("(ua{sv})", (0, res)))

    def _rd_keyboard_keysym(self, session_handle: str, keysym: int, state: int) -> None:
        sess = self.rd_sessions.get(session_handle)
        if not sess or not sess["started"]:
            return
        held = sess["held_mods"]
        mod = KEYSYM_MODS.get(keysym)
        if mod:
            held.add(mod) if state else held.discard(mod)
            return
        if not state:
            return
        if keysym in KEYSYM_NAMES:
            wtype_inject(held, xkb_key=KEYSYM_NAMES[keysym])
        elif 0x20 < keysym <= 0x7E:
            ch = chr(keysym)
            if held:
                xkb = ASCII_PUNCT_KEYSYMS.get(keysym, ch.lower() if ch.isalpha() else ch)
                wtype_inject(held, xkb_key=xkb)
            else:
                wtype_inject(set(), text=ch)
        elif keysym & 0x01000000:
            cp = keysym & 0x00FFFFFF
            if 0 < cp <= 0x10FFFF:
                wtype_inject(set(), text=chr(cp))

    def _rd_keyboard_keycode(self, session_handle: str, keycode: int, state: int) -> None:
        sess = self.rd_sessions.get(session_handle)
        if not sess or not sess["started"]:
            return
        held = sess["held_mods"]
        mod = EVDEV_MODS.get(keycode)
        if mod:
            held.add(mod) if state else held.discard(mod)
            return
        if state and keycode in EVDEV_KEYS:
            wtype_inject(held, xkb_key=EVDEV_KEYS[keycode])
