#!/usr/bin/env bash
# Distro metadata and base-VM package lists for Lerp's KVM session test harness.

distro_resolve() {
    local distro="$1"
    case "$distro" in
        debian13)
            DISTRO_ID="debian13"
            DISTRO_IMAGE_URL="https://cloud.debian.org/images/cloud/trixie/latest/debian-13-generic-amd64.qcow2"
            DISTRO_IMAGE_NAME="debian-13-generic-amd64.qcow2"
            DISTRO_DOCKER_IMAGE="debian:trixie"
            DISTRO_SELINUX=0
            DISTRO_DM_UNIT="sddm.service"
            ;;
        fedora)
            DISTRO_ID="fedora"
            DISTRO_IMAGE_URL="https://download.fedoraproject.org/pub/fedora/linux/releases/42/Cloud/x86_64/images/Fedora-Cloud-Base-Generic-42-1.1.x86_64.qcow2"
            DISTRO_IMAGE_NAME="Fedora-Cloud-Base-Generic-42-1.1.x86_64.qcow2"
            DISTRO_DOCKER_IMAGE="fedora:42"
            DISTRO_SELINUX=1
            DISTRO_DM_UNIT="sddm.service"
            ;;
        *)
            echo "vm-test: unsupported --distro '$distro' (expected: debian13 or fedora)" >&2
            return 2
            ;;
    esac
}

distro_guest_provision_cmd() {
    case "$1" in
        debian13)
            cat <<'EOF'
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
apt-get install -y -qq --no-install-recommends \
    polkitd pkexec network-manager bluez udisks2 \
    dbus-user-session libpam-systemd systemd-coredump \
    kbd xserver-xorg-core xserver-xorg-video-fbdev xserver-xorg-video-vesa \
    xserver-xorg-input-libinput xinit xauth \
    sddm jq python3 curl ca-certificates
systemctl enable NetworkManager.service sddm.service >/dev/null 2>&1 || true
systemctl set-default graphical.target >/dev/null 2>&1 || true
EOF
            ;;
        fedora)
            cat <<'EOF'
dnf install -y -q --setopt=install_weak_deps=False \
    polkit NetworkManager bluez udisks2 \
    dbus-daemon systemd-pam systemd-udev \
    kbd xorg-x11-server-Xorg xorg-x11-xinit xorg-x11-xauth \
    xorg-x11-drv-libinput mesa-dri-drivers \
    sddm jq python3 audit policycoreutils-python-utils
systemctl enable NetworkManager.service sddm.service >/dev/null 2>&1 || true
systemctl set-default graphical.target >/dev/null 2>&1 || true
EOF
            ;;
    esac
}
