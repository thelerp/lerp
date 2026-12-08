#!/bin/sh
# Unit tests for lib/lerp_portal (stores, shell_bridge, background, wallpaper,
# screensaver, remote_desktop, global_shortcuts, dbus_xml) and AUR lerp-user-setup.
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/lerp-portal-test.XXXXXX")
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

if python3 -c 'import gi; gi.require_version("Gio", "2.0"); gi.require_version("GLib", "2.0")' 2>/dev/null; then
    python3 - "$ROOT" "$TMP" <<'PY'
import json
import os
import pathlib
import socket
import stat
import sys
import threading
import time
import gi

gi.require_version("Gio", "2.0")
gi.require_version("GLib", "2.0")
from gi.repository import Gio, GLib

root = pathlib.Path(sys.argv[1])
tmp = pathlib.Path(sys.argv[2])
sys.path.insert(0, str(root / "lib"))

from lerp_portal import LerpPortalBackend
from lerp_portal.background import escape_desktop_exec_arg
from lerp_portal.dbus_xml import SESSION_XML
from lerp_portal.screensaver import ScreenSaverService
from lerp_portal.stores import RemoteGrantStore, hypr_request

cfg = tmp / "config"
rt = tmp / "runtime"
cfg.mkdir(parents=True, exist_ok=True)
rt.mkdir(parents=True, exist_ok=True)
rt.chmod(0o700)
os.environ["XDG_CONFIG_HOME"] = str(cfg)
os.environ["XDG_RUNTIME_DIR"] = str(rt)


class FakeInvocation:
    def __init__(self):
        self.value = None
        self.error = None

    def return_value(self, val):
        self.value = val

    def return_dbus_error(self, name, msg):
        self.error = (name, msg)


class FakeBus:
    def __init__(self):
        self.next_reg = 1
        self.signals = []

    def register_object(self, *_args):
        r = self.next_reg
        self.next_reg += 1
        return r

    def unregister_object(self, _reg):
        return True

    def signal_subscribe(self, *_args):
        return 1

    def emit_signal(self, dest, path, iface, name, params):
        self.signals.append((dest, path, iface, name, params.unpack()))


# 1. stores.py: stale HYPRLAND_INSTANCE_SIGNATURE falls back to newest live socket.
hypr_root = rt / "hypr"
dead_dir = hypr_root / "stale-sig"
old_dir = hypr_root / "older-sig"
new_dir = hypr_root / "newer-sig"
for d in (dead_dir, old_dir, new_dir):
    d.mkdir(parents=True, exist_ok=True)

# Create a dead socket file (bound then closed).
dead_sock_path = dead_dir / ".socket.sock"
s_dead = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s_dead.bind(str(dead_sock_path))
s_dead.close()

def serve_once(sock_path: pathlib.Path, reply: bytes):
    srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    srv.bind(str(sock_path))
    srv.listen(2)
    srv.settimeout(3.0)
    def _run():
        try:
            conn, _ = srv.accept()
            with conn:
                conn.recv(1024)
                conn.sendall(reply)
        except OSError:
            pass
        finally:
            srv.close()
    t = threading.Thread(target=_run, daemon=True)
    t.start()
    return t

t_old = serve_once(old_dir / ".socket.sock", b"from-old")
time.sleep(0.02)
t_new = serve_once(new_dir / ".socket.sock", b"from-new")

os.environ["HYPRLAND_INSTANCE_SIGNATURE"] = "stale-sig"
assert hypr_request("version", timeout=0.5) == "from-new", "expected fallback to newest live socket"
os.environ["HYPRLAND_INSTANCE_SIGNATURE"] = "nonexistent-sig"
# newer-sig server already finished, so older-sig is the live fallback now.
t_old_resp = hypr_request("version", timeout=0.5)
assert t_old_resp == "from-old", f"expected fallback to older live socket, got {t_old_resp!r}"
t_old.join(timeout=1.0)
t_new.join(timeout=1.0)

# 2. stores.py: RemoteGrantStore writes 0600 atomically.
grant_path = cfg / "lerp" / "remote-desktop.json"
grants = RemoteGrantStore(grant_path)
tok = grants.create("org.example.App", 1)
assert grants.lookup(tok, "org.example.App") == 1
mode = stat.S_IMODE(grant_path.stat().st_mode)
assert mode == 0o600, f"expected 0600 on remote-desktop.json, got {oct(mode)}"

# 3. background.py: Freedesktop Desktop Entry Exec= quoting round-trips via GLib.
sample_argv = [
    "/usr/bin/my app",
    'arg with "quotes" $var `cmd` \\slash',
    "it's 100% ok",
    "",
    "--plain=1",
]
exec_str = " ".join(escape_desktop_exec_arg(a) for a in sample_argv)
desktop_txt = f"[Desktop Entry]\nType=Application\nName=Test\nExec={exec_str}\n"
kf = GLib.KeyFile()
kf.load_from_data(desktop_txt, len(desktop_txt.encode()), GLib.KeyFileFlags.NONE)
raw_exec = kf.get_string("Desktop Entry", "Exec")
ok, parsed_argv = GLib.shell_parse_argv(raw_exec)
assert ok and [a.replace("%%", "%") for a in parsed_argv] == sample_argv, (
    f"Exec roundtrip mismatch: {parsed_argv!r} vs {sample_argv!r}"
)

# Also verify EnableAutostart writes a valid .desktop file without shlex single quotes.
bus = FakeBus()
backend = LerpPortalBackend(bus)
inv = FakeInvocation()
backend._on_bg_call(
    bus, ":1.1", "/org/freedesktop/portal/desktop", "org.freedesktop.impl.portal.Background",
    "EnableAutostart",
    GLib.Variant("(sbasu)", ("com.example.Demo", True, ["/usr/bin/demo", "a 'b' $c"], 0)),
    inv,
)
assert inv.value.unpack() == (True,)
df = cfg / "autostart" / "com.example.Demo.desktop"
kf2 = GLib.KeyFile()
kf2.load_from_file(str(df), GLib.KeyFileFlags.NONE)
ok2, parsed2 = GLib.shell_parse_argv(kf2.get_string("Desktop Entry", "Exec"))
assert ok2 and parsed2 == ["/usr/bin/demo", "a 'b' $c"]

# 4. shell_bridge.py: queued prompt flushed on _connect_shell sets sent=True
#    so "hello" does not deliver twice and _timeout_unsent_prompt does not cancel it.
# Queue a RemoteDesktop prompt while shell is disconnected (socket absent).
inv_create = FakeInvocation()
backend._on_rd_call(
    bus, ":1.1", "/org/freedesktop/portal/desktop", "org.freedesktop.impl.portal.RemoteDesktop",
    "CreateSession", GLib.Variant("(oosa{sv})", ("/req/1", "/sess/rd1", "com.example.RD", {})), inv_create
)
inv_start = FakeInvocation()
backend._on_rd_call(
    bus, ":1.1", "/org/freedesktop/portal/desktop", "org.freedesktop.impl.portal.RemoteDesktop",
    "Start", GLib.Variant("(oossa{sv})", ("/req/2", "/sess/rd1", "com.example.RD", "", {})), inv_start
)
assert len(backend.pending_prompts) == 1
req_id = next(iter(backend.pending_prompts))
assert backend.pending_prompts[req_id]["sent"] is False
assert len(backend.queued_messages) == 1

shell_sock_path = rt / "lerp-globalshortcuts.sock"
srv_shell = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
srv_shell.bind(str(shell_sock_path))
srv_shell.listen(2)

assert backend._connect_shell() is True
peer, _ = srv_shell.accept()
peer.settimeout(1.0)
assert backend.pending_prompts[req_id]["sent"] is True, "flushed prompt must be marked sent=True"

# _timeout_unsent_prompt must NOT cancel an already-sent prompt.
backend._timeout_unsent_prompt(req_id)
assert req_id in backend.pending_prompts and inv_start.value is None

# Simulate shell sending "hello": prompt must NOT be sent a second time.
backend._handle_shell_message({"type": "hello"})
data = b""
peer.settimeout(0.2)
try:
    while True:
        chunk = peer.recv(4096)
        if not chunk:
            break
        data += chunk
except socket.timeout:
    pass
msgs = [json.loads(line) for line in data.decode("utf-8").splitlines() if line.strip()]
rd_prompts = [m for m in msgs if m.get("type") == "remote_prompt"]
assert len(rd_prompts) == 1, f"expected exactly 1 remote_prompt, got {len(rd_prompts)}: {msgs}"
peer.close()
srv_shell.close()
backend._drop_shell()

# 5. remote_desktop.py: version == 1.
rd_ver = backend._on_rd_get_prop(bus, ":1.1", "/org/freedesktop/portal/desktop", "org.freedesktop.impl.portal.RemoteDesktop", "version")
assert rd_ver.unpack() == 1, f"expected RemoteDesktop version 1, got {rd_ver.unpack()}"

# 6. global_shortcuts.py: empty BindShortcuts returns immediately without prompt,
#    and BindShortcuts completion does not emit redundant ShortcutsChanged.
inv_gs_sess = FakeInvocation()
backend._on_gs_call(
    bus, ":1.1", "/org/freedesktop/portal/desktop", "org.freedesktop.impl.portal.GlobalShortcuts",
    "CreateSession", GLib.Variant("(oosa{sv})", ("/req/gs1", "/sess/gs1", "com.example.GS", {})), inv_gs_sess
)
inv_empty = FakeInvocation()
before_pending = len(backend.pending_prompts)
backend._on_gs_call(
    bus, ":1.1", "/org/freedesktop/portal/desktop", "org.freedesktop.impl.portal.GlobalShortcuts",
    "BindShortcuts", GLib.Variant("(ooa(sa{sv})sa{sv})", ("/req/gs2", "/sess/gs1", [], "", {})), inv_empty
)
assert len(backend.pending_prompts) == before_pending, "empty BindShortcuts must not open prompt"
assert inv_empty.value is not None and inv_empty.value.unpack()[0] == 0

bus.signals.clear()
inv_bind = FakeInvocation()
backend._on_gs_call(
    bus, ":1.1", "/org/freedesktop/portal/desktop", "org.freedesktop.impl.portal.GlobalShortcuts",
    "BindShortcuts",
    GLib.Variant("(ooa(sa{sv})sa{sv})", ("/req/gs3", "/sess/gs1", [("mute", {"description": GLib.Variant("s", "Mute")})], "", {})),
    inv_bind,
)
gs_req_id = next(k for k, v in backend.pending_prompts.items() if v.get("kind") == "gs")
backend._finish_gs_prompt(gs_req_id, True, {"mute": "CTRL+m"})
assert inv_bind.value is not None and inv_bind.value.unpack()[0] == 0
assert not any(sig[3] == "ShortcutsChanged" for sig in bus.signals), (
    f"BindShortcuts must not emit redundant ShortcutsChanged: {bus.signals}"
)

# 7. wallpaper.py: failed awww (rc != 0) must NOT call qs ipc.
fake_bin = tmp / "fake-bin"
fake_bin.mkdir(parents=True, exist_ok=True)
qs_marker = tmp / "qs-called"
(fake_bin / "awww").write_text("#!/bin/sh\nexit 1\n", encoding="utf-8")
(fake_bin / "qs").write_text(f'#!/bin/sh\necho called > "{qs_marker}"\n', encoding="utf-8")
(fake_bin / "awww").chmod(0o755)
(fake_bin / "qs").chmod(0o755)
img_file = tmp / "wp.png"
img_file.write_bytes(b"PNG")
old_path = os.environ.get("PATH", "")
os.environ["PATH"] = f"{fake_bin}:{old_path}"
wp_loop = GLib.MainLoop()
inv_wp = FakeInvocation()
orig_ret = inv_wp.return_value
def _wp_done(val):
    orig_ret(val)
    GLib.timeout_add(80, lambda: (wp_loop.quit(), False)[1])
inv_wp.return_value = _wp_done
backend._on_wp_call(
    bus, ":1.1", "/org/freedesktop/portal/desktop", "org.freedesktop.impl.portal.Wallpaper",
    "SetWallpaperURI",
    GLib.Variant("(osssa{sv})", ("/req/wp1", "com.example.WP", "", img_file.as_uri(), {})),
    inv_wp,
)
GLib.timeout_add(3000, lambda: (wp_loop.quit(), False)[1])
wp_loop.run()
os.environ["PATH"] = old_path
assert inv_wp.value.unpack() == (2,)
assert not qs_marker.exists(), "qs ipc was called despite awww failure"

# 8. dbus_xml.py: Session.Closed includes a{sv} details argument.
sess_node = Gio.DBusNodeInfo.new_for_xml(SESSION_XML).interfaces[0]
closed_sig = next(s for s in sess_node.signals if s.name == "Closed")
assert len(closed_sig.args) == 1 and closed_sig.args[0].signature == "a{sv}", (
    f"Session.Closed signature wrong: {[(a.name, a.signature) for a in closed_sig.args]}"
)

# 9. screensaver.py: Socket2 sessionlock>>1 / 0 updates cached state and emits ActiveChanged(bool).
s2_dir = hypr_root / "s2-live"
s2_dir.mkdir(parents=True, exist_ok=True)
s2_path = s2_dir / ".socket2.sock"
s2_srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s2_srv.bind(str(s2_path))
s2_srv.listen(1)
os.environ["HYPRLAND_INSTANCE_SIGNATURE"] = "s2-live"

ss_bus = FakeBus()
ss_sys_bus = FakeBus()
ss_svc = ScreenSaverService(ss_bus, sys_bus=ss_sys_bus)
s2_peer, _ = s2_srv.accept()

ss_loop = GLib.MainLoop()
def _drive_s2():
    s2_peer.sendall(b"sessionlock>>1\n")
    GLib.timeout_add(50, _check_locked)
    return False

def _check_locked():
    inv_a = FakeInvocation()
    ss_svc._on_call(ss_bus, ":1.2", "/org/freedesktop/ScreenSaver", "org.freedesktop.ScreenSaver", "GetActive", GLib.Variant("()", ()), inv_a)
    assert inv_a.value.unpack() == (True,), f"expected GetActive True, got {inv_a.value.unpack()}"
    s2_peer.sendall(b"sessionlock>>0\n")
    GLib.timeout_add(50, _check_unlocked)
    return False

def _check_unlocked():
    inv_b = FakeInvocation()
    ss_svc._on_call(ss_bus, ":1.2", "/org/freedesktop/ScreenSaver", "org.freedesktop.ScreenSaver", "GetActive", GLib.Variant("()", ()), inv_b)
    assert inv_b.value.unpack() == (False,), f"expected GetActive False, got {inv_b.value.unpack()}"
    ss_loop.quit()
    return False

GLib.idle_add(_drive_s2)
GLib.timeout_add(3000, lambda: (ss_loop.quit(), False)[1])
ss_loop.run()
s2_peer.close()
s2_srv.close()
ss_svc._drop_hypr_socket2()

active_sigs = [s for s in ss_bus.signals if s[3] == "ActiveChanged" and s[1] == "/org/freedesktop/ScreenSaver"]
assert [s[4] for s in active_sigs] == [(True,), (False,)], f"unexpected ActiveChanged signals: {active_sigs}"

# 10a. remote_desktop.py + keymaps.py: modifier + ASCII punctuation maps to XKB keysym names.
import lerp_portal.remote_desktop as rd_mod
injected = []
orig_wtype = rd_mod.wtype_inject
rd_mod.wtype_inject = lambda held, xkb_key=None, text=None: injected.append((set(held), xkb_key, text))
try:
    backend.rd_sessions["/sess/rd-punct"] = {"app_id": "t", "requested_types": 1, "persist_mode": 0, "restore_token": "", "started": True, "held_mods": set()}
    backend._rd_keyboard_keysym("/sess/rd-punct", 0xFFE3, 1)  # Ctrl down
    backend._rd_keyboard_keysym("/sess/rd-punct", ord("/"), 1)
    backend._rd_keyboard_keysym("/sess/rd-punct", ord("-"), 1)
    backend._rd_keyboard_keysym("/sess/rd-punct", ord("["), 1)
    backend._rd_keyboard_keysym("/sess/rd-punct", 0xFFE3, 0)  # Ctrl up
    backend._rd_keyboard_keysym("/sess/rd-punct", ord("/"), 1)  # unmodified text
finally:
    rd_mod.wtype_inject = orig_wtype
assert injected == [
    ({"ctrl"}, "slash", None),
    ({"ctrl"}, "minus", None),
    ({"ctrl"}, "bracketleft", None),
    (set(), None, "/"),
], f"unexpected punctuation injection sequence: {injected}"

# 10b. shell_bridge.py: cancelled/timed-out queued prompt is NOT flushed when shell later connects.
backend.queued_messages.clear()
inv_c = FakeInvocation()
backend._on_rd_call(
    bus, ":1.1", "/org/freedesktop/portal/desktop", "org.freedesktop.impl.portal.RemoteDesktop",
    "CreateSession", GLib.Variant("(oosa{sv})", ("/req/stale1", "/sess/rd_stale", "com.example.Stale", {})), inv_c
)
inv_s = FakeInvocation()
backend._on_rd_call(
    bus, ":1.1", "/org/freedesktop/portal/desktop", "org.freedesktop.impl.portal.RemoteDesktop",
    "Start", GLib.Variant("(oossa{sv})", ("/req/stale2", "/sess/rd_stale", "com.example.Stale", "", {})), inv_s
)
stale_req_id = next(k for k, v in backend.pending_prompts.items() if v.get("session_handle") == "/sess/rd_stale")
backend._timeout_unsent_prompt(stale_req_id)
assert stale_req_id not in backend.pending_prompts
assert not any(m.get("requestId") == stale_req_id for m in backend.queued_messages), (
    f"stale prompt remained in queued_messages: {backend.queued_messages}"
)
# Also inject a synthetic stale message into queued_messages and verify _connect_shell skips it.
backend.queued_messages.append({"type": "remote_prompt", "requestId": "dead-id"})
shell_sock_path2 = rt / "lerp-globalshortcuts.sock"
if shell_sock_path2.exists():
    shell_sock_path2.unlink()
srv_shell2 = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
srv_shell2.bind(str(shell_sock_path2))
srv_shell2.listen(2)
assert backend._connect_shell() is True
peer2, _ = srv_shell2.accept()
peer2.settimeout(0.2)
flushed = b""
try:
    while True:
        ch = peer2.recv(4096)
        if not ch:
            break
        flushed += ch
except socket.timeout:
    pass
flushed_msgs = [json.loads(ln) for ln in flushed.decode("utf-8").splitlines() if ln.strip()]
assert not any(m.get("requestId") in (stale_req_id, "dead-id") for m in flushed_msgs), (
    f"stale prompt was flushed to shell: {flushed_msgs}"
)
peer2.close()
srv_shell2.close()
backend._drop_shell()

# 10c. screensaver.py: Inhibit enforces per-sender limit and uses async (not sync) logind calls,
#      and fallback _lock_before_sleep holds sleep inhibitor until lock activates.
class AsyncTrackingSysBus(FakeBus):
    def __init__(self):
        super().__init__()
        self.async_calls = 0
        self.sync_calls = 0

    def call_with_unix_fd_list(self, *_args):
        self.async_calls += 1

    def call_with_unix_fd_list_sync(self, *_args):
        self.sync_calls += 1
        raise AssertionError("blocking call_with_unix_fd_list_sync must not be used")

ss_bus2 = FakeBus()
ss_sys2 = AsyncTrackingSysBus()
ss_svc2 = ScreenSaverService(ss_bus2, sys_bus=ss_sys2)
cookies = []
for i in range(ss_svc2.MAX_INHIBITORS_PER_SENDER):
    inv_i = FakeInvocation()
    ss_svc2._on_call(ss_bus2, ":1.spam", "/org/freedesktop/ScreenSaver", "org.freedesktop.ScreenSaver",
                     "Inhibit", GLib.Variant("(ss)", ("app", f"r{i}")), inv_i)
    assert inv_i.error is None and inv_i.value is not None
    cookies.append(inv_i.value.unpack()[0])
inv_over = FakeInvocation()
ss_svc2._on_call(ss_bus2, ":1.spam", "/org/freedesktop/ScreenSaver", "org.freedesktop.ScreenSaver",
                 "Inhibit", GLib.Variant("(ss)", ("app", "too-many")), inv_over)
assert inv_over.error is not None and inv_over.error[0] == "org.freedesktop.DBus.Error.LimitsExceeded", (
    f"expected LimitsExceeded, got {inv_over.error}"
)
assert ss_sys2.sync_calls == 0 and ss_sys2.async_calls >= ss_svc2.MAX_INHIBITORS_PER_SENDER

# Fallback _lock_before_sleep (no lock-via-ipc.sh): inhibitor must stay held until lock becomes active.
r_fd, w_fd = os.pipe()
os.close(w_fd)
ss_svc2._sleep_inhibit_fd = r_fd
ss_svc2._lock_active = False
ss_svc2._s2_has_state = True
ss_svc2._on_prepare_for_sleep(ss_sys2, ":1.0", "/org/freedesktop/login1", "org.freedesktop.login1.Manager",
                              "PrepareForSleep", GLib.Variant("(b)", (True,)))
assert ss_svc2._sleep_inhibit_fd is not None and ss_svc2._sleep_lock_in_flight is True, (
    "fallback sleep lock released inhibitor prematurely before lock activated"
)
ss_svc2._set_lock_active(True)
assert ss_svc2._sleep_inhibit_fd is None and ss_svc2._sleep_lock_in_flight is False, (
    "fallback sleep lock did not release inhibitor once lock became active"
)
ss_svc2._drop_hypr_socket2()
PY
fi

# 10. AUR lerp-user-setup preserves hyprland.lua user block, hypridle.conf, and conf.d/99-local.lua.
AUR_TMP="$TMP/aur"
mkdir -p "$AUR_TMP/prefix/desktop/config/hypr/conf.d" "$AUR_TMP/prefix/current/bin" \
    "$AUR_TMP/cfg/lerp/hypr/conf.d" "$AUR_TMP/data" "$AUR_TMP/state" "$AUR_TMP/bin" "$AUR_TMP/home"
printf '2.0.0\n' > "$AUR_TMP/prefix/.aur-version"
cat > "$AUR_TMP/prefix/desktop/config/hypr/hyprland.lua" <<'EOF'
-- upstream v2
-- >>> Lerp user block >>>
-- placeholder
-- <<< Lerp user block <<<
EOF
printf '%s\n' '-- upstream lerp v2' > "$AUR_TMP/prefix/desktop/config/hypr/lerp.lua"
printf '%s\n' 'general { lock_cmd = upstream }' > "$AUR_TMP/prefix/desktop/config/hypr/hypridle.conf"
printf '%s\n' '-- upstream 99-local' > "$AUR_TMP/prefix/desktop/config/hypr/conf.d/99-local.lua"

cat > "$AUR_TMP/cfg/lerp/hypr/hyprland.lua" <<'EOF'
-- old v1
-- >>> Lerp user block >>>
local my_aur_setting = 99
-- <<< Lerp user block <<<
EOF
printf '%s\n' 'general { lock_cmd = mine }' > "$AUR_TMP/cfg/lerp/hypr/hypridle.conf"
printf '%s\n' '-- my local overrides' > "$AUR_TMP/cfg/lerp/hypr/conf.d/99-local.lua"

if [ -x "$ROOT/build/tools/lerp-dev" ]; then
    ln -sf "$ROOT/build/tools/lerp-dev" "$AUR_TMP/prefix/current/bin/lerp-dev"
fi

env HOME="$AUR_TMP/home" \
    XDG_CONFIG_HOME="$AUR_TMP/cfg" \
    XDG_DATA_HOME="$AUR_TMP/data" \
    XDG_STATE_HOME="$AUR_TMP/state" \
    XDG_BIN_HOME="$AUR_TMP/bin" \
    HYPRLERP_ROOT="$AUR_TMP/prefix" \
    sh "$ROOT/packaging/aur/lerp-bin/lerp-user-setup" --force

grep -qF 'local my_aur_setting = 99' "$AUR_TMP/cfg/lerp/hypr/hyprland.lua" \
    || { cat "$AUR_TMP/cfg/lerp/hypr/hyprland.lua" >&2; echo "lerp-user-setup wiped hyprland.lua user block" >&2; exit 1; }
if [ -x "$ROOT/build/tools/lerp-dev" ]; then
    grep -qF -- '-- upstream v2' "$AUR_TMP/cfg/lerp/hypr/hyprland.lua" \
        || { cat "$AUR_TMP/cfg/lerp/hypr/hyprland.lua" >&2; echo "lerp-user-setup did not update hyprland.lua template" >&2; exit 1; }
fi
grep -qxF 'general { lock_cmd = mine }' "$AUR_TMP/cfg/lerp/hypr/hypridle.conf" \
    || { cat "$AUR_TMP/cfg/lerp/hypr/hypridle.conf" >&2; echo "lerp-user-setup overwrote hypridle.conf" >&2; exit 1; }
grep -qxF -- '-- my local overrides' "$AUR_TMP/cfg/lerp/hypr/conf.d/99-local.lua" \
    || { cat "$AUR_TMP/cfg/lerp/hypr/conf.d/99-local.lua" >&2; echo "lerp-user-setup overwrote conf.d/99-local.lua" >&2; exit 1; }

echo "portal: ok"
