#!/usr/bin/env bash
# QEMU/KVM lifecycle helpers (disposable qcow2 overlay, cloud-init CIDATA ISO,
# SSH wait, reboot, and cleanup).

vm_find_free_port() {
    python3 - <<'PY'
import socket
s = socket.socket()
s.bind(("127.0.0.1", 0))
print(s.getsockname()[1])
s.close()
PY
}

vm_ensure_ssh_key() {
    local key_path="$1"
    if [[ ! -f "$key_path" ]]; then
        mkdir -p "$(dirname "$key_path")"
        ssh-keygen -t ed25519 -N "" -C "lerp-vm-test" -f "$key_path" >/dev/null
    fi
}

vm_make_seed_iso() {
    local out_iso="$1"
    local pubkey_file="$2"
    local workdir="$3"
    local pubkey
    pubkey=$(cat "$pubkey_file")

    local seed_dir="$workdir/seed"
    mkdir -p "$seed_dir"

    cat >"$seed_dir/meta-data" <<'EOF'
instance-id: lerp-vm-test
local-hostname: lerp-vm
EOF

    cat >"$seed_dir/user-data" <<EOF
#cloud-config
ssh_pwauth: false
disable_root: false
chpasswd:
  expire: false
  list:
    - root:lerproot
    - testuser:testpass
users:
  - name: root
    ssh_authorized_keys:
      - ${pubkey}
  - name: testuser
    gecos: Lerp Test User
    shell: /bin/bash
    groups: [sudo, wheel, video, render]
    sudo: ALL=(ALL) NOPASSWD:ALL
    lock_passwd: false
    ssh_authorized_keys:
      - ${pubkey}
runcmd:
  - sed -i 's/^#*PermitRootLogin.*/PermitRootLogin prohibit-password/' /etc/ssh/sshd_config
  - systemctl restart ssh || systemctl restart sshd || true
EOF

    xorriso -as mkisofs \
        -output "$out_iso" \
        -volid CIDATA \
        -joliet -rock \
        "$seed_dir/user-data" "$seed_dir/meta-data" >/dev/null 2>&1
}

vm_start() {
    local disk_path="$1"
    local seed_iso="$2"
    local ssh_port="$3"
    local pid_file="$4"
    local serial_log="$5"
    local ram_mb="${VM_RAM_MB:-2048}"
    local cpus="${VM_CPUS:-2}"

    local accel_args=()
    if [[ -r /dev/kvm && -w /dev/kvm ]]; then
        accel_args=(-enable-kvm -cpu host)
    else
        accel_args=(-cpu max)
    fi

    qemu-system-x86_64 \
        "${accel_args[@]}" \
        -m "$ram_mb" \
        -smp "$cpus" \
        -machine q35 \
        -vga virtio \
        -display none \
        -drive "file=${disk_path},if=virtio,format=qcow2" \
        -drive "file=${seed_iso},if=virtio,media=cdrom,readonly=on" \
        -netdev "user,id=net0,hostfwd=tcp:127.0.0.1:${ssh_port}-:22" \
        -device virtio-net-pci,netdev=net0 \
        -serial "file:${serial_log}" \
        -daemonize \
        -pidfile "$pid_file"
}

vm_stop() {
    local pid_file="$1"
    if [[ -f "$pid_file" ]]; then
        local pid
        pid=$(cat "$pid_file" 2>/dev/null || true)
        if [[ -n "$pid" ]] && kill -0 "$pid" 2>/dev/null; then
            kill "$pid" 2>/dev/null || true
            for _ in $(seq 1 30); do
                kill -0 "$pid" 2>/dev/null || break
                sleep 0.2
            done
            kill -9 "$pid" 2>/dev/null || true
        fi
        rm -f "$pid_file"
    fi
}

vm_ssh_opts() {
    local key_path="$1"
    local ssh_port="$2"
    printf '%s\n' \
        -i "$key_path" \
        -p "$ssh_port" \
        -o StrictHostKeyChecking=no \
        -o UserKnownHostsFile=/dev/null \
        -o ConnectTimeout=5 \
        -o BatchMode=yes \
        -o LogLevel=ERROR
}

vm_ssh() {
    local key_path="$1"
    local ssh_port="$2"
    shift 2
    local opts=()
    mapfile -t opts < <(vm_ssh_opts "$key_path" "$ssh_port")
    ssh "${opts[@]}" root@127.0.0.1 "$@"
}

vm_scp_to() {
    local key_path="$1"
    local ssh_port="$2"
    local src="$3"
    local dst="$4"
    scp \
        -i "$key_path" \
        -P "$ssh_port" \
        -o StrictHostKeyChecking=no \
        -o UserKnownHostsFile=/dev/null \
        -o ConnectTimeout=5 \
        -o BatchMode=yes \
        -o LogLevel=ERROR \
        -r "$src" "root@127.0.0.1:${dst}"
}

vm_wait_ssh() {
    local key_path="$1"
    local ssh_port="$2"
    local timeout_sec="${3:-180}"
    local deadline=$(( $(date +%s) + timeout_sec ))
    while (( $(date +%s) < deadline )); do
        if vm_ssh "$key_path" "$ssh_port" 'true' >/dev/null 2>&1; then
            return 0
        fi
        sleep 2
    done
    return 1
}

vm_reboot_and_wait() {
    local key_path="$1"
    local ssh_port="$2"
    local timeout_sec="${3:-180}"
    local old_boot_id
    old_boot_id=$(vm_ssh "$key_path" "$ssh_port" 'cat /proc/sys/kernel/random/boot_id')
    vm_ssh "$key_path" "$ssh_port" 'nohup sh -c "sleep 1; systemctl reboot" >/dev/null 2>&1 &' || true
    sleep 4
    local deadline=$(( $(date +%s) + timeout_sec ))
    while (( $(date +%s) < deadline )); do
        local new_boot_id
        new_boot_id=$(vm_ssh "$key_path" "$ssh_port" 'cat /proc/sys/kernel/random/boot_id' 2>/dev/null || true)
        if [[ -n "$new_boot_id" && "$new_boot_id" != "$old_boot_id" ]]; then
            return 0
        fi
        sleep 2
    done
    return 1
}
