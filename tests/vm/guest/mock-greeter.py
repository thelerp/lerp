#!/usr/bin/env python3
"""Minimal headless greetd IPC client for automated KVM session testing.

Waits for /var/lib/lerp-vm-test/next-job.json, authenticates `testuser`
against real greetlerp over $GREETD_SOCK, and calls start_session.
"""

import json
import os
import signal
import socket
import struct
import sys
import time

STATE_DIR = "/var/lib/lerp-vm-test"
JOB_FILE = os.path.join(STATE_DIR, "next-job.json")
LOG_FILE = os.path.join(STATE_DIR, "greeter.log")

STOP = False


def handle_sig(signum, _frame):
    global STOP
    STOP = True


signal.signal(signal.SIGTERM, handle_sig)
signal.signal(signal.SIGINT, handle_sig)


def log(msg: str) -> None:
    try:
        with open(LOG_FILE, "a", encoding="utf-8") as f:
            f.write(f"[{time.strftime('%H:%M:%S')}] pid={os.getpid()} {msg}\n")
    except OSError:
        pass


def send_req(sock: socket.socket, payload: dict) -> dict:
    raw = json.dumps(payload).encode("utf-8")
    sock.sendall(struct.pack("=I", len(raw)) + raw)
    hdr = b""
    while len(hdr) < 4:
        chunk = sock.recv(4 - len(hdr))
        if not chunk:
            raise RuntimeError("EOF reading greetd response header")
        hdr += chunk
    (length,) = struct.unpack("=I", hdr)
    body = b""
    while len(body) < length:
        chunk = sock.recv(length - len(body))
        if not chunk:
            raise RuntimeError("EOF reading greetd response body")
        body += chunk
    return json.loads(body.decode("utf-8"))


def main() -> int:
    sock_path = os.environ.get("GREETD_SOCK")
    if not sock_path:
        log("ERROR: GREETD_SOCK not set")
        return 1

    log(f"greeter ready on {sock_path} VT={os.environ.get('XDG_VTNR', '?')}")

    while not STOP:
        if not os.path.exists(JOB_FILE):
            time.sleep(0.2)
            continue

        claim_file = f"{JOB_FILE}.claimed.{os.getpid()}"
        try:
            os.rename(JOB_FILE, claim_file)
        except OSError:
            time.sleep(0.1)
            continue

        with open(claim_file, "r", encoding="utf-8") as f:
            job = json.load(f)
        try:
            os.remove(claim_file)
        except OSError:
            pass

        name = job.get("name", "unnamed")
        user = job.get("user", "testuser")
        password = job.get("password", "testpass")
        cmd = job["cmd"]
        env = job.get("env", [])
        keep_alive = bool(job.get("keep_alive_for_seamless", False))

        log(f"starting job={name} user={user} cmd={cmd} keep_alive={keep_alive}")
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
            s.connect(sock_path)
            r = send_req(s, {"type": "create_session", "username": user})
            log(f"create_session -> {r}")
            while r.get("type") == "auth_message":
                mtype = r.get("auth_message_type")
                resp = password if mtype in ("secret", "visible") else None
                payload = {"type": "post_auth_message_response"}
                if resp is not None:
                    payload["response"] = resp
                r = send_req(s, payload)
                log(f"post_auth_message_response -> {r}")
            if r.get("type") != "success":
                log(f"auth failed: {r}")
                send_req(s, {"type": "cancel_session"})
                continue

            r = send_req(s, {"type": "start_session", "cmd": cmd, "env": env})
            log(f"start_session -> {r}")
            if r.get("type") != "success":
                send_req(s, {"type": "cancel_session"})
                continue

        if keep_alive:
            # Seamless 2-VT handover keeps the greeter compositor alive until
            # the user compositor writes GREETD_SEAMLESS_READY_FD and greetd
            # sends SIGTERM to retire us.
            deadline = time.time() + 45.0
            while not STOP and time.time() < deadline:
                time.sleep(0.1)
            log(f"seamless greeter exiting stop={STOP}")
            return 0
        else:
            log("single-VT greeter exiting cleanly for handoff")
            return 0

    log("greeter exiting on signal")
    return 0


if __name__ == "__main__":
    sys.exit(main())
