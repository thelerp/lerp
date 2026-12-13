#!/usr/bin/env bash
# End-to-end guest orchestrator executed as root inside the KVM VM after
# rebooting cleanly into greetlerp.service.
set -euo pipefail

STAGE="/opt/lerp-vm-test"
STATE="/var/lib/lerp-vm-test"
GREETER_REPO="$STAGE/greeter"
DISTRO_SELINUX="${DISTRO_SELINUX:-0}"
DISTRO_DM_UNIT="${DISTRO_DM_UNIT:-sddm.service}"

log() {
    printf '\n=== [vm-guest] %s ===\n' "$*"
}

fail() {
    printf '\nFAIL [vm-guest]: %s\n' "$*" >&2
    if [[ -f "$STATE/greeter.log" ]]; then
        echo "--- greeter.log ---" >&2
        tail -n 40 "$STATE/greeter.log" >&2 || true
    fi
    journalctl -u greetlerp.service --no-pager -n 40 >&2 || true
    exit 1
}

wait_for_greeter() {
    local timeout="${1:-30}"
    local i
    for i in $(seq 1 $((timeout * 5))); do
        if pgrep -f "$STAGE/mock-greeter.py" >/dev/null 2>&1; then
            return 0
        fi
        sleep 0.2
    done
    fail "mock-greeter.py did not come up within ${timeout}s"
}

submit_job() {
    local name="$1"
    local json="$2"
    local result_file="$STATE/result-${name}.txt"
    local done_file="$STATE/done-${name}"
    rm -f "$result_file" "$done_file"
    wait_for_greeter 30
    local tmp="$STATE/next-job.tmp.$$"
    printf '%s\n' "$json" >"$tmp"
    chown greeter:greeter "$tmp"
    chmod 0644 "$tmp"
    mv "$tmp" "$STATE/next-job.json"

    local i
    for i in $(seq 1 200); do
        if [[ -f "$done_file" ]]; then
            break
        fi
        sleep 0.25
    done
    if [[ ! -f "$done_file" ]]; then
        [[ -f "$result_file" ]] && cat "$result_file" >&2 || true
        fail "scenario '$name' timed out waiting for completion"
    fi
    cat "$result_file"
    grep -qx 'RESULT=PASS' "$result_file" || fail "scenario '$name' failed assertions"
    # Give greetlerp a moment to finish tearing down the session and respawn greeter.
    wait_for_greeter 30
}

# Verify greetlerp.service booted cleanly as the active display manager.
log "0. Verify greetlerp.service & PAM stack after clean reboot"
systemctl is-active --quiet greetlerp.service || fail "greetlerp.service is not active"
if ! grep -q 'pam_loginuid\.so' /etc/pam.d/greetd; then
    pam_inc=$(awk '/^[[:space:]]*session[[:space:]]+(include|substack)[[:space:]]+/ {print $3; exit}' /etc/pam.d/greetd)
    if [[ -z "$pam_inc" ]] || ! grep -q 'pam_loginuid\.so' "/etc/pam.d/$pam_inc" "/usr/lib/pam.d/$pam_inc" 2>/dev/null; then
        fail "/etc/pam.d/greetd (and included stack '${pam_inc:-none}') missing pam_loginuid.so"
    fi
fi
wait_for_greeter 30
echo "greetlerp.service active and mock-greeter ready."

# Ensure testuser's systemd --user instance is initialized so we can seed a
# baseline var + stale session vars before Scenario 1 (testing Plasma-style
# reset-failed, stale-var scrub, and snapshot/restore).
loginctl enable-linger testuser >/dev/null 2>&1 || true
systemctl start user@1000.service
run_user_sc() {
    su - testuser -c "XDG_RUNTIME_DIR=/run/user/1000 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus systemctl --user $*"
}
run_user_sc "daemon-reload"
run_user_sc "set-environment QT_QPA_PLATFORM=xcb DISPLAY=:99 KDE_FULL_SESSION=true"

# ---------------------------------------------------------------------------
# Scenario 1: Lerp Wayland (seamless 2-VT handover + hyprlerp-session lifecycle)
# ---------------------------------------------------------------------------
log "1. Scenario: Lerp Wayland (seamless 2-VT + hyprlerp-session env snapshot/restore + portal)"
submit_job "lerp-wayland" "$(cat <<EOF
{
  "name": "lerp-wayland",
  "user": "testuser",
  "password": "testpass",
  "keep_alive_for_seamless": true,
  "cmd": ["/usr/local/bin/hyprlerp-session"],
  "env": [
    "XDG_SESSION_TYPE=wayland",
    "XDG_CURRENT_DESKTOP=Hyprland",
    "XDG_SESSION_DESKTOP=Hyprland",
    "GREETD_SEAMLESS_HANDOVER=1",
    "HYPRLERP_PREFIX=$STAGE/fake-hyprlerp",
    "LERP_VM_PROBE_OUT=$STATE/result-lerp-wayland.txt",
    "LERP_VM_DONE_FILE=$STATE/done-lerp-wayland"
  ]
}
EOF
)"

# Verify post-logout teardown & Plasma-style baseline restore.
sleep 1
post_env=$(run_user_sc "show-environment")
echo "--- systemd --user env after Lerp logout ---"
printf '%s\n' "$post_env" | grep -E '^(WAYLAND_DISPLAY|HYPRLAND_INSTANCE_SIGNATURE|XDG_CURRENT_DESKTOP|LERP_COMPOSITOR|QT_QPA_PLATFORM|DISPLAY|KDE_FULL_SESSION)=' || true
printf '%s\n' "$post_env" | grep -q '^HYPRLAND_INSTANCE_SIGNATURE=' && fail "HYPRLAND_INSTANCE_SIGNATURE leaked after Lerp logout"
printf '%s\n' "$post_env" | grep -q '^WAYLAND_DISPLAY=' && fail "WAYLAND_DISPLAY leaked after Lerp logout"
printf '%s\n' "$post_env" | grep -q '^LERP_COMPOSITOR=' && fail "LERP_COMPOSITOR leaked after Lerp logout"
printf '%s\n' "$post_env" | grep -q '^DISPLAY=' && fail "stale DISPLAY=:99 was not scrubbed by hyprlerp-session"
printf '%s\n' "$post_env" | grep -q '^KDE_FULL_SESSION=' && fail "stale KDE_FULL_SESSION was not scrubbed by hyprlerp-session"
printf '%s\n' "$post_env" | grep -qx 'QT_QPA_PLATFORM=xcb' || fail "baseline QT_QPA_PLATFORM=xcb was not restored after Lerp logout"

lerp_target_after=$(run_user_sc "is-active lerp-session.target" || true)
portal_after=$(run_user_sc "is-active lerp-portal-globalshortcuts.service" || true)
[[ "$lerp_target_after" != "active" ]] || fail "lerp-session.target still active after logout"
[[ "$portal_after" != "active" ]] || fail "lerp-portal-globalshortcuts.service still active after logout"
echo "Post-Lerp teardown & baseline env restore verified."

# ---------------------------------------------------------------------------
# Scenario 2: Sibling KDE Plasma Wayland coexistence (NO reboot after Lerp!)
# ---------------------------------------------------------------------------
log "2. Scenario: Sibling KDE Plasma Wayland coexistence (no reboot, no seamless FD, no lerp-portal)"
submit_job "kde-wayland" "$(cat <<EOF
{
  "name": "kde-wayland",
  "user": "testuser",
  "password": "testpass",
  "keep_alive_for_seamless": false,
  "cmd": ["$STAGE/kde-wayland-session.sh", "$STATE/result-kde-wayland.txt", "$STATE/done-kde-wayland"],
  "env": [
    "XDG_SESSION_TYPE=wayland",
    "XDG_CURRENT_DESKTOP=KDE",
    "XDG_SESSION_DESKTOP=KDE"
  ]
}
EOF
)"

# ---------------------------------------------------------------------------
# Scenario 3: Sibling KDE X11 (GDM-style startx ... -- vt$XDG_VTNR -keeptty)
# ---------------------------------------------------------------------------
log "3. Scenario: Sibling KDE X11 (startx -- vt\$XDG_VTNR -keeptty VT binding)"
submit_job "kde-x11" "$(cat <<EOF
{
  "name": "kde-x11",
  "user": "testuser",
  "password": "testpass",
  "keep_alive_for_seamless": false,
  "cmd": ["sh", "-c", "exec startx $STAGE/kde-x11-client.sh $STATE/result-kde-x11.txt $STATE/done-kde-x11 -- vt\"\${XDG_VTNR:-1}\" -keeptty"],
  "env": [
    "XDG_SESSION_TYPE=x11",
    "XDG_CURRENT_DESKTOP=KDE",
    "XDG_SESSION_DESKTOP=KDE"
  ]
}
EOF
)"

# ---------------------------------------------------------------------------
# Scenario 4: Wedged VT_AUTO + KD_GRAPHICS recovery (GDM/SDDM fixVtMode port)
# ---------------------------------------------------------------------------
log "4. Scenario: Wedged VT_AUTO + KD_GRAPHICS recovery (must not hang VT_WAITACTIVE)"
python3 - <<'PY'
import fcntl, os, struct

VT_ACTIVATE = 0x5606
VT_WAITACTIVE = 0x5607
VT_SETMODE = 0x5602
KDSETMODE = 0x4B3A
KD_TEXT = 0x00
KD_GRAPHICS = 0x01
VT_AUTO = 0

# Clear any KD_GRAPHICS left on the active VT so we can move to VT 4 cleanly.
tty0 = os.open("/dev/tty0", os.O_RDWR | os.O_NOCTTY)
try:
    fcntl.ioctl(tty0, KDSETMODE, KD_TEXT)
finally:
    os.close(tty0)

fd = os.open("/dev/tty4", os.O_RDWR | os.O_NOCTTY)
try:
    fcntl.ioctl(fd, VT_ACTIVATE, 4)
    fcntl.ioctl(fd, VT_WAITACTIVE, 4)
    vt_mode = struct.pack("BBHHH", VT_AUTO, 0, 0, 0, 0)
    fcntl.ioctl(fd, VT_SETMODE, vt_mode)
    fcntl.ioctl(fd, KDSETMODE, KD_GRAPHICS)
finally:
    os.close(fd)
print("Wedged /dev/tty4 into VT_AUTO + KD_GRAPHICS.", flush=True)
PY

submit_job "vt-wedge-recovery" "$(cat <<EOF
{
  "name": "vt-wedge-recovery",
  "user": "testuser",
  "password": "testpass",
  "keep_alive_for_seamless": false,
  "cmd": ["$STAGE/kde-wayland-session.sh", "$STATE/result-vt-wedge-recovery.txt", "$STATE/done-vt-wedge-recovery"],
  "env": [
    "XDG_SESSION_TYPE=wayland",
    "XDG_CURRENT_DESKTOP=KDE",
    "XDG_SESSION_DESKTOP=KDE"
  ]
}
EOF
)"

# Verify the kernel actually reset /dev/tty4 from KD_GRAPHICS (1) back to KD_TEXT (0).
python3 - <<'PY'
import fcntl, os, struct, sys
KDGETMODE = 0x4B3B
KD_TEXT = 0x00
fd = os.open("/dev/tty4", os.O_RDWR | os.O_NOCTTY)
try:
    buf = bytearray(4)
    fcntl.ioctl(fd, KDGETMODE, buf)
    (kd_mode,) = struct.unpack("i", buf)
finally:
    os.close(fd)
if kd_mode != KD_TEXT:
    print(f"FAIL: /dev/tty4 kd_mode={kd_mode}, expected KD_TEXT (0)", file=sys.stderr)
    sys.exit(1)
print("Confirmed /dev/tty4 was repaired from VT_AUTO + KD_GRAPHICS back to KD_TEXT (0).", flush=True)
PY

# ---------------------------------------------------------------------------
# Scenario 5: coredumpctl & SELinux AVC audit (GNOME openQA show_core_dumps)
# ---------------------------------------------------------------------------
log "5. Audit: coredumpctl & SELinux AVCs"
if command -v coredumpctl >/dev/null 2>&1; then
    dumps=$(coredumpctl list --no-legend 2>/dev/null || true)
    if [[ -n "$dumps" ]]; then
        echo "$dumps" >&2
        fail "unexpected core dumps recorded during VM test run"
    fi
    echo "coredumpctl: 0 core dumps."
fi

if [[ "$DISTRO_SELINUX" == "1" ]] && command -v getenforce >/dev/null 2>&1; then
    sel_mode=$(getenforce)
    echo "SELinux mode: $sel_mode"
    [[ "$sel_mode" == "Enforcing" ]] || fail "expected SELinux Enforcing mode on $DISTRO_SELINUX guest, got: $sel_mode"
    greetd_ctx=$(ls -Z /opt/lerp/current/bin/greetd 2>/dev/null || true)
    echo "greetd SELinux context: $greetd_ctx"
    printf '%s\n' "$greetd_ctx" | grep -q ':xdm_exec_t:' \
        || fail "expected /opt/lerp/current/bin/greetd to have xdm_exec_t context (got: $greetd_ctx)"
    if command -v ausearch >/dev/null 2>&1; then
        avcs=$(ausearch --input-logs -m avc -ts boot 2>/dev/null | grep -iE 'greetd|lerp|xdm_t' || true)
        if [[ -n "$avcs" ]]; then
            echo "$avcs" >&2
            fail "SELinux AVC denials detected for greetd/lerp"
        fi
        echo "SELinux AVC audit: 0 greetd/lerp/xdm_t denials."
    fi
fi

# ---------------------------------------------------------------------------
# Scenario 6: Clean uninstall & rollback to original DM
# ---------------------------------------------------------------------------
log "6. Scenario: Clean greeter uninstall & rollback to ${DISTRO_DM_UNIT}"
systemctl disable --now greetlerp.service >/dev/null 2>&1 || true
bash "$GREETER_REPO/scripts/install.sh" --uninstall >/dev/null
[[ ! -e /etc/systemd/system/greetlerp.service ]] || fail "uninstall left /etc/systemd/system/greetlerp.service behind"
[[ ! -e /etc/pam.d/greetd ]] || fail "uninstall left managed /etc/pam.d/greetd behind"
[[ ! -e /etc/greetd/config.toml ]] || fail "uninstall left managed /etc/greetd/config.toml behind"
systemctl enable "$DISTRO_DM_UNIT" >/dev/null 2>&1 || fail "failed to re-enable $DISTRO_DM_UNIT after uninstall"
echo "Uninstall & rollback to $DISTRO_DM_UNIT verified."

log "ALL VM GUEST INVARIANTS PASSED"
