"""AppChooser v2 portal implementation."""

from __future__ import annotations

import shutil
import uuid
from typing import Any

import gi

gi.require_version("Gio", "2.0")
gi.require_version("GLib", "2.0")
from gi.repository import GLib  # noqa: E402

from .stores import log, resolve_app_info, run_async


class AppChooserMixin:
    def _on_ac_get_prop(self, _c, _s, _p, _i, prop: str) -> GLib.Variant | None:
        return GLib.Variant("u", 2) if prop == "version" else None

    def _on_ac_call(self, _c, _s, _p, _i, method, params, inv) -> None:
        try:
            if method == "UpdateChoices":
                inv.return_value(None)
                return
            if method != "ChooseApplication":
                inv.return_dbus_error("org.freedesktop.DBus.Error.UnknownMethod", method)
                return
            handle, app_id, _parent, choices, options = params.unpack()
            req_id = str(uuid.uuid4())
            resolved: list[dict[str, str]] = []
            for raw_id in choices or []:
                cid = str(raw_id).strip()
                if not cid:
                    continue
                name, icon = resolve_app_info(cid)
                resolved.append({"id": cid, "name": name or cid, "icon": icon or cid})
            pend = {
                "kind": "ac",
                "request_path": str(handle),
                "invocation": inv,
                "app_id": str(app_id or ""),
                "filename": str(options.get("filename", "") or ""),
                "content_type": str(options.get("content_type", "") or ""),
                "last_choice": str(options.get("last_choice", "") or ""),
                "choices": resolved,
                "sent": False,
            }
            self.pending_prompts[req_id] = pend
            self._register_request_obj(str(handle), req_id)
            if not self._send_ac_prompt_to_shell(req_id, pend):
                GLib.timeout_add_seconds(5, self._timeout_unsent_prompt, req_id)
        except Exception as exc:
            log(f"AppChooser.{method} error: {exc}")
            inv.return_dbus_error("org.freedesktop.portal.Error.Failed", str(exc))

    def _send_ac_prompt_to_shell(self, req_id: str, pend: dict[str, Any]) -> bool:
        payload = {
            "type": "appchooser_prompt",
            "requestId": req_id,
            "filename": pend.get("filename", ""),
            "contentType": pend.get("content_type", ""),
            "lastChoice": pend.get("last_choice", ""),
            "choices": pend.get("choices", []),
        }
        if self._send_shell(payload):
            pend["sent"] = True
            return True
        return False

    def _finish_ac_prompt(self, req_id: str, accepted: bool, app_id: str, remember: bool) -> None:
        pend = self.pending_prompts.pop(req_id, None)
        if not pend:
            return
        self._unregister_request_obj(pend.get("request_path"))
        chosen = app_id.strip()
        if not accepted or not chosen:
            pend["invocation"].return_value(GLib.Variant("(ua{sv})", (1, {})))
            return
        ctype = str(pend.get("content_type", "")).strip()
        if remember and ctype and shutil.which("xdg-mime"):
            desktop = chosen if chosen.endswith(".desktop") else f"{chosen}.desktop"
            run_async(["xdg-mime", "default", desktop, ctype], timeout_ms=3000)
        pend["invocation"].return_value(
            GLib.Variant("(ua{sv})", (0, {"choice": GLib.Variant("s", chosen)}))
        )
