"""Runtime helpers, IPC utilities, and persistent JSON stores."""

from __future__ import annotations

import configparser
import json
import os
import shutil
import socket
import sys
import uuid
from collections import deque
from collections.abc import Callable
from pathlib import Path
from typing import Any

import gi

gi.require_version("Gio", "2.0")
gi.require_version("GLib", "2.0")
from gi.repository import Gio, GLib  # noqa: E402


def log(msg: str) -> None:
    sys.stderr.write(f"[lerp-portal] {msg}\n")
    sys.stderr.flush()


def runtime_dir() -> Path:
    xdg_runtime = os.environ.get("XDG_RUNTIME_DIR")
    if xdg_runtime:
        return Path(xdg_runtime)
    cache_home = Path(os.environ.get("XDG_CACHE_HOME") or (Path.home() / ".cache"))
    fallback = cache_home / "lerp" / "runtime"
    fallback.mkdir(parents=True, exist_ok=True)
    os.chmod(fallback, 0o700)
    return fallback


def config_dir() -> Path:
    return Path(os.environ.get("XDG_CONFIG_HOME") or (Path.home() / ".config"))


def shell_socket_path() -> Path:
    return runtime_dir() / "lerp-globalshortcuts.sock"


def run_async(
    argv: list[str],
    timeout_ms: int = 2000,
    on_done: Callable[[int], None] | None = None,
) -> None:
    flags = Gio.SubprocessFlags.STDOUT_SILENCE | Gio.SubprocessFlags.STDERR_SILENCE
    try:
        proc = Gio.Subprocess.new(argv, flags)
    except Exception as exc:
        log(f"{argv[0]} failed to spawn: {exc}")
        if on_done is not None:
            on_done(1)
        return

    done = False
    timer_id = 0

    def finish(rc: int) -> None:
        nonlocal done, timer_id
        if done:
            return
        done = True
        if timer_id:
            GLib.source_remove(timer_id)
            timer_id = 0
        if on_done is not None:
            try:
                on_done(rc)
            except Exception as exc:
                log(f"{argv[0]} callback error: {exc}")

    def on_wait(source: Gio.Subprocess, res: Gio.AsyncResult) -> None:
        try:
            source.wait_finish(res)
            rc = source.get_exit_status() if source.get_if_exited() else 1
        except Exception as exc:
            log(f"{argv[0]} wait error: {exc}")
            rc = 1
        finish(rc)

    def on_timeout() -> bool:
        nonlocal timer_id
        timer_id = 0
        if not done:
            log(f"{argv[0]} timed out after {timeout_ms}ms")
            proc.force_exit()
            finish(124)
        return False

    if timeout_ms > 0:
        timer_id = GLib.timeout_add(timeout_ms, on_timeout)
    proc.wait_async(None, on_wait)


def spawn_quiet(argv: list[str]) -> None:
    run_async(argv, timeout_ms=0)


def write_json_atomic(path: Path, data: dict[str, Any]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(".json.tmp")
    tmp.write_text(json.dumps(data, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    os.replace(tmp, path)


def resolve_app_info(app_id: str) -> tuple[str, str]:
    clean = (app_id or "").strip()
    if not clean:
        return "An application", ""

    data_home = Path(os.environ.get("XDG_DATA_HOME") or (Path.home() / ".local" / "share"))
    dirs = [
        data_home / "applications",
        Path.home() / ".local" / "share" / "flatpak" / "exports" / "share" / "applications",
        Path("/var/lib/flatpak/exports/share/applications"),
        Path("/usr/local/share/applications"),
        Path("/usr/share/applications"),
    ]
    names = [f"{clean}.desktop", f"{clean.lower()}.desktop"]
    if "." in clean:
        tail = clean.rsplit(".", 1)[-1]
        names.extend([f"{tail}.desktop", f"{tail.lower()}.desktop"])

    for d in dirs:
        if not d.is_dir():
            continue
        for fname in names:
            p = d / fname
            if not p.is_file():
                continue
            cp = configparser.ConfigParser(interpolation=None)
            try:
                cp.read(p, encoding="utf-8")
                sec = cp["Desktop Entry"]
                title = sec.get("Name", "").strip()
                if title:
                    return title, sec.get("Icon", "").strip()
            except Exception:
                continue

    fallback = (clean.rsplit(".", 1)[-1] if "." in clean else clean).replace("-", " ").replace("_", " ").strip()
    return (fallback[:1].upper() + fallback[1:]) if fallback else clean, ""


def hypr_request(cmd: str) -> str:
    sig = os.environ.get("HYPRLAND_INSTANCE_SIGNATURE")
    if not sig:
        hypr_dir = runtime_dir() / "hypr"
        if hypr_dir.is_dir():
            for child in sorted(hypr_dir.iterdir()):
                if (child / ".socket.sock").exists():
                    sig = child.name
                    break
    if not sig:
        return ""
    sock_path = runtime_dir() / "hypr" / sig / ".socket.sock"
    if not sock_path.exists():
        return ""
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
            s.settimeout(2.0)
            s.connect(str(sock_path))
            s.sendall(cmd.encode("utf-8"))
            chunks = []
            while chunk := s.recv(4096):
                chunks.append(chunk)
            return b"".join(chunks).decode("utf-8", errors="replace").strip()
    except OSError as exc:
        log(f"hypr IPC error ({cmd}): {exc}")
        return ""


_wtype_queue: deque[list[str]] = deque(maxlen=64)
_wtype_busy: bool = False


def _drain_wtype() -> None:
    global _wtype_busy
    if _wtype_busy or not _wtype_queue:
        return
    _wtype_busy = True
    argv = _wtype_queue.popleft()

    def _after(_rc: int) -> None:
        global _wtype_busy
        _wtype_busy = False
        _drain_wtype()

    run_async(argv, timeout_ms=1500, on_done=_after)


def wtype_inject(held_mods: set[str], xkb_key: str | None = None, text: str | None = None) -> None:
    if not shutil.which("wtype"):
        log("wtype not installed; skipping RemoteDesktop key event")
        return
    argv = ["wtype"]
    mods = [m for m in ("ctrl", "alt", "shift", "logo") if m in held_mods]
    for m in mods:
        argv.extend(["-M", m])
    if xkb_key:
        argv.extend(["-k", xkb_key])
    elif text is not None:
        argv.extend(["--", text])
    else:
        return
    for m in reversed(mods):
        argv.extend(["-m", m])
    _wtype_queue.append(argv)
    _drain_wtype()


class ShortcutStore:
    def __init__(self, path: Path) -> None:
        self.path = path
        self.apps: dict[str, dict[str, dict[str, str]]] = {}
        self.load()

    def load(self) -> None:
        if not self.path.is_file():
            self.apps = {}
            return
        try:
            apps = json.loads(self.path.read_text(encoding="utf-8")).get("apps", {})
            self.apps = apps if isinstance(apps, dict) else {}
        except Exception as exc:
            log(f"failed loading {self.path}: {exc}")
            self.apps = {}

    def save(self) -> None:
        write_json_atomic(self.path, {"version": 1, "apps": self.apps})

    def get_app(self, app_id: str) -> dict[str, dict[str, str]]:
        return dict(self.apps.get(app_id, {}))

    def set_app_shortcut(self, app_id: str, shortcut_id: str, description: str, trigger: str) -> None:
        self.apps.setdefault(app_id, {})[shortcut_id] = {"description": description, "trigger": trigger}

    def replace_app(self, app_id: str, shortcuts: dict[str, dict[str, str]]) -> None:
        self.apps[app_id] = {
            sid: {"description": str(info.get("description") or sid), "trigger": str(info.get("trigger") or "")}
            for sid, info in shortcuts.items()
        }


class RemoteGrantStore:
    def __init__(self, path: Path) -> None:
        self.path = path
        self.tokens: dict[str, dict[str, Any]] = {}
        self.load()

    def load(self) -> None:
        if not self.path.is_file():
            self.tokens = {}
            return
        try:
            toks = json.loads(self.path.read_text(encoding="utf-8")).get("tokens", {})
            self.tokens = toks if isinstance(toks, dict) else {}
        except Exception:
            self.tokens = {}

    def save(self) -> None:
        write_json_atomic(self.path, {"version": 1, "tokens": self.tokens})

    def lookup(self, token: str, app_id: str) -> int:
        rec = self.tokens.get(token) if token else None
        return int(rec.get("devices", 0)) if rec and rec.get("app_id") == app_id else 0

    def create(self, app_id: str, devices: int) -> str:
        token = uuid.uuid4().hex
        self.tokens[token] = {"app_id": app_id, "devices": int(devices)}
        self.save()
        return token
