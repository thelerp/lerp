#!/bin/sh
# Fast static guardrails preventing cross-DE session regressions:
# 1. No systemd --user unit binds to graphical-session.target without a Hyprland condition.
# 2. greetlerp.service.in retains GDM/SDDM-aligned ordering & failure recovery directives.
# 3. No installer/script/doc advises live-switching display managers with --now / start.
# 4. hyprlerp-session preserves Plasma-style reset-failed + env scrub + snapshot/restore.
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)

fail() {
    printf 'session-guardrails: %s\n' "$1" >&2
    exit 1
}

# 1. Check all systemd --user service templates under packaging/templates/portals.
for unit in "$ROOT"/packaging/templates/portals/*.service.in; do
    [ -f "$unit" ] || continue
    if grep -q 'WantedBy=graphical-session\.target' "$unit"; then
        grep -q 'ConditionEnvironment=HYPRLAND_INSTANCE_SIGNATURE' "$unit" \
            || fail "$(basename -- "$unit") uses WantedBy=graphical-session.target without ConditionEnvironment=HYPRLAND_INSTANCE_SIGNATURE"
    fi
done

# 2. Verify greetlerp.service.in retains critical systemd hardening directives.
svc="$ROOT/packaging/templates/session/greetlerp.service.in"
[ -f "$svc" ] || fail "missing $svc"
for pat in \
    'systemd-logind\.service' \
    'accounts-daemon\.service' \
    '^PartOf=graphical\.target$' \
    '^OnFailure=plymouth-quit\.service$' \
    '^KillMode=mixed$' \
    '^KeyringMode=shared$'; do
    grep -q "$pat" "$svc" || fail "greetlerp.service.in missing required directive: $pat"
done

# 3. Forbid advising live DM switch from an active session (causes logind Active=no / Polkit failures).
for path in \
    "$ROOT/bin" \
    "$ROOT/packaging/installer/src" \
    "$ROOT/packaging/templates/session" \
    "$ROOT/packaging/aur"; do
    [ -e "$path" ] || continue
    if grep -rnE 'systemctl[[:space:]]+(enable[[:space:]]+--now|start)[[:space:]]+greet(lerp|d)(\.service)?' "$path" >/dev/null 2>&1; then
        fail "found live display-manager switch instruction under $path (must instruct reboot instead)"
    fi
done

# 4. Verify hyprlerp-session keeps startup reset-failed/scrub and exit snapshot restore.
sess="$ROOT/compositor/hyprlerp-session"
for pat in \
    'systemctl --user reset-failed' \
    'systemctl --user show-environment' \
    'systemctl --user stop --no-block' \
    'lerp-session\.target' \
    'systemctl --user set-environment --'; do
    grep -q -- "$pat" "$sess" || fail "hyprlerp-session missing expected lifecycle guard: $pat"
done

# 5. If sibling greeter checkout exists, verify Debian PAM stack + no live DM switch there too.
GREETER_DIR="${LERP_GREETER_DIR:-$ROOT/../greeter}"
if [ -f "$GREETER_DIR/scripts/install.sh" ]; then
    for pat in 'pam_loginuid\.so' 'pam_limits\.so' 'pam_keyinit\.so' 'pam_env\.so' 'pam_kwallet5\.so' 'xdm_exec_t'; do
        grep -q "$pat" "$GREETER_DIR/scripts/install.sh" \
            || fail "greeter/scripts/install.sh missing required PAM/SELinux guard: $pat"
    done
    if grep -nE 'systemctl[[:space:]]+(enable[[:space:]]+--now|start)[[:space:]]+greet(lerp|d)(\.service)?' "$GREETER_DIR/scripts/install.sh" >/dev/null 2>&1; then
        fail "greeter/scripts/install.sh advises live DM switch (must instruct reboot)"
    fi
fi

echo "session-guardrails: ok"
