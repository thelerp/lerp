#!/bin/sh
# Unit tests for lerp-dev enable-sleep-lock quoting/auto-heal and
# lerp_portal ScreenSaverService PrepareForSleep delay inhibitor.
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
if [ ! -x "$ROOT/build/tools/lerp-dev" ]; then
    sh "$ROOT/tools/build-dev.sh" >/dev/null
fi
LERP_DEV="$ROOT/build/tools/lerp-dev"

TMP=$(mktemp -d "${TMPDIR:-/tmp}/lerp-sleep-lock.XXXXXX")
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

fail() {
    printf 'enable-sleep-lock: %s\n' "$1" >&2
    exit 1
}

hook='sh "/home/example/.config/quickshell/LerpLock/lock-via-ipc.sh" --wait'
conf="$TMP/hypridle.conf"

# 1. Clean repo hypridle.conf is idempotent across repeated logins.
cp "$ROOT/config/hypr/hypridle.conf" "$conf"
before=$(cat "$conf")
"$LERP_DEV" enable-sleep-lock "$conf" "$hook"
[ "$(cat "$conf")" = "$before" ] || fail "clean hypridle.conf was modified: $(cat "$conf")"
"$LERP_DEV" enable-sleep-lock "$conf" "$hook"
[ "$(cat "$conf")" = "$before" ] || fail "clean hypridle.conf not idempotent on second run"

# 2. Quoted path without --wait gets --wait appended AFTER closing quote.
cat >"$conf" <<'EOF'
general {
    before_sleep_cmd = sh "${XDG_CONFIG_HOME:-$HOME/.config}/quickshell/LerpLock/lock-via-ipc.sh"
}
EOF
"$LERP_DEV" enable-sleep-lock "$conf" "$hook"
want='    before_sleep_cmd = sh "${XDG_CONFIG_HOME:-$HOME/.config}/quickshell/LerpLock/lock-via-ipc.sh" --wait'
grep -qxF "$want" "$conf" || fail "double-quoted path wrong: $(cat "$conf")"
after=$(cat "$conf")
"$LERP_DEV" enable-sleep-lock "$conf" "$hook"
[ "$(cat "$conf")" = "$after" ] || fail "double-quoted path not idempotent: $(cat "$conf")"

# 3. Single-quoted path without --wait gets --wait AFTER closing quote.
cat >"$conf" <<'EOF'
general {
    before_sleep_cmd = sh '/opt/lerp/lock-via-ipc.sh'
}
EOF
"$LERP_DEV" enable-sleep-lock "$conf" "$hook"
grep -qxF "    before_sleep_cmd = sh '/opt/lerp/lock-via-ipc.sh' --wait" "$conf" \
    || fail "single-quoted path wrong: $(cat "$conf")"

# 4. Auto-heal previously corrupted hooks (both single and repeated corruptions).
for bad in \
    'sh "${XDG_CONFIG_HOME:-$HOME/.config}/quickshell/LerpLock/lock-via-ipc.sh --wait" --wait' \
    'sh "${XDG_CONFIG_HOME:-$HOME/.config}/quickshell/LerpLock/lock-via-ipc.sh --wait --wait" --wait' \
    'sh "${XDG_CONFIG_HOME:-$HOME/.config}/quickshell/LerpLock/lock-via-ipc.sh --wait"'
do
    printf 'general {\n    before_sleep_cmd = %s\n}\n' "$bad" >"$conf"
    "$LERP_DEV" enable-sleep-lock "$conf" "$hook"
    grep -qxF "$want" "$conf" || fail "failed to heal ($bad): $(cat "$conf")"
    "$LERP_DEV" enable-sleep-lock "$conf" "$hook"
    grep -qxF "$want" "$conf" || fail "healed line drifted on repeat ($bad): $(cat "$conf")"
done

# 5. Unquoted path without --wait upgrades cleanly and stays idempotent.
cat >"$conf" <<'EOF'
general {
    before_sleep_cmd = sh /opt/lerp/lock-via-ipc.sh
}
EOF
"$LERP_DEV" enable-sleep-lock "$conf" "$hook"
grep -qxF '    before_sleep_cmd = sh /opt/lerp/lock-via-ipc.sh --wait' "$conf" \
    || fail "unquoted path wrong: $(cat "$conf")"
"$LERP_DEV" enable-sleep-lock "$conf" "$hook"
grep -qxF '    before_sleep_cmd = sh /opt/lerp/lock-via-ipc.sh --wait' "$conf" \
    || fail "unquoted path not idempotent: $(cat "$conf")"

# 6. Portal ScreenSaverService logind PrepareForSleep delay inhibitor behavior.
if python3 -c 'import gi; gi.require_version("Gio", "2.0"); gi.require_version("GLib", "2.0")' 2>/dev/null; then
    python3 - "$ROOT" "$TMP" <<'PY'
import os
import pathlib
import sys
import gi

gi.require_version("Gio", "2.0")
gi.require_version("GLib", "2.0")
from gi.repository import Gio, GLib

root = pathlib.Path(sys.argv[1])
tmp = pathlib.Path(sys.argv[2])
sys.path.insert(0, str(root / "lib"))

from lerp_portal.screensaver import ScreenSaverService

cfg = tmp / "xdg-config"
bin_dir = tmp / "fake-bin"
lock_dir = cfg / "quickshell" / "LerpLock"
lock_dir.mkdir(parents=True, exist_ok=True)
bin_dir.mkdir(parents=True, exist_ok=True)

lock_log = tmp / "lock.log"
dpms_log = tmp / "dpms.log"
lock_script = lock_dir / "lock-via-ipc.sh"
lock_script.write_text(
    f'#!/bin/sh\nprintf "%s\\n" "$*" >> "{lock_log}"\nsleep 0.15\n',
    encoding="utf-8",
)
lock_script.chmod(0o755)

fake_hyprctl = bin_dir / "hyprctl"
fake_hyprctl.write_text(
    f'#!/bin/sh\nprintf "%s\\n" "$*" >> "{dpms_log}"\n',
    encoding="utf-8",
)
fake_hyprctl.chmod(0o755)

os.environ["XDG_CONFIG_HOME"] = str(cfg)
os.environ["PATH"] = f"{bin_dir}:{os.environ.get('PATH', '')}"


class FakeFdList:
    def __init__(self, fds):
        self._fds = list(fds)

    def steal_fds(self):
        out = list(self._fds)
        self._fds.clear()
        return out


class FakeSessionBus:
    def register_object(self, *_args):
        return 1

    def signal_subscribe(self, *_args):
        return 1


class FakeSystemBus:
    def __init__(self):
        self.inhibit_calls = []
        self.signals = {}
        self.opened_fds = []

    def signal_subscribe(self, _sender, _iface, member, _path, _arg0, _flags, cb):
        self.signals[member] = cb
        return 1

    def call_with_unix_fd_list(
        self, bus_name, obj_path, iface, method, params, _reply_type, _flags, _timeout, _fd_list, _cancel, cb
    ):
        self.inhibit_calls.append((bus_name, obj_path, iface, method, params.unpack()))
        r_fd, w_fd = os.pipe()
        os.close(w_fd)
        self.opened_fds.append(r_fd)
        GLib.idle_add(lambda: (cb(self, r_fd), False)[1])

    def call_with_unix_fd_list_finish(self, res):
        return GLib.Variant("(h)", (0,)), FakeFdList([res])


def fd_open(fd: int) -> bool:
    try:
        os.fstat(fd)
        return True
    except OSError:
        return False


loop = GLib.MainLoop()
sys_bus = FakeSystemBus()
svc = ScreenSaverService(FakeSessionBus(), sys_bus=sys_bus)

state = {"first_fd": None, "done": False}


def step_check_acquired():
    assert len(sys_bus.inhibit_calls) == 1, f"expected 1 Inhibit call, got {sys_bus.inhibit_calls}"
    assert sys_bus.inhibit_calls[0][4] == ("sleep", "Lerp", "Lock screen before suspend", "delay")
    assert svc._sleep_inhibit_fd is not None
    state["first_fd"] = svc._sleep_inhibit_fd
    assert fd_open(state["first_fd"]), "initial inhibitor FD should be open"

    # Trigger PrepareForSleep(True): FD must remain open while lock-via-ipc.sh --wait runs.
    sys_bus.signals["PrepareForSleep"](None, None, None, None, None, GLib.Variant("(b)", (True,)))
    assert svc._sleep_lock_in_flight is True
    assert fd_open(state["first_fd"]), "inhibitor FD closed prematurely before lock finished"
    GLib.timeout_add(400, step_check_released)
    return False


def step_check_released():
    assert svc._sleep_inhibit_fd is None, "inhibitor FD was not released after lock completed"
    assert not fd_open(state["first_fd"]), "initial inhibitor FD still open after lock completed"
    assert lock_log.read_text(encoding="utf-8").strip() == "--wait"

    # Trigger PrepareForSleep(False): re-acquire inhibitor and wake displays.
    sys_bus.signals["PrepareForSleep"](None, None, None, None, None, GLib.Variant("(b)", (False,)))
    GLib.timeout_add(300, step_check_resumed)
    return False


def step_check_resumed():
    assert len(sys_bus.inhibit_calls) == 2, f"expected 2 Inhibit calls, got {len(sys_bus.inhibit_calls)}"
    assert svc._sleep_inhibit_fd is not None
    assert fd_open(svc._sleep_inhibit_fd), "re-acquired inhibitor FD should be open"
    assert dpms_log.read_text(encoding="utf-8").strip() == 'dispatch hl.dsp.dpms({ action = "on" })'
    svc._release_sleep_inhibit()
    state["done"] = True
    loop.quit()
    return False


GLib.timeout_add(50, step_check_acquired)
GLib.timeout_add(4000, lambda: (loop.quit(), False)[1])
loop.run()
assert state["done"], "PrepareForSleep test timed out before completing"
PY
fi

echo "enable-sleep-lock: ok"
