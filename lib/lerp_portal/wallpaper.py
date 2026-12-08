"""Wallpaper portal implementation."""

from __future__ import annotations

import os
import shutil
import urllib.parse

import gi

gi.require_version("Gio", "2.0")
gi.require_version("GLib", "2.0")
from gi.repository import GLib  # noqa: E402

from .stores import log, run_async, spawn_quiet


class WallpaperMixin:
    def _on_wp_get_prop(self, _c, _s, _p, _i, prop: str) -> GLib.Variant | None:
        return GLib.Variant("u", 1) if prop == "version" else None

    def _on_wp_call(self, _c, _s, _p, _i, method, params, inv) -> None:
        if method != "SetWallpaperURI":
            inv.return_dbus_error("org.freedesktop.DBus.Error.UnknownMethod", method)
            return
        try:
            _handle, _app_id, _parent, uri, _options = params.unpack()
            parsed = urllib.parse.urlparse(uri)
            img_path = urllib.parse.unquote(parsed.path) if parsed.scheme == "file" else ""
            if not img_path or not os.path.isfile(img_path):
                inv.return_value(GLib.Variant("(u)", (2,)))
                return
            if shutil.which("awww") is None:
                inv.return_value(GLib.Variant("(u)", (2,)))
                return

            def _on_awww_done(rc: int) -> None:
                if rc == 0 and shutil.which("qs"):
                    spawn_quiet(["qs", "-c", "Lerp", "ipc", "call", "wallpapers", "set", "--", img_path])
                inv.return_value(GLib.Variant("(u)", (0 if rc == 0 else 2,)))

            run_async(
                ["awww", "img", "--transition-type", "fade", "--transition-duration", "0.5", "--", img_path],
                timeout_ms=5000,
                on_done=_on_awww_done,
            )
        except Exception as exc:
            log(f"Wallpaper.SetWallpaperURI error: {exc}")
            inv.return_value(GLib.Variant("(u)", (2,)))
