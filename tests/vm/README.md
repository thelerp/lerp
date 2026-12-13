# Lerp KVM VM Session & Coexistence Test Harness

Container tests (`verify-distro.sh`, `verify-native.sh`) cannot catch bugs in
`systemd-logind`, Polkit `Active=yes`, real Linux VTs (`/dev/tty1..6`), PAM
session stacks, `user@1000.service` teardown, or sibling desktop coexistence
(KDE Plasma / GNOME).

This harness boots a real QEMU/KVM virtual machine from an official distro cloud
image (with a cached base image + disposable `qcow2` copy-on-write overlay per
run), installs local `greetlerp`, `greeter`, and `hyprlerp-session` + portal
units, reboots cleanly, and verifies:

1. **PAM & `systemd-logind` invariants** (`Active=yes`, `State=active`,
   `VTNr == fgconsole`, `LOGINUID == 1000`, `Display` aligned, `LANG` UTF-8)
2. **Real Polkit authorization** (`pkcheck --allow-user-interaction=false` from
   both the session and `systemd-run --user` for NetworkManager Wi-Fi/control,
   `login1` power-off/reboot/suspend, and UDisks2 mount)
3. **Lerp Wayland seamless 2-VT handover & Plasma-style teardown**
   (`GREETD_SEAMLESS_READY_FD`, `lerp-session.target` + `lerp-portal` startup,
   clean stop on logout, env scrub, and exact restore of pre-session
   `systemd --user` baseline env)
4. **Sibling KDE Wayland coexistence** (logged in via `greetlerp` *without*
   rebooting: clean single-VT handoff, zero leaked `GREETD_SEAMLESS_READY_FD`,
   `lerp-portal-globalshortcuts.service` remains `inactive` when
   `graphical-session.target` starts, Polkit `rc=0`, clean logout)
5. **Sibling KDE X11 (`startx ... -- vt$XDG_VTNR -keeptty`) VT binding**
   (`Xorg` stays on the PAM-registered VT, `Active=yes`, Polkit `rc=0`)
6. **GDM/SDDM-style `VT_AUTO + KD_GRAPHICS` wedge recovery** (deliberately
   wedges `/dev/tty0` into `VT_AUTO + KD_GRAPHICS` and verifies `greetlerp`
   repairs it instead of hanging `VT_WAITACTIVE`)
7. **`coredumpctl` & SELinux AVC audit** (zero crashes; zero AVC denials on Fedora)
8. **Clean rollback / uninstall** (`greeter/scripts/install.sh --uninstall`)

## Usage

```sh
# Run against Debian 13 (trixie) + KDE/SDDM/Polkit/NetworkManager
./tests/vm/run.sh --distro debian13

# Run against Fedora 42 (SELinux Enforcing)
./tests/vm/run.sh --distro fedora

# Force rebuilding the cached base VM image or pre-supply a greetd binary
./tests/vm/run.sh --distro debian13 --rebuild-base
./tests/vm/run.sh --distro debian13 --greetd-bin /path/to/greetd
```

Base cloud images and provisioned base snapshots are cached under
`~/.cache/lerp-vm/` (override with `LERP_VM_CACHE_DIR`). Every test run boots
a disposable `qcow2` overlay and tears down the VM automatically on exit
(pass `--keep-vm` to keep it running for interactive SSH inspection).
