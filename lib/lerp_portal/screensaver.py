"""Fallback org.freedesktop.ScreenSaver D-Bus service backed by logind and LerpLock."""

from __future__ import annotations

import os
import shutil
from typing import Any

import gi

gi.require_version("Gio", "2.0")
gi.require_version("GLib", "2.0")
from gi.repository import Gio, GLib  # noqa: E402

from .dbus_xml import SS_XML
from .stores import config_dir, hypr_request, log, runtime_dir, spawn_quiet


def _is_lock_active() -> bool:
    status = hypr_request("locked")
    if status == "true":
        return True
    if status == "false":
        return False
    if (runtime_dir() / "lerp-lock" / "locked").exists():
        return True
    uid = os.getuid()
    try:
        entries = os.scandir("/proc")
    except OSError:
        return False
    with entries:
        for entry in entries:
            if not entry.name.isdigit():
                continue
            try:
                if entry.stat().st_uid != uid:
                    continue
                with open(f"/proc/{entry.name}/cmdline", "rb") as f:
                    raw = f.read()
            except OSError:
                continue
            args = [a.decode("utf-8", errors="ignore") for a in raw.split(b"\0") if a]
            if not args or "LerpLock" not in args:
                continue
            exe = os.path.basename(args[0])
            if exe in ("qs", "quickshell"):
                return True
    return False


class ScreenSaverService:
    def __init__(self, conn: Gio.DBusConnection) -> None:
        self.conn = conn
        self.next_cookie = 1
        self.inhibitors: dict[int, dict[str, Any]] = {}
        try:
            self.sys_bus = Gio.bus_get_sync(Gio.BusType.SYSTEM, None)
        except Exception as exc:
            log(f"system bus unavailable for idle inhibitors: {exc}")
            self.sys_bus = None

        iface = Gio.DBusNodeInfo.new_for_xml(SS_XML).interfaces[0]
        for path in ("/org/freedesktop/ScreenSaver", "/ScreenSaver"):
            self.conn.register_object(path, iface, self._on_call, None, None)

        self.conn.signal_subscribe(
            "org.freedesktop.DBus",
            "org.freedesktop.DBus",
            "NameOwnerChanged",
            "/org/freedesktop/DBus",
            None,
            Gio.DBusSignalFlags.NONE,
            self._on_name_owner_changed,
        )

    def _on_name_owner_changed(self, _conn, _sender, _path, _iface, _sig, params) -> None:
        name, _old, new = params.unpack()
        if new:
            return
        for cookie, info in list(self.inhibitors.items()):
            if info["sender"] == name:
                self._release_cookie(cookie)

    def _acquire_idle_fd(self, app: str, reason: str) -> int | None:
        if self.sys_bus is None:
            return None
        try:
            res, fds = self.sys_bus.call_with_unix_fd_list_sync(
                "org.freedesktop.login1",
                "/org/freedesktop/login1",
                "org.freedesktop.login1.Manager",
                "Inhibit",
                GLib.Variant("(ssss)", ("idle", app or "Application", reason or "Inhibited", "block")),
                GLib.VariantType("(h)"),
                Gio.DBusCallFlags.NONE,
                3000,
                None,
                None,
            )
            return fds.steal_fds()[res.unpack()[0]] if fds is not None else None
        except Exception as exc:
            log(f"logind Inhibit failed: {exc}")
            return None

    def _release_cookie(self, cookie: int) -> None:
        info = self.inhibitors.pop(cookie, None)
        fd = info.get("fd") if info else None
        if isinstance(fd, int) and fd >= 0:
            try:
                os.close(fd)
            except OSError:
                pass

    def _trigger_lock(self) -> None:
        if hypr_request("dispatch locksession") == "ok":
            return
        script = config_dir() / "quickshell" / "LerpLock" / "lock-via-ipc.sh"
        if script.is_file():
            spawn_quiet(["sh", str(script)])
        elif shutil.which("qs"):
            spawn_quiet(["qs", "-c", "LerpLock"])

    def _on_call(self, _conn, sender, _path, _iface, method, params, inv) -> None:
        try:
            if method == "Inhibit":
                app, reason = params.unpack()
                cookie = self.next_cookie
                self.next_cookie += 1
                self.inhibitors[cookie] = {"sender": sender, "fd": self._acquire_idle_fd(app, reason)}
                inv.return_value(GLib.Variant("(u)", (cookie,)))
            elif method == "UnInhibit":
                cookie = int(params.unpack()[0])
                info = self.inhibitors.get(cookie)
                if info is not None and info["sender"] != sender:
                    inv.return_dbus_error(
                        "org.freedesktop.DBus.Error.AccessDenied",
                        "Cannot uninhibit cookie owned by another sender",
                    )
                    return
                if info is not None:
                    self._release_cookie(cookie)
                inv.return_value(None)
            elif method == "GetActive":
                inv.return_value(GLib.Variant("(b)", (_is_lock_active(),)))
            elif method == "GetActiveTime":
                inv.return_value(GLib.Variant("(u)", (0,)))
            elif method == "SetActive":
                if params.unpack()[0]:
                    self._trigger_lock()
                inv.return_value(None)
            elif method == "Lock":
                self._trigger_lock()
                inv.return_value(None)
            elif method == "SimulateUserActivity":
                inv.return_value(None)
            else:
                inv.return_dbus_error("org.freedesktop.DBus.Error.UnknownMethod", method)
        except Exception as exc:
            log(f"ScreenSaver.{method} error: {exc}")
            inv.return_dbus_error("org.freedesktop.DBus.Error.Failed", str(exc))
