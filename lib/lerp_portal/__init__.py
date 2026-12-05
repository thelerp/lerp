"""Lerp XDG Desktop Portal backend (GlobalShortcuts, RemoteDesktop, Wallpaper, Background, AppChooser) and ScreenSaver fallback."""

from __future__ import annotations

import socket
from typing import Any

import gi

gi.require_version("Gio", "2.0")
gi.require_version("GLib", "2.0")
from gi.repository import Gio, GLib  # noqa: E402

from .app_chooser import AppChooserMixin
from .background import BackgroundMixin
from .dbus_xml import (
    AC_XML,
    BG_XML,
    BUS_NAME,
    GS_XML,
    OBJECT_PATH,
    RD_XML,
    REQUEST_XML,
    SCREENSAVER_BUS,
    SESSION_XML,
    WP_XML,
)
from .global_shortcuts import GlobalShortcutsMixin
from .remote_desktop import RemoteDesktopMixin
from .screensaver import ScreenSaverService
from .shell_bridge import ShellBridgeMixin
from .stores import RemoteGrantStore, ShortcutStore, config_dir, log
from .wallpaper import WallpaperMixin

__all__ = ["LerpPortalBackend", "ScreenSaverService", "main"]


class LerpPortalBackend(
    ShellBridgeMixin,
    GlobalShortcutsMixin,
    RemoteDesktopMixin,
    WallpaperMixin,
    BackgroundMixin,
    AppChooserMixin,
):
    def __init__(self, conn: Gio.DBusConnection) -> None:
        self.conn = conn
        self.store = ShortcutStore(config_dir() / "lerp" / "global-shortcuts.json")
        self.rd_grants = RemoteGrantStore(config_dir() / "lerp" / "remote-desktop.json")

        self.gs_sessions: dict[str, dict[str, Any]] = {}
        self.rd_sessions: dict[str, dict[str, Any]] = {}
        self.session_regs: dict[str, int] = {}
        self.request_regs: dict[str, int] = {}
        self.pending_prompts: dict[str, dict[str, Any]] = {}
        self.bound_chords: dict[str, str] = {}

        self.sock: socket.socket | None = None
        self.sock_watch_id = 0
        self.sock_buf = b""
        self.queued_messages: list[dict[str, Any]] = []

        self.session_info = Gio.DBusNodeInfo.new_for_xml(SESSION_XML).interfaces[0]
        self.request_info = Gio.DBusNodeInfo.new_for_xml(REQUEST_XML).interfaces[0]

        for xml, call_cb, prop_cb in (
            (GS_XML, self._on_gs_call, self._on_gs_get_prop),
            (RD_XML, self._on_rd_call, self._on_rd_get_prop),
            (WP_XML, self._on_wp_call, self._on_wp_get_prop),
            (BG_XML, self._on_bg_call, self._on_bg_get_prop),
            (AC_XML, self._on_ac_call, self._on_ac_get_prop),
        ):
            iface = Gio.DBusNodeInfo.new_for_xml(xml).interfaces[0]
            self.conn.register_object(OBJECT_PATH, iface, call_cb, prop_cb, None)

        self._connect_shell()
        GLib.timeout_add_seconds(1, self._ensure_shell_connected)


def main() -> int:
    loop = GLib.MainLoop()
    holder: dict[str, Any] = {}

    def on_portal_bus(conn: Gio.DBusConnection, _name: str) -> None:
        holder["portal"] = LerpPortalBackend(conn)

    def on_ss_bus(conn: Gio.DBusConnection, _name: str) -> None:
        holder["screensaver"] = ScreenSaverService(conn)

    def on_acquired(_conn: Gio.DBusConnection, name: str) -> None:
        log(f"acquired D-Bus name {name}")

    def on_portal_lost(_conn: Gio.DBusConnection, name: str) -> None:
        log(f"lost D-Bus name {name}; exiting")
        loop.quit()

    def on_ss_lost(_conn: Gio.DBusConnection, name: str) -> None:
        log(f"{name} already owned by another daemon")

    Gio.bus_own_name(
        Gio.BusType.SESSION,
        BUS_NAME,
        Gio.BusNameOwnerFlags.REPLACE | Gio.BusNameOwnerFlags.ALLOW_REPLACEMENT,
        on_portal_bus,
        on_acquired,
        on_portal_lost,
    )
    Gio.bus_own_name(
        Gio.BusType.SESSION,
        SCREENSAVER_BUS,
        Gio.BusNameOwnerFlags.NONE,
        on_ss_bus,
        on_acquired,
        on_ss_lost,
    )
    try:
        loop.run()
    except KeyboardInterrupt:
        pass
    return 0
