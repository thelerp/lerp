"""Shell Unix-socket bridge, D-Bus Session/Request registration, and prompt lifecycle."""

from __future__ import annotations

import json
import socket
import time
from typing import Any

import gi

gi.require_version("Gio", "2.0")
gi.require_version("GLib", "2.0")
from gi.repository import GLib  # noqa: E402

from .stores import log, shell_socket_path


_PROMPT_TYPES = frozenset(("prompt", "remote_prompt", "appchooser_prompt"))


class ShellBridgeMixin:
    def _is_active_prompt(self, msg: dict[str, Any]) -> bool:
        req_id = msg.get("requestId")
        return (
            msg.get("type") in _PROMPT_TYPES
            and isinstance(req_id, str)
            and req_id in self.pending_prompts
        )

    def _connect_shell(self) -> bool:
        if self.sock is not None:
            return True
        path = shell_socket_path()
        if not path.exists():
            return False
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            s.setblocking(False)
            s.connect(str(path))
        except OSError:
            s.close()
            return False
        self.sock = s
        self.sock_buf = b""
        self.sock_watch_id = GLib.io_add_watch(
            s.fileno(),
            GLib.IOCondition.IN | GLib.IOCondition.HUP | GLib.IOCondition.ERR,
            self._on_shell_io,
        )
        log(f"connected to shell socket {path}")
        self._sync_to_shell()
        if self.sock is None:
            return False
        queued = self.queued_messages[:]
        self.queued_messages.clear()
        for idx, msg in enumerate(queued):
            is_prompt = msg.get("type") in _PROMPT_TYPES
            if is_prompt and not self._is_active_prompt(msg):
                continue
            if self._send_shell(msg, queue_if_offline=True, allow_reconnect=False):
                if is_prompt:
                    self.pending_prompts[msg["requestId"]]["sent"] = True
            else:
                for rest in queued[idx + 1 :]:
                    if rest.get("type") not in _PROMPT_TYPES or self._is_active_prompt(rest):
                        self._queue_shell_message(rest)
                return False
        return True

    def _ensure_shell_connected(self) -> bool:
        if self.sock is None:
            self._connect_shell()
        return True

    def _drop_shell(self) -> None:
        if self.sock_watch_id:
            GLib.source_remove(self.sock_watch_id)
            self.sock_watch_id = 0
        if self.sock is not None:
            try:
                self.sock.close()
            except OSError:
                pass
            self.sock = None
        self.sock_buf = b""

    def _queue_shell_message(self, payload: dict[str, Any]) -> None:
        if len(self.queued_messages) >= 128:
            self.queued_messages.pop(0)
        self.queued_messages.append(payload)

    def _send_shell(
        self,
        payload: dict[str, Any],
        queue_if_offline: bool = False,
        allow_reconnect: bool = True,
    ) -> bool:
        if self.sock is None and allow_reconnect:
            self._connect_shell()
        if self.sock is None:
            if queue_if_offline:
                self._queue_shell_message(payload)
            return False
        try:
            self.sock.sendall((json.dumps(payload, separators=(",", ":")) + "\n").encode("utf-8"))
            return True
        except OSError as exc:
            log(f"shell socket write failed: {exc}")
            self._drop_shell()
            if queue_if_offline:
                self._queue_shell_message(payload)
            return False

    def _on_shell_io(self, _fd: int, cond: GLib.IOCondition) -> bool:
        if cond & (GLib.IOCondition.HUP | GLib.IOCondition.ERR) or self.sock is None:
            self._drop_shell()
            return False
        try:
            chunk = self.sock.recv(65536)
        except BlockingIOError:
            return True
        except OSError:
            self._drop_shell()
            return False
        if not chunk:
            self._drop_shell()
            return False
        self.sock_buf += chunk
        while b"\n" in self.sock_buf:
            line, self.sock_buf = self.sock_buf.split(b"\n", 1)
            line = line.strip()
            if not line:
                continue
            try:
                self._handle_shell_message(json.loads(line.decode("utf-8")))
            except Exception as exc:
                log(f"bad JSON from shell: {exc}")
        return True

    def _handle_shell_message(self, msg: dict[str, Any]) -> None:
        kind = msg.get("type")
        if kind == "hello":
            self._sync_to_shell()
            for req_id, pend in list(self.pending_prompts.items()):
                if not pend.get("sent"):
                    self._dispatch_prompt(req_id, pend)
        elif kind == "event":
            self._emit_shortcut_event(
                str(msg.get("appId", "")),
                str(msg.get("shortcutId", "")),
                bool(msg.get("pressed", True)),
                int(msg.get("timestamp", int(time.monotonic() * 1000))),
            )
        elif kind == "prompt_result":
            triggers = msg.get("triggers")
            if isinstance(triggers, dict):
                self._finish_gs_prompt(str(msg.get("requestId", "")), bool(msg.get("accepted", False)), triggers)
        elif kind == "remote_result":
            self._finish_rd_prompt(
                str(msg.get("requestId", "")),
                bool(msg.get("accepted", False)),
                bool(msg.get("remember", True)),
            )
        elif kind == "appchooser_result":
            self._finish_ac_prompt(
                str(msg.get("requestId", "")),
                bool(msg.get("accepted", False)),
                str(msg.get("appId", "")),
                bool(msg.get("remember", False)),
            )

    def _register_session_obj(self, session_handle: str, kind: str) -> None:
        if session_handle in self.session_regs:
            return

        def on_call(_c, _s, _p, _i, method, _params, inv):
            if method == "Close":
                inv.return_value(None)
                self._close_session(session_handle, kind)

        def on_prop(_c, _s, _p, _i, prop):
            return GLib.Variant("u", 1) if prop == "version" else None

        self.session_regs[session_handle] = self.conn.register_object(
            session_handle, self.session_info, on_call, on_prop, None
        )

    def _register_request_obj(self, request_path: str, req_id: str) -> None:
        if request_path in self.request_regs:
            return

        def on_call(_c, _s, _p, _i, method, _params, inv):
            if method == "Close":
                inv.return_value(None)
                self._cancel_prompt(req_id, notify_shell=True)

        self.request_regs[request_path] = self.conn.register_object(
            request_path, self.request_info, on_call, None, None
        )

    def _unregister_request_obj(self, request_path: str | None) -> None:
        if request_path and request_path in self.request_regs:
            self.conn.unregister_object(self.request_regs.pop(request_path))

    def _close_session(self, session_handle: str, kind: str) -> None:
        if session_handle in self.session_regs:
            self.conn.unregister_object(self.session_regs.pop(session_handle))
        for req_id, pend in list(self.pending_prompts.items()):
            if pend.get("session_handle") == session_handle:
                self._cancel_prompt(req_id, notify_shell=True)
        if kind == "gs" and session_handle in self.gs_sessions:
            del self.gs_sessions[session_handle]
            self._sync_to_shell()
        elif kind == "rd" and session_handle in self.rd_sessions:
            del self.rd_sessions[session_handle]

    def _dispatch_prompt(self, req_id: str, pend: dict[str, Any]) -> None:
        if pend.get("kind") == "rd":
            self._send_rd_prompt_to_shell(req_id, pend)
        elif pend.get("kind") == "ac":
            self._send_ac_prompt_to_shell(req_id, pend)
        else:
            self._send_gs_prompt_to_shell(req_id, pend)

    def _timeout_unsent_prompt(self, req_id: str) -> bool:
        pend = self.pending_prompts.get(req_id)
        if pend and not pend.get("sent"):
            log(f"shell UI unavailable for prompt {req_id}; cancelling")
            self._cancel_prompt(req_id, notify_shell=False)
        return False

    def _cancel_prompt(self, req_id: str, notify_shell: bool) -> None:
        self.queued_messages = [
            m for m in self.queued_messages if m.get("requestId") != req_id
        ]
        pend = self.pending_prompts.pop(req_id, None)
        if not pend:
            return
        self._unregister_request_obj(pend.get("request_path"))
        if notify_shell:
            self._send_shell({"type": "close_prompt", "requestId": req_id})
        if pend.get("invocation") is not None:
            pend["invocation"].return_value(GLib.Variant("(ua{sv})", (1, {})))
