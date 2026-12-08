"""Background portal implementation (autostart management)."""

from __future__ import annotations

import re

import gi

gi.require_version("Gio", "2.0")
gi.require_version("GLib", "2.0")
from gi.repository import GLib  # noqa: E402

from .stores import config_dir, log, resolve_app_info

_DESKTOP_EXEC_RESERVED = frozenset(' \t\r\n"\'\\><~|&;$*?()#`')


def escape_desktop_exec_arg(arg: str) -> str:
    # Quote per Freedesktop Desktop Entry Exec spec and strip NUL/CR/LF to prevent key injection.
    s = arg.replace("\x00", "").replace("\r", "").replace("\n", "")
    s = s.replace("%", "%%")
    if s == "" or any(ch in _DESKTOP_EXEC_RESERVED for ch in s):
        s = (
            s.replace("\\", "\\\\")
            .replace('"', '\\"')
            .replace("$", "\\$")
            .replace("`", "\\`")
        )
        s = f'"{s}"'
    return s.replace("\\", "\\\\")


class BackgroundMixin:
    def _on_bg_get_prop(self, _c, _s, _p, _i, prop: str) -> GLib.Variant | None:
        return GLib.Variant("u", 1) if prop == "version" else None

    def _on_bg_call(self, _c, _s, _p, _i, method, params, inv) -> None:
        try:
            if method == "GetAppState":
                inv.return_value(GLib.Variant("(a{sv})", ({},)))
            elif method == "NotifyBackground":
                inv.return_value(GLib.Variant("(ua{sv})", (0, {"result": GLib.Variant("u", 1)})))
            elif method == "EnableAutostart":
                app_id, enable, commandline, _flags = params.unpack()
                raw_id = str(app_id or "")
                if any(ch in raw_id for ch in ("\r", "\n", "\x00")):
                    inv.return_value(GLib.Variant("(b)", (False,)))
                    return
                clean_id = re.sub(r"[^A-Za-z0-9._-]+", "_", raw_id).strip("_")
                if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*", clean_id) or ".." in clean_id:
                    inv.return_value(GLib.Variant("(b)", (False,)))
                    return
                autostart_dir = config_dir() / "autostart"
                desktop_file = autostart_dir / f"{clean_id}.desktop"
                if enable:
                    args = [str(a) for a in (commandline or [])]
                    if any(any(ch in a for ch in ("\r", "\n", "\x00")) for a in args):
                        inv.return_value(GLib.Variant("(b)", (False,)))
                        return
                    autostart_dir.mkdir(parents=True, exist_ok=True)
                    cmd_str = " ".join(escape_desktop_exec_arg(a) for a in args) if args else clean_id
                    app_name, icon = resolve_app_info(clean_id)
                    app_name = re.sub(r"[\r\n\x00]+", " ", app_name).strip() or clean_id
                    icon = re.sub(r"[\r\n\x00]+", "", icon).strip()
                    lines = ["[Desktop Entry]", "Type=Application", f"Name={app_name}", f"Exec={cmd_str}", "X-GNOME-Autostart-enabled=true"]
                    if icon:
                        lines.append(f"Icon={icon}")
                    desktop_file.write_text("\n".join(lines) + "\n", encoding="utf-8")
                    inv.return_value(GLib.Variant("(b)", (True,)))
                else:
                    try:
                        desktop_file.unlink(missing_ok=True)
                    except OSError:
                        pass
                    inv.return_value(GLib.Variant("(b)", (False,)))
            else:
                inv.return_dbus_error("org.freedesktop.DBus.Error.UnknownMethod", method)
        except Exception as exc:
            log(f"Background.{method} error: {exc}")
            inv.return_dbus_error("org.freedesktop.portal.Error.Failed", str(exc))
