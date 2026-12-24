#!/usr/bin/env bash
# Runs INSIDE an authenticated user session to assert PAM, systemd-logind,
# VT alignment, Polkit (direct + systemd --user), FD hygiene, and portal isolation.
set -euo pipefail

SCENARIO="${1:?usage: probe-session.sh <scenario> <out-file> [opts]}"
OUT_FILE="${2:?usage: probe-session.sh <scenario> <out-file> [opts]}"
shift 2

EXPECT_PORTAL=""
EXPECT_SEAMLESS_FD="no"
EXPECT_XORG="no"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --expect-portal) EXPECT_PORTAL="${2:?}"; shift 2 ;;
        --expect-seamless-fd) EXPECT_SEAMLESS_FD="${2:?}"; shift 2 ;;
        --expect-xorg) EXPECT_XORG="${2:?}"; shift 2 ;;
        *) echo "probe-session: unknown arg: $1" >&2; exit 2 ;;
    esac
done

exec >"$OUT_FILE" 2>&1

uid=$(id -u)
loginuid=$(cat /proc/self/loginuid 2>/dev/null || echo "missing")
session_id="${XDG_SESSION_ID:-}"
if [[ -z "$session_id" ]]; then
    session_id=$(loginctl show-user "$uid" -p Display --value 2>/dev/null || true)
fi

active=$(loginctl show-session "$session_id" -p Active --value 2>/dev/null || echo "unknown")
state=$(loginctl show-session "$session_id" -p State --value 2>/dev/null || echo "unknown")
vtnr=$(loginctl show-session "$session_id" -p VTNr --value 2>/dev/null || echo "unknown")
stype=$(loginctl show-session "$session_id" -p Type --value 2>/dev/null || echo "unknown")
sclass=$(loginctl show-session "$session_id" -p Class --value 2>/dev/null || echo "unknown")
user_display=$(loginctl show-user "$uid" -p Display --value 2>/dev/null || echo "unknown")
fg_vt=$(fgconsole 2>/dev/null || sed 's/^tty//' /sys/class/tty/tty0/active 2>/dev/null || echo "unknown")
portal_state=$(systemctl --user is-active lerp-portal-globalshortcuts.service 2>/dev/null || true)

printf 'SCENARIO=%s\n' "$SCENARIO"
printf 'UID=%s\n' "$uid"
printf 'LOGINUID=%s\n' "$loginuid"
printf 'SESSION_ID=%s\n' "$session_id"
printf 'USER_DISPLAY=%s\n' "$user_display"
printf 'ACTIVE=%s\n' "$active"
printf 'STATE=%s\n' "$state"
printf 'VTNR=%s\n' "$vtnr"
printf 'FGCONSOLE=%s\n' "$fg_vt"
printf 'TYPE=%s\n' "$stype"
printf 'CLASS=%s\n' "$sclass"
printf 'LANG=%s\n' "${LANG:-}"
printf 'XDG_SESSION_TYPE=%s\n' "${XDG_SESSION_TYPE:-}"
printf 'XDG_CURRENT_DESKTOP=%s\n' "${XDG_CURRENT_DESKTOP:-}"
printf 'GREETD_SEAMLESS_READY_FD=%s\n' "${GREETD_SEAMLESS_READY_FD:-}"
printf 'GREETD_SEAMLESS_LOGOUT_FD=%s\n' "${GREETD_SEAMLESS_LOGOUT_FD:-}"
printf 'PORTAL_STATE=%s\n' "$portal_state"

fail_count=0
fail() {
    printf 'FAIL: %s\n' "$1"
    fail_count=$((fail_count + 1))
}

[[ "$loginuid" == "$uid" ]] || fail "LOGINUID=$loginuid expected $uid (missing pam_loginuid.so?)"
[[ -n "$session_id" ]] || fail "empty XDG_SESSION_ID / logind Display"
[[ "$active" == "yes" ]] || fail "logind Active=$active (expected yes)"
[[ "$state" == "active" ]] || fail "logind State=$state (expected active)"
[[ "$user_display" == "$session_id" ]] || fail "logind Display=$user_display != SESSION_ID=$session_id"
[[ "$vtnr" == "$fg_vt" ]] || fail "VTNr=$vtnr != fgconsole=$fg_vt"
[[ -n "${LANG:-}" ]] || fail "LANG is empty (missing pam_env.so locale?)"

if [[ "$EXPECT_SEAMLESS_FD" == "no" ]]; then
    [[ -z "${GREETD_SEAMLESS_READY_FD:-}" ]] || fail "leaked GREETD_SEAMLESS_READY_FD=${GREETD_SEAMLESS_READY_FD}"
    [[ -z "${GREETD_SEAMLESS_LOGOUT_FD:-}" ]] || fail "leaked GREETD_SEAMLESS_LOGOUT_FD=${GREETD_SEAMLESS_LOGOUT_FD}"
elif [[ "$EXPECT_SEAMLESS_FD" == "yes" ]]; then
    [[ "${LERP_SEAMLESS_FD_SEEN:-0}" == "1" ]] || fail "expected GREETD_SEAMLESS_READY_FD during seamless 2-VT handover"
fi

if [[ -n "$EXPECT_PORTAL" ]]; then
    if [[ "$EXPECT_PORTAL" == "active" && "$portal_state" != "active" ]]; then
        fail "lerp-portal-globalshortcuts.service is '$portal_state', expected active"
    elif [[ "$EXPECT_PORTAL" == "inactive" && "$portal_state" == "active" ]]; then
        fail "lerp-portal-globalshortcuts.service leaked into sibling DE (active!)"
    fi
fi

if [[ "$EXPECT_XORG" == "yes" ]]; then
    xorg_cmd=$(ps -eo args | grep -E 'Xorg.*-keeptty' | grep -v grep | head -n 1 || true)
    printf 'XORG_CMD=%s\n' "$xorg_cmd"
    if [[ -z "$xorg_cmd" ]]; then
        fail "expected Xorg process with -keeptty"
    elif ! printf '%s' "$xorg_cmd" | grep -qw "vt${vtnr}"; then
        fail "Xorg not bound to PAM VT vt${vtnr}: $xorg_cmd"
    fi
fi

# Real Polkit authorization checks: both direct from session and via systemd --user.
actions=(
    org.freedesktop.NetworkManager.network-control
    org.freedesktop.NetworkManager.wifi.scan
    org.freedesktop.NetworkManager.settings.modify.own
    org.freedesktop.login1.power-off
    org.freedesktop.login1.reboot
    org.freedesktop.login1.suspend
    org.freedesktop.udisks2.filesystem-mount
)

checked=0
for act in "${actions[@]}"; do
    if ! pkaction --action-id "$act" >/dev/null 2>&1; then
        printf 'POLKIT_SKIP=%s\n' "$act"
        continue
    fi
    checked=$((checked + 1))
    # Omitting --allow-user-interaction enforces non-interactive authorization.
    if err=$(pkcheck --action-id "$act" --process "$$" 2>&1); then
        printf 'POLKIT_DIRECT_OK=%s\n' "$act"
    else
        fail "Polkit direct denied for $act (${err:-rc=$?})"
    fi

    if err=$(systemd-run --user --quiet --wait --collect --pipe \
        python3 -c 'import os, subprocess, sys; sys.exit(subprocess.call(["pkcheck", "--action-id", sys.argv[1], "--process", str(os.getpid())]))' "$act" 2>&1); then
        printf 'POLKIT_USER_SYSTEMD_OK=%s\n' "$act"
    else
        fail "Polkit via systemd --user denied for $act (${err:-rc=$?})"
    fi
done

(( checked >= 5 )) || fail "only $checked Polkit actions existed on system (expected >= 5)"

if (( fail_count > 0 )); then
    printf 'RESULT=FAIL (%d failures)\n' "$fail_count"
    exit 1
fi

printf 'RESULT=PASS\n'
