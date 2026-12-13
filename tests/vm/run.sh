#!/usr/bin/env bash
# Automated KVM VM session & coexistence test runner for Lerp.
# Usage:
#   ./tests/vm/run.sh --distro <debian13|fedora> [--rebuild-base] [--greetd-bin <path>] [--keep-vm]
set -euo pipefail

VM_DIR=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
LERP_ROOT=$(CDPATH='' cd -- "$VM_DIR/../.." && pwd)
WORKSPACE_ROOT=$(CDPATH='' cd -- "$LERP_ROOT/.." && pwd)
GREETER_DIR="${LERP_GREETER_DIR:-$WORKSPACE_ROOT/greeter}"
GREETLERP_DIR="${LERP_GREETLERP_DIR:-$WORKSPACE_ROOT/greetlerp}"

# shellcheck source=lib/distros.sh
. "$VM_DIR/lib/distros.sh"
# shellcheck source=lib/qemu.sh
. "$VM_DIR/lib/qemu.sh"

DISTRO="debian13"
REBUILD_BASE=0
KEEP_VM=0
GREETD_BIN=""
CACHE_DIR="${LERP_VM_CACHE_DIR:-$HOME/.cache/lerp-vm}"

usage() {
    cat <<'EOF'
Usage: tests/vm/run.sh [options]
  --distro <debian13|fedora>   Target distro VM (default: debian13)
  --rebuild-base               Rebuild the cached provisioned base qcow2 image
  --greetd-bin <path>          Use a pre-built greetd binary for target distro
  --keep-vm                    Keep the VM running after completion for SSH debugging
  -h, --help                   Show this help
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --distro) DISTRO="${2:?}"; shift 2 ;;
        --rebuild-base) REBUILD_BASE=1; shift ;;
        --greetd-bin) GREETD_BIN="${2:?}"; shift 2 ;;
        --keep-vm) KEEP_VM=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "vm-test: unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done

for cmd in qemu-system-x86_64 qemu-img ssh scp xorriso curl python3; do
    command -v "$cmd" >/dev/null 2>&1 || { echo "vm-test: missing required host tool: $cmd" >&2; exit 1; }
done

[[ -d "$GREETER_DIR/scripts" ]] || { echo "vm-test: missing greeter checkout at $GREETER_DIR" >&2; exit 1; }

distro_resolve "$DISTRO"

mkdir -p "$CACHE_DIR"
SSH_KEY="$CACHE_DIR/id_ed25519"
vm_ensure_ssh_key "$SSH_KEY"

WORKDIR=$(mktemp -d "${TMPDIR:-/tmp}/lerp-vm-${DISTRO_ID}.XXXXXX")
PID_FILE="$WORKDIR/qemu.pid"
SERIAL_LOG="$WORKDIR/serial.log"
SEED_ISO="$WORKDIR/seed.iso"
SSH_PORT=$(vm_find_free_port)

cleanup() {
    if (( !KEEP_VM )); then
        vm_stop "$PID_FILE"
        rm -rf "$WORKDIR"
    else
        echo "vm-test: --keep-vm set; SSH via: ssh -i $SSH_KEY -p $SSH_PORT root@127.0.0.1"
        echo "vm-test: workdir: $WORKDIR (pidfile: $PID_FILE)"
    fi
}
trap cleanup EXIT INT TERM

vm_make_seed_iso "$SEED_ISO" "${SSH_KEY}.pub" "$WORKDIR"

# 1. Ensure raw upstream cloud image is downloaded.
RAW_IMG="$CACHE_DIR/$DISTRO_IMAGE_NAME"
if [[ ! -f "$RAW_IMG" ]]; then
    echo "==> Downloading $DISTRO_IMAGE_NAME"
    curl -fsSL -o "${RAW_IMG}.part" "$DISTRO_IMAGE_URL"
    mv "${RAW_IMG}.part" "$RAW_IMG"
fi

# 2. Ensure provisioned base snapshot (with Polkit, NM, BlueZ, UDisks2, SDDM, Xorg) exists.
BASE_IMG="$CACHE_DIR/${DISTRO_ID}-base.qcow2"
if (( REBUILD_BASE )) || [[ ! -f "$BASE_IMG" ]]; then
    echo "==> Building cached provisioned base VM image: $BASE_IMG"
    rm -f "$BASE_IMG" "${BASE_IMG}.tmp"
    cp "$RAW_IMG" "${BASE_IMG}.tmp"
    qemu-img resize "${BASE_IMG}.tmp" 12G >/dev/null

    vm_start "${BASE_IMG}.tmp" "$SEED_ISO" "$SSH_PORT" "$PID_FILE" "$SERIAL_LOG"
    echo "==> Waiting for initial cloud-init boot on port $SSH_PORT..."
    vm_wait_ssh "$SSH_KEY" "$SSH_PORT" 240 || {
        echo "vm-test: timed out waiting for base VM SSH; tail of serial log:" >&2
        tail -n 40 "$SERIAL_LOG" >&2 || true
        exit 1
    }

    echo "==> Installing desktop plumbing (polkit, NetworkManager, BlueZ, UDisks2, SDDM, Xorg)..."
    distro_guest_provision_cmd "$DISTRO_ID" | vm_ssh "$SSH_KEY" "$SSH_PORT" 'bash -euo pipefail'
    vm_ssh "$SSH_KEY" "$SSH_PORT" 'sync; poweroff' || true
    for _ in $(seq 1 60); do
        [[ ! -f "$PID_FILE" ]] || ! kill -0 "$(cat "$PID_FILE" 2>/dev/null || echo 0)" 2>/dev/null && break
        sleep 0.5
    done
    vm_stop "$PID_FILE"
    mv "${BASE_IMG}.tmp" "$BASE_IMG"
    echo "==> Cached base image ready: $BASE_IMG"
fi

# 3. Build greetlerp targeting the distro's glibc (unless --greetd-bin supplied).
if [[ -z "$GREETD_BIN" ]]; then
    [[ -d "$GREETLERP_DIR/greetd" ]] || { echo "vm-test: missing greetlerp checkout at $GREETLERP_DIR (or pass --greetd-bin)" >&2; exit 1; }
    command -v docker >/dev/null 2>&1 || { echo "vm-test: docker required to cross-build greetlerp for $DISTRO_ID (or pass --greetd-bin)" >&2; exit 1; }
    GREETD_OUT_DIR="$CACHE_DIR/bin-${DISTRO_ID}"
    mkdir -p "$GREETD_OUT_DIR" "$CACHE_DIR/cargo-home" "$CACHE_DIR/target-${DISTRO_ID}"
    echo "==> Building greetlerp inside $DISTRO_DOCKER_IMAGE (cached cargo target)"
    if [[ "$DISTRO_ID" == "debian13" ]]; then
        BUILD_DEPS='DEBIAN_FRONTEND=noninteractive apt-get update -qq && DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends build-essential cargo rustc libpam0g-dev pkg-config ca-certificates >/dev/null'
    else
        BUILD_DEPS='dnf install -y -q gcc cargo rust pam-devel pkgconf-pkg-config >/dev/null'
    fi
    docker run --rm \
        -v "$GREETLERP_DIR:/src:ro" \
        -v "$CACHE_DIR/cargo-home:/cargo" \
        -v "$CACHE_DIR/target-${DISTRO_ID}:/target" \
        -v "$GREETD_OUT_DIR:/out" \
        -e CARGO_HOME=/cargo \
        -e CARGO_TARGET_DIR=/target \
        "$DISTRO_DOCKER_IMAGE" \
        sh -eu -c "$BUILD_DEPS && cd /src && cargo build --release --locked --bin greetd --bin agreety && cp /target/release/greetd /target/release/agreety /out/"
    GREETD_BIN="$GREETD_OUT_DIR/greetd"
fi
[[ -x "$GREETD_BIN" ]] || { echo "vm-test: greetd binary not executable: $GREETD_BIN" >&2; exit 1; }
AGREETY_BIN="$(dirname "$GREETD_BIN")/agreety"

# 4. Boot a fresh disposable copy-on-write overlay from BASE_IMG.
OVERLAY_IMG="$WORKDIR/overlay.qcow2"
qemu-img create -f qcow2 -b "$BASE_IMG" -F qcow2 "$OVERLAY_IMG" >/dev/null
SSH_PORT=$(vm_find_free_port)
echo "==> Booting disposable $DISTRO_ID overlay VM on SSH port $SSH_PORT..."
vm_start "$OVERLAY_IMG" "$SEED_ISO" "$SSH_PORT" "$PID_FILE" "$SERIAL_LOG"
vm_wait_ssh "$SSH_KEY" "$SSH_PORT" 180 || {
    echo "vm-test: timed out waiting for overlay VM SSH; tail of serial log:" >&2
    tail -n 40 "$SERIAL_LOG" >&2 || true
    exit 1
}

# 5. Stage local greetlerp, greeter, hyprlerp-session, portal templates, and guest scripts into the VM.
echo "==> Staging local artifacts into VM..."
STAGE_LOCAL="$WORKDIR/stage"
mkdir -p "$STAGE_LOCAL/bin" "$STAGE_LOCAL/templates" "$STAGE_LOCAL/greeter"
cp "$GREETD_BIN" "$STAGE_LOCAL/bin/greetd"
[[ -x "$AGREETY_BIN" ]] && cp "$AGREETY_BIN" "$STAGE_LOCAL/bin/agreety"
cp "$LERP_ROOT/compositor/hyprlerp-session" "$STAGE_LOCAL/bin/hyprlerp-session"
cp "$LERP_ROOT/packaging/templates/portals/lerp-session.target" "$STAGE_LOCAL/templates/"
cp "$LERP_ROOT/packaging/templates/portals/lerp-portal-globalshortcuts.service.in" "$STAGE_LOCAL/templates/"
cp -a "$GREETER_DIR/scripts" "$GREETER_DIR/qml" "$GREETER_DIR/bin" "$GREETER_DIR/config" "$STAGE_LOCAL/greeter/"
cp "$VM_DIR/guest/probe-session.sh" "$VM_DIR/guest/mock-greeter.py" "$VM_DIR/guest/verify-guest.sh" "$STAGE_LOCAL/"

vm_ssh "$SSH_KEY" "$SSH_PORT" 'rm -rf /opt/lerp-vm-test /var/lib/lerp-vm-test && mkdir -p /opt/lerp-vm-test /var/lib/lerp-vm-test'
vm_scp_to "$SSH_KEY" "$SSH_PORT" "$STAGE_LOCAL/." "/opt/lerp-vm-test/"

# 6. Install greetlerp + real greeter install.sh (PAM + greetlerp.service) + stand-in compositor/portal.
echo "==> Installing greetlerp, PAM stack, systemd units, and test session fixtures in VM..."
vm_ssh "$SSH_KEY" "$SSH_PORT" 'bash -euo pipefail' <<'GUEST_SETUP'
STAGE="/opt/lerp-vm-test"
STATE="/var/lib/lerp-vm-test"

install -d -m 0755 /opt/lerp/current/bin /usr/local/bin /etc/systemd/user
install -m 0755 "$STAGE/bin/greetd" /opt/lerp/current/bin/greetd
if [[ -f "$STAGE/bin/agreety" ]]; then
    install -m 0755 "$STAGE/bin/agreety" /opt/lerp/current/bin/agreety
fi
# Minimal qs / Hyprland stubs satisfy greeter/scripts/install.sh preflight checks.
printf '#!/bin/sh\nexit 0\n' >/opt/lerp/current/bin/qs
printf '#!/bin/sh\nexit 0\n' >/opt/lerp/current/bin/Hyprland
chmod 0755 /opt/lerp/current/bin/qs /opt/lerp/current/bin/Hyprland
install -m 0755 "$STAGE/bin/hyprlerp-session" /usr/local/bin/hyprlerp-session
chmod 0755 "$STAGE/probe-session.sh" "$STAGE/mock-greeter.py" "$STAGE/verify-guest.sh"

# Run the real greeter installer (provisioning greeter user, /etc/pam.d/greetd, greetlerp.service).
bash "$STAGE/greeter/scripts/install.sh" --no-enable >/dev/null

# Override /etc/greetd/config.toml to launch our headless mock-greeter.py with seamless = true.
cat >/etc/greetd/config.toml <<EOF
# Managed by Lerp greeter (VM test override)
[terminal]
vt = "next"
seamless = true

[default_session]
command = "python3 $STAGE/mock-greeter.py"
user = "greeter"
EOF

# Install a lightweight stand-in portal binary that claims the real D-Bus BusName
# so systemd evaluates the unmodified Type=dbus + ConditionEnvironment template.
cat >/usr/local/bin/lerp-portal-fake <<'EOF'
#!/usr/bin/env python3
import ctypes, signal, sys
lib = ctypes.CDLL("libsystemd.so.0")
lib.sd_bus_open_user.argtypes = [ctypes.POINTER(ctypes.c_void_p)]
lib.sd_bus_request_name.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_uint64]
lib.sd_bus_process.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
lib.sd_bus_wait.argtypes = [ctypes.c_void_p, ctypes.c_uint64]
bus = ctypes.c_void_p()
if lib.sd_bus_open_user(ctypes.byref(bus)) < 0:
    sys.exit(1)
if lib.sd_bus_request_name(bus, b"org.freedesktop.impl.portal.desktop.lerp", 0) < 0:
    sys.exit(2)
signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
while True:
    r = lib.sd_bus_process(bus, None)
    if r < 0:
        sys.exit(3)
    if r == 0:
        lib.sd_bus_wait(bus, 1_000_000)
EOF
chmod 0755 /usr/local/bin/lerp-portal-fake
install -m 0644 "$STAGE/templates/lerp-session.target" /etc/systemd/user/lerp-session.target
sed 's|@PORTAL_BIN@|/usr/local/bin/lerp-portal-fake|g' \
    "$STAGE/templates/lerp-portal-globalshortcuts.service.in" \
    >/etc/systemd/user/lerp-portal-globalshortcuts.service
install -d -m 0755 /etc/systemd/user/lerp-session.target.wants
ln -sf ../lerp-portal-globalshortcuts.service /etc/systemd/user/lerp-session.target.wants/lerp-portal-globalshortcuts.service

# Stand-in hyprlerp prefix so real /usr/local/bin/hyprlerp-session runs its full
# prepare_user_session -> run_compositor -> cleanup_user_session path.
install -d -m 0755 "$STAGE/fake-hyprlerp/bin"
cat >"$STAGE/fake-hyprlerp/bin/Hyprland" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
exec 2>"/var/lib/lerp-vm-test/hyprland.log"
export WAYLAND_DISPLAY="wayland-lerp-vm"
export HYPRLAND_INSTANCE_SIGNATURE="lerp-vm-sig"
export XDG_CURRENT_DESKTOP="Hyprland"
systemctl --user import-environment WAYLAND_DISPLAY HYPRLAND_INSTANCE_SIGNATURE XDG_CURRENT_DESKTOP LERP_COMPOSITOR QT_QPA_PLATFORM
# Signal Frame-1 readiness on GREETD_SEAMLESS_READY_FD to exercise real 2-VT handover.
if [[ -n "${GREETD_SEAMLESS_READY_FD:-}" ]]; then
    export LERP_SEAMLESS_FD_SEEN=1
    printf '1\n' >&"${GREETD_SEAMLESS_READY_FD}" || true
    eval "exec ${GREETD_SEAMLESS_READY_FD}>&-" || true
fi
systemctl --user start lerp-session.target
sleep 0.5
rc=0
/opt/lerp-vm-test/probe-session.sh "lerp-wayland" "$LERP_VM_PROBE_OUT" --expect-portal active --expect-seamless-fd yes || rc=$?
touch "$LERP_VM_DONE_FILE"
exit "$rc"
EOF
cat >"$STAGE/fake-hyprlerp/bin/start-hyprland" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
# Mirror start-hyprland --path <Hyprland>
hypr=""
while [[ $# -gt 0 ]]; do
    case "$1" in
        --path) hypr="$2"; shift 2 ;;
        *) shift ;;
    esac
done
exec "${hypr:-/opt/lerp-vm-test/fake-hyprlerp/bin/Hyprland}"
EOF
chmod 0755 "$STAGE/fake-hyprlerp/bin/Hyprland" "$STAGE/fake-hyprlerp/bin/start-hyprland"

# Stand-in sibling KDE Plasma Wayland session + target (mirrors plasma-workspace.target).
cat >/etc/systemd/user/kde-test-session.target <<'EOF'
[Unit]
Description=KDE Plasma Test Session Target
BindsTo=graphical-session.target
Before=graphical-session.target
EOF
cat >"$STAGE/kde-wayland-session.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
out="$1"
done_file="$2"
export WAYLAND_DISPLAY="wayland-kde-vm"
systemctl --user import-environment WAYLAND_DISPLAY XDG_CURRENT_DESKTOP XDG_SESSION_TYPE XDG_SESSION_DESKTOP
systemctl --user start kde-test-session.target
sleep 0.4
rc=0
/opt/lerp-vm-test/probe-session.sh "kde-wayland" "$out" --expect-portal inactive --expect-seamless-fd no || rc=$?
systemctl --user stop kde-test-session.target 2>/dev/null || true
systemctl --user unset-environment WAYLAND_DISPLAY XDG_CURRENT_DESKTOP XDG_SESSION_TYPE XDG_SESSION_DESKTOP 2>/dev/null || true
touch "$done_file"
exit "$rc"
EOF
chmod 0755 "$STAGE/kde-wayland-session.sh"

# Stand-in sibling KDE X11 client launched inside real Xorg via startx.
cat >"$STAGE/kde-x11-client.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
out="$1"
done_file="$2"
sleep 0.4
rc=0
/opt/lerp-vm-test/probe-session.sh "kde-x11" "$out" --expect-portal inactive --expect-seamless-fd no --expect-xorg yes || rc=$?
touch "$done_file"
exit "$rc"
EOF
chmod 0755 "$STAGE/kde-x11-client.sh"

# Allow rootless Xorg on console VTs if xserver-xorg-legacy isn't installed, and ensure state dir perms.
chown -R greeter:greeter "$STATE"
chmod 1777 "$STATE"

# Switch display manager to greetlerp.service (cleanly via reboot, never --now).
systemctl disable sddm.service >/dev/null 2>&1 || true
systemctl enable greetlerp.service >/dev/null 2>&1
if command -v restorecon >/dev/null 2>&1; then
    restorecon -RF /opt/lerp /etc/greetd /etc/pam.d/greetd /etc/systemd/system/greetlerp.service /usr/local/bin "$STAGE" "$STATE" 2>/dev/null || true
fi
GUEST_SETUP

# 7. Reboot cleanly into greetlerp.service and run all guest invariants.
echo "==> Rebooting VM cleanly into greetlerp.service..."
vm_reboot_and_wait "$SSH_KEY" "$SSH_PORT" 180 || {
    echo "vm-test: timed out waiting for VM after reboot; tail of serial log:" >&2
    tail -n 40 "$SERIAL_LOG" >&2 || true
    exit 1
}

echo "==> Running full guest session & coexistence verification suite..."
vm_ssh "$SSH_KEY" "$SSH_PORT" \
    "DISTRO_SELINUX=$DISTRO_SELINUX DISTRO_DM_UNIT=$DISTRO_DM_UNIT bash /opt/lerp-vm-test/verify-guest.sh"

echo "==> vm-test ($DISTRO_ID): ALL CHECKS PASSED"
