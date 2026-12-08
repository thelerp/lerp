"""Fallback org.freedesktop.ScreenSaver D-Bus service backed by logind and LerpLock."""

from __future__ import annotations

import os
import shutil
import socket
import time
from typing import Any

import gi

gi.require_version("Gio", "2.0")
gi.require_version("GLib", "2.0")
from gi.repository import Gio, GLib  # noqa: E402

from .dbus_xml import SS_XML
from .stores import candidate_hypr_sockets, config_dir, hypr_request, log, run_async, runtime_dir


def _close_fd(fd: Any) -> None:
    if isinstance(fd, int) and fd >= 0:
        try:
            os.close(fd)
        except OSError:
            pass


def _steal_inhibit_fd(conn: Any, res: Any, label: str) -> int | None:
    try:
        variant, fd_list = conn.call_with_unix_fd_list_finish(res)
        if fd_list is None:
            return None
        idx = int(variant.unpack()[0])
        fds = fd_list.steal_fds()
        fd = fds[idx] if 0 <= idx < len(fds) else None
        for i, extra in enumerate(fds):
            if i != idx:
                _close_fd(extra)
        return fd if isinstance(fd, int) and fd >= 0 else None
    except Exception as exc:
        log(f"logind {label} Inhibit finish failed: {exc}")
        return None


def _is_lock_active(timeout: float = 0.15) -> bool:
    status = hypr_request("locked", timeout=timeout)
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
    SLEEP_LOCK_TIMEOUT_MS = 4000
    SLEEP_LOCK_POLL_MS = 50
    CACHE_TTL_SEC = 0.25
    MAX_INHIBITORS_PER_SENDER = 32
    MAX_INHIBITORS_TOTAL = 256

    def __init__(self, conn: Gio.DBusConnection, sys_bus: Any = None) -> None:
        self.conn = conn
        self.next_cookie = 1
        self.inhibitors: dict[int, dict[str, Any]] = {}
        self._sleep_inhibit_fd: int | None = None
        self._sleep_inhibit_pending = False
        self._sleep_lock_in_flight = False
        self._sleep_gen = 0
        self._sleep_lock_wait_cb: Any = None
        self._prepare_for_sleep_sub: int | None = None
        self._lock_active = False
        self._lock_active_ts = 0.0
        self._active_since: float | None = None
        self._s2_sock: socket.socket | None = None
        self._s2_watch_id = 0
        self._s2_buf = b""
        self._s2_has_state = False
        if sys_bus is not None:
            self.sys_bus = sys_bus
        else:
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

        if self.sys_bus is not None:
            try:
                self._prepare_for_sleep_sub = self.sys_bus.signal_subscribe(
                    "org.freedesktop.login1",
                    "org.freedesktop.login1.Manager",
                    "PrepareForSleep",
                    "/org/freedesktop/login1",
                    None,
                    Gio.DBusSignalFlags.NONE,
                    self._on_prepare_for_sleep,
                )
                self._acquire_sleep_inhibit()
            except Exception as exc:
                log(f"logind PrepareForSleep setup failed: {exc}")

        self._connect_hypr_socket2()
        GLib.timeout_add_seconds(5, self._ensure_socket2_connected)

    def _connect_hypr_socket2(self) -> bool:
        if self._s2_sock is not None:
            return True
        for sock_path in candidate_hypr_sockets(".socket2.sock"):
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            try:
                s.setblocking(False)
                s.connect(str(sock_path))
            except OSError:
                s.close()
                continue
            self._s2_sock = s
            self._s2_buf = b""
            self._s2_watch_id = GLib.io_add_watch(
                s.fileno(),
                GLib.IOCondition.IN | GLib.IOCondition.HUP | GLib.IOCondition.ERR,
                self._on_s2_io,
            )
            return True
        return False

    def _ensure_socket2_connected(self) -> bool:
        if self._s2_sock is None:
            self._connect_hypr_socket2()
        return True

    def _drop_hypr_socket2(self) -> None:
        if self._s2_watch_id:
            GLib.source_remove(self._s2_watch_id)
            self._s2_watch_id = 0
        if self._s2_sock is not None:
            try:
                self._s2_sock.close()
            except OSError:
                pass
            self._s2_sock = None
        self._s2_buf = b""
        self._s2_has_state = False

    def _on_s2_io(self, _fd: int, cond: GLib.IOCondition) -> bool:
        if cond & (GLib.IOCondition.HUP | GLib.IOCondition.ERR) or self._s2_sock is None:
            self._drop_hypr_socket2()
            return False
        try:
            chunk = self._s2_sock.recv(16384)
        except BlockingIOError:
            return True
        except OSError:
            self._drop_hypr_socket2()
            return False
        if not chunk:
            self._drop_hypr_socket2()
            return False
        self._s2_buf += chunk
        while b"\n" in self._s2_buf:
            line, self._s2_buf = self._s2_buf.split(b"\n", 1)
            text = line.decode("utf-8", errors="ignore").strip()
            if ">>" not in text:
                continue
            event, data = text.split(">>", 1)
            if event in ("sessionlock", "locked", "lock"):
                val = data.strip().lower()
                if val in ("1", "true"):
                    self._s2_has_state = True
                    self._set_lock_active(True)
                elif val in ("0", "false"):
                    self._s2_has_state = True
                    self._set_lock_active(False)
        return True

    def _emit_active_changed(self, active: bool) -> None:
        if not hasattr(self.conn, "emit_signal"):
            return
        for path in ("/org/freedesktop/ScreenSaver", "/ScreenSaver"):
            try:
                self.conn.emit_signal(
                    None,
                    path,
                    "org.freedesktop.ScreenSaver",
                    "ActiveChanged",
                    GLib.Variant("(b)", (active,)),
                )
            except Exception as exc:
                log(f"ScreenSaver ActiveChanged emit failed ({path}): {exc}")

    def _set_lock_active(self, active: bool) -> None:
        now = time.monotonic()
        self._lock_active_ts = now
        if active != self._lock_active:
            self._lock_active = active
            self._active_since = now if active else None
            self._emit_active_changed(active)
        if active and self._sleep_lock_wait_cb is not None:
            cb = self._sleep_lock_wait_cb
            self._sleep_lock_wait_cb = None
            cb(0)

    def _get_lock_active(self) -> bool:
        now = time.monotonic()
        if (self._s2_sock is not None and self._s2_has_state) or (
            self._lock_active_ts > 0.0 and (now - self._lock_active_ts) < self.CACHE_TTL_SEC
        ):
            return self._lock_active
        self._set_lock_active(_is_lock_active(timeout=0.15))
        return self._lock_active

    def _acquire_sleep_inhibit(self) -> None:
        if self.sys_bus is None or self._sleep_inhibit_fd is not None or self._sleep_inhibit_pending:
            return
        self._sleep_inhibit_pending = True
        try:
            self.sys_bus.call_with_unix_fd_list(
                "org.freedesktop.login1",
                "/org/freedesktop/login1",
                "org.freedesktop.login1.Manager",
                "Inhibit",
                GLib.Variant("(ssss)", ("sleep", "Lerp", "Lock screen before suspend", "delay")),
                GLib.VariantType("(h)"),
                Gio.DBusCallFlags.NONE,
                3000,
                None,
                None,
                self._on_sleep_inhibit_ready,
            )
        except Exception as exc:
            self._sleep_inhibit_pending = False
            log(f"logind sleep delay Inhibit failed: {exc}")

    def _on_sleep_inhibit_ready(self, conn: Any, res: Any) -> None:
        self._sleep_inhibit_pending = False
        fd = _steal_inhibit_fd(conn, res, "sleep delay")
        if fd is None:
            return
        if self._sleep_lock_in_flight:
            # Sleep already began before the inhibitor arrived; wait until resume.
            _close_fd(fd)
            return
        self._release_sleep_inhibit()
        self._sleep_inhibit_fd = fd

    def _release_sleep_inhibit(self) -> None:
        fd = self._sleep_inhibit_fd
        self._sleep_inhibit_fd = None
        _close_fd(fd)

    def _lock_before_sleep(self, gen: int) -> None:
        done = False

        def _finish(rc: int) -> None:
            nonlocal done
            if done or gen != self._sleep_gen:
                return
            done = True
            self._sleep_lock_wait_cb = None
            self._sleep_lock_in_flight = False
            if rc == 0:
                self._set_lock_active(True)
            self._release_sleep_inhibit()

        script = config_dir() / "quickshell" / "LerpLock" / "lock-via-ipc.sh"
        if script.is_file():
            run_async(["sh", str(script), "--wait"], timeout_ms=self.SLEEP_LOCK_TIMEOUT_MS, on_done=_finish)
            return

        def _is_locked_now() -> bool:
            return (self._s2_has_state and self._lock_active) or _is_lock_active(timeout=0.1)

        # Fallback without lock-via-ipc.sh: lock and hold the sleep delay until active or timeout.
        if _is_locked_now():
            _finish(0)
            return

        if hypr_request("dispatch locksession", timeout=0.25) != "ok" and shutil.which("qs"):
            run_async(["qs", "-c", "LerpLock"], timeout_ms=0)

        deadline = time.monotonic() + (self.SLEEP_LOCK_TIMEOUT_MS / 1000.0)
        self._sleep_lock_wait_cb = _finish

        def _poll_locked() -> bool:
            if done or gen != self._sleep_gen:
                return False
            if _is_locked_now():
                _finish(0)
                return False
            if time.monotonic() >= deadline:
                log("fallback sleep lock timed out before lock surface activated")
                _finish(1)
                return False
            return True

        GLib.timeout_add(self.SLEEP_LOCK_POLL_MS, _poll_locked)

    def _wake_displays(self) -> None:
        if shutil.which("hyprctl"):
            run_async(["hyprctl", "dispatch", 'hl.dsp.dpms({ action = "on" })'], timeout_ms=2000)

    def _on_prepare_for_sleep(self, _conn, _sender, _path, _iface, _sig, params) -> None:
        active = bool(params.unpack()[0])
        if active:
            if self._sleep_lock_in_flight:
                return
            self._sleep_gen += 1
            self._sleep_lock_in_flight = True
            self._lock_before_sleep(self._sleep_gen)
        else:
            self._sleep_gen += 1
            self._sleep_lock_wait_cb = None
            self._sleep_lock_in_flight = False
            self._release_sleep_inhibit()
            self._acquire_sleep_inhibit()
            self._wake_displays()

    def _on_name_owner_changed(self, _conn, _sender, _path, _iface, _sig, params) -> None:
        name, _old, new = params.unpack()
        if new:
            return
        for cookie, info in list(self.inhibitors.items()):
            if info["sender"] == name:
                self._release_cookie(cookie)

    def _acquire_idle_fd_async(self, cookie: int, app: str, reason: str) -> None:
        if self.sys_bus is None:
            return
        try:
            self.sys_bus.call_with_unix_fd_list(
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
                self._on_idle_inhibit_ready,
                cookie,
            )
        except Exception as exc:
            log(f"logind Inhibit failed: {exc}")

    def _on_idle_inhibit_ready(self, conn: Any, res: Any, cookie: int) -> None:
        fd = _steal_inhibit_fd(conn, res, "idle")
        if fd is None:
            return
        info = self.inhibitors.get(cookie)
        if info is None:
            # Cookie was already released or sender vanished before logind replied.
            _close_fd(fd)
            return
        old_fd = info.get("fd")
        info["fd"] = fd
        _close_fd(old_fd)

    def _release_cookie(self, cookie: int) -> None:
        info = self.inhibitors.pop(cookie, None)
        _close_fd(info.get("fd") if info else None)

    def _trigger_lock(self) -> None:
        if hypr_request("dispatch locksession", timeout=0.25) == "ok":
            self._set_lock_active(True)
            return
        script = config_dir() / "quickshell" / "LerpLock" / "lock-via-ipc.sh"
        if script.is_file():
            run_async(["sh", str(script)], timeout_ms=0, on_done=lambda rc: self._set_lock_active(True) if rc == 0 else None)
        elif shutil.which("qs"):
            self._set_lock_active(True)
            run_async(["qs", "-c", "LerpLock"], timeout_ms=0, on_done=lambda _rc: self._set_lock_active(False))

    def _on_call(self, _conn, sender, _path, _iface, method, params, inv) -> None:
        try:
            if method == "Inhibit":
                if len(self.inhibitors) >= self.MAX_INHIBITORS_TOTAL:
                    inv.return_dbus_error(
                        "org.freedesktop.DBus.Error.LimitsExceeded",
                        "Maximum total ScreenSaver inhibitors reached",
                    )
                    return
                sender_count = sum(1 for info in self.inhibitors.values() if info["sender"] == sender)
                if sender_count >= self.MAX_INHIBITORS_PER_SENDER:
                    inv.return_dbus_error(
                        "org.freedesktop.DBus.Error.LimitsExceeded",
                        "Maximum ScreenSaver inhibitors per sender reached",
                    )
                    return
                app, reason = params.unpack()
                cookie = self.next_cookie
                self.next_cookie += 1
                self.inhibitors[cookie] = {"sender": sender, "fd": None}
                self._acquire_idle_fd_async(cookie, app, reason)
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
                inv.return_value(GLib.Variant("(b)", (self._get_lock_active(),)))
            elif method == "GetActiveTime":
                active = self._get_lock_active()
                secs = int(max(0, time.monotonic() - self._active_since)) if (active and self._active_since is not None) else 0
                inv.return_value(GLib.Variant("(u)", (secs,)))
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
