# Installing Lerp

This guide covers the desktop: Hyprland Lua configuration, the Lerp shell (`qs -c Lerp`),
the lock process (`qs -c LerpLock`), the window plugin and the helpers. Login is in
[`session.md`](session.md), per-user services and packages via `lerp-bootstrap`,
and updating in [`release.md`](release.md). The desktop is a lighter GTK/GNOME-adjacent
direction with first-class tiling and floating; installing this
snapshot does not make it a GNOME replacement.

The installer honours `XDG_CONFIG_HOME`, `XDG_DATA_HOME`, `XDG_STATE_HOME` and `XDG_BIN_HOME`.
Helpers default to `${XDG_BIN_HOME:-~/.local/bin}`; the default layout is the best-tested one.

## Choose an installation mode

Lerp ships in **two delivery modes** and **two release channels** (`stable` and `nightly`, see
[`distribution-architecture.md`](distribution-architecture.md) and [`release.md`](release.md)):

| Mode & Distro | Channel | Status (`v0.1.0`) | Install command | Layout |
| --- | --- | --- | --- | --- |
| **Universal Bundled (`lerp-up`)** | `stable` | Upcoming (`v0.1.0`) | `curl -fsSL https://github.com/thelerp/lerp/releases/latest/download/install.sh \| sh` *(active once `v0.1.0` is published)* | `/opt/lerp/current` + `/usr/{local/bin,share/wayland-sessions}` |
| **Universal Bundled (`lerp-up`)** | `nightly` | Available | `curl -fsSL https://github.com/thelerp/lerp/releases/download/nightly/install.sh \| sh` | `/opt/lerp/current` + `/usr/{local/bin,share/wayland-sessions}` |
| **NixOS / Nix Flake** | `rolling` / pinned | Available | `nix run github:thelerp/lerp` or `nixosModules.lerp` (`services.lerp.enable = true;`) | `/nix/store` + wrapped session & `QML_IMPORT_PATH` |
| **Arch Linux Native (AUR)** | `stable` / `nightly` | Packaging spec (`packaging/arch/`) | `paru -S lerp` / `paru -S lerp-git` *(once published; build locally today)* | `/usr` (system Qt 6 + private `/usr/lib/hyprlerp/lib`) |
| **Arch Linux Bundled (AUR)** | `stable` | Packaging spec (`packaging/aur/lerp-bin/`) | `paru -S lerp-bin` *(once published; build locally today)* | `/opt/lerp/current` + `/usr` thin entrypoints |
| **Fedora Native (COPR)** | `stable` / `nightly` | Packaging spec (`packaging/fedora/`) | `sudo dnf copr enable thelerp/lerp && sudo dnf install lerp` *(planned)* | `/usr` (system Qt 6 + private `/usr/lib/hyprlerp/lib`) |
| **openSUSE Tumbleweed Native (OBS)** | `stable` / `nightly` | Packaging spec (`packaging/opensuse/`) | `sudo zypper in lerp` *(planned)* | `/usr` (system Qt 6 + private `/usr/lib/hyprlerp/lib`) |
| **Ubuntu 26.04+ Native (`.deb`)** | `stable` / `nightly` | Packaging spec (`packaging/debian/`) | `sudo apt install lerp` *(planned)* | `/usr` (system Qt 6 + private `/usr/lib/hyprlerp/lib`) |

- **Universal Bundled (`lerp-up`)** bundles Qt 6.12.1, `hyprlerp`, `quicklerp`, `greetlerp`
  (`greetd` + `agreety`), and host-compatible dependencies under `/opt/lerp/current`. Switch channels
  anytime with `lerp-up channel set nightly && lerp-up update` (or `stable`) and roll back with
  `lerp-up rollback`. Pass `--channel nightly` (or `LERP_CHANNEL=nightly`) to `install.sh` /
  `lerp-up install`.
- **Native Distro Mode (`/usr`)** dynamically links `quicklerp`, `lerp-core`, and `greetlerp`
  against your distro's Qt 6 and system libraries, keeping `hyprlerp` and `quicklerp` isolated under
  `/usr/lib/{hyprlerp,quicklerp}` (with private `flake.lock`-matched Hypr\* helper libraries inside
  `/usr/lib/hyprlerp/lib` so stock `hyprland`, `aquamarine`, and `quickshell` remain co-installable
  with zero file conflicts). On first login (or when creating additional Linux users), `hyprlerp-session`
  runs `lerp-user-setup --auto` to seed `$XDG_CONFIG_HOME` / `$XDG_DATA_HOME`.

The sections below cover **installing from a git checkout** for contributors.

## 0. Quick interactive install (recommended for checkouts)

For a fresh machine, [`setup.sh`](../setup.sh) guides you through Arch package setup, cloning
sibling repositories (`core`, `mac`, and optionally `hyprlerp`), building the
compositor, running `install.sh` with backups, and enabling desktop services:

```sh
bash <(curl -fsSL https://raw.githubusercontent.com/thelerp/lerp/main/setup.sh)
```

Or preview every planned command first without changing anything:

```sh
./setup.sh --dry-run
```

The rest of this guide documents the manual, non-root [`install.sh`](../install.sh) workflow.

## 1. Prepare

### Requirements

- Wayland on **`hyprlerp`** (Hyprland 0.57+ fork with Lua configuration).
- **Quickshell 0.3.x** built with Wayland, Hyprland, Screencopy/Toplevel Export, PipeWire,
  UPower, MPRIS, SystemTray, Notifications, PAM and session-lock.
- Qt 6.5+ (`qt6-declarative`, `qt6-wayland`, `qt6-svg`, `qt6-shadertools`), CMake and Ninja for
  the `SettingsCore` core; a C++17/C++23 compiler, `pkg-config`, Hyprland headers and `lua5.4`
  for the window plugin.
- `git`, `rsync`, `jq`, `node` (tests only), `gsettings`, `xdg-user-dir`, `fc-match`.

On Arch:

```sh
sudo pacman -S --needed base-devel cmake ninja git rsync pkg-config hyprland lua54 \
  pixman libdrm libinput systemd-libs wayland libxkbcommon \
  quickshell-git qt6-base qt6-declarative qt6-wayland qt6-svg qt6-shadertools \
  qt6-multimedia qt6-imageformats grim slurp wl-clipboard cliphist libnotify \
  brightnessctl ddcutil networkmanager bluez bluez-utils pipewire wireplumber \
  upower power-profiles-daemon inter-font ttf-jetbrains-mono-nerd jq \
  inotify-tools nodejs glib2 fontconfig xdg-user-dirs hypridle \
  xdg-desktop-portal-hyprland xdg-desktop-portal-gtk flatpak imagemagick \
  openbsd-netcat wtype kitty nautilus fcitx5 fcitx5-gtk fcitx5-qt \
  fcitx5-configtool cups cups-pk-helper system-config-printer lm_sensors orca
# Super+B defaults to Zen Browser, which is an AUR package:
#   paru -S zen-browser
```

`install.sh` checks commands only; it installs nothing. The `[packages]` section of
`manifest.toml` holds the Arch names. Other distributions work with equivalents (Quickshell may
need a COPR or overlay); Nix users can provide `pkgs.quickshell`.

`Print` uses `slurp` + `grim` (with `hyprpicker` screen freeze when installed, falling back to Lerp's QML region crop if `slurp` is absent). Screen recording prefers `gpu-screen-recorder` (zero-copy hardware encoding) and falls back to hardware-accelerated `wf-recorder` (`h264_nvenc` / `h264_vaapi` / software).
Idle lock/blank/suspend is built into Lerp (`services/Idle.qml`); Hypridle only supplies
the pre-sleep hook.

### Bundled QML modules

- **UI** resolves automatically: `install.sh` links `$XDG_DATA_HOME/lerp/qml/UI` to
  `$XDG_CONFIG_HOME/quickshell/Lerp/ui`, and `lerp-start` recreates the link. A
  system-wide `/usr/lib/qt6/qml/UI` also works.
- **SettingsCore** is built into `$XDG_DATA_HOME/lerp/qml/Lerp/Settings`. A missing module is a
  hard start error, not a silent fallback. Build it with
  `settings-core/build.sh --prefix "$XDG_DATA_HOME/lerp/qml"`.

### Conflicting shells

Lerp owns the bar, Dock and `org.freedesktop.Notifications`:

```sh
systemctl --user disable --now dunst.service mako.service swaync.service 2>/dev/null || true
# stop waybar / hyprpanel / ags / nwg-dock from your Hyprland autostart
```

Check Lua support; the second command must not error:

```sh
hyprctl version
hyprctl dispatch 'hl.dsp.no_op()'
```

If it errors, the shell starts but Lua dispatches (window actions, paste-after-pick, Log Out)
fail.

## 2. Clone and dry-run

```sh
mkdir -p ~/lerp && cd ~/lerp
git clone https://github.com/thelerp/lerp.git
git clone https://github.com/thelerp/core.git
git clone https://github.com/thelerp/mac.git
cd lerp
./install.sh --dry-run --skip-deps
```

Nothing is written. The action list comes from `manifest.toml` (26 components);
`build/tools/lerp-dev manifest list` prints it.

## 3. Install

```sh
./install.sh            # or: ./bin/lerp-repo install
```

1. **Dependency check.** Missing hard requirements are reported together; `--skip-deps`
   bypasses the check. Missing optional tools only disable their feature. Nothing is installed
   with root. The manifest and source paths are validated before any action runs.
2. **Backups.** Each path that differs is copied to
   `$XDG_STATE_HOME/lerp/backups/<YYYYmmdd-HHMMSS>/` (a numeric suffix separates
   same-second runs; `--no-backup` disables this). With a custom backup root, set
   `LERP_BACKUP_DIR` for install and restore alike. Restore with
   `lerp-restore --list` / `--latest`.
3. **Config sync**, from `manifest.toml`:
   - `config/quickshell/Lerp`, `config/quickshell/LerpLock` → `$XDG_CONFIG_HOME/quickshell/`
   - `config/hypr/hyprland.lua`, `lerp.lua`, `lerp-paths.lua` → `$XDG_CONFIG_HOME/hypr/`
     (`hyprland.lua` keeps its `Lerp user block`)
   - `config/hypr/conf.d/` → copied over, never deleted; `99-local.lua` is created **only if missing**
   - `config/hypr-lerp/` → `$XDG_CONFIG_HOME/hypr-lerp/`
   - `config/lerp/config.example.json` → `config.json`, `config/lerp/env.example` → `env`,
     `config/hypr/hypridle.conf` → `hypridle.conf`, `config/fontconfig/conf.d/75-apple-emoji.conf`
     → fontconfig: each **only if missing**
   - `config/themes/` → `$XDG_DATA_HOME/lerp/themes/`
   - `applications/lerp-session.desktop` → `$XDG_DATA_HOME/wayland-sessions/`
4. **Helpers and launchers.** Helpers go to `$XDG_BIN_HOME` (`lerp-setup`,
   `lerp-bootstrap`, `lerp-update`, `lerp-theme`, `lerp-config`, `lerp-ime`,
   `lerp-a11y`, the hardware helpers and the native `lerp-dev` tool the CLI
   wrappers call). Desktop launchers go to `$XDG_DATA_HOME/applications`.
   `bin/lerp-repo` stays in the checkout.
5. **Build.** `settings-core/build.sh` stages `SettingsCore`. Title bars are native to `hyprlerp`,
   so there is no separate window plugin to build.

Install is idempotent: identical files are skipped, user files in a destination are kept, and
a second run makes no duplicate backups. `~/.config/lerp/config.json` is preserved.

### User block and `99-local.lua`

The installer owns everything outside the `Lerp user block` markers in `hyprland.lua`. Put
machine settings inside the block or in `conf.d/99-local.lua`. A modified file without markers
is kept and the shipped file is offered as `.new`.

### Flags

| Flag | Meaning |
| --- | --- |
| `--dry-run` | Print, do not write. |
| `--no-backup` | Skip backups. |
| `--skip-build` | Skip building the window plugin and settings core. The shell needs `SettingsCore`, so only use this when it is already staged. |
| `--skip-hypr` | Do not touch `$XDG_CONFIG_HOME/hypr` or `hypr-lerp`. |
| `--skip-deps` | Do not check dependencies. |
| `--no-start` | Do not ask to start the shell. |
| `--force` | Replace even when files compare equal. |
| `--verbose` | Show each command. |
| `-h`, `--help` | Usage. |

## 4. First start

On a first install the shell is not running, so a plain reload is safe:

```sh
hyprctl reload
```

Or log out and back in. `lerp.lua` then runs `lerp-scale-fix`, starts `awww-daemon` if
present, writes the LerpLock pre-sleep hook (restarting Hypridle if installed) and starts
`lerp-start`. That waits for the Wayland socket, merges the environment
and restarts the shell after a crash.

First-run alternative: `./bin/lerp-setup --dry-run`, then `./bin/lerp-setup --yes`
(via `lerp-bootstrap`).

```sh
~/.local/bin/lerp-start              # manual start
qs -c Lerp ipc call settings toggle
```

Logs: `$XDG_STATE_HOME/lerp/Lerp.log`.

**Reload warning.** While the shell runs, after editing any Hyprland file, use
`~/.local/bin/lerp-reload`, never a bare `hyprctl reload`. A plain reload replaces output
capture sources, and a live screencopy surface can lose the Wayland connection
(`fatal error: Protocol error`). The wrapper restarts the shell and leaves applications open.

## 5. Verify

```sh
qs -c Lerp ipc call bar toggle                             # shell answers IPC
hyprctl getoption decoration:lerp_titlebars:enabled        # native title bars (hyprlerp)
../mac/config/quickshell/Mac/tools/verify-live.sh          # read-only smoke test
./bin/lerp-repo doctor
./bin/lerp-repo status
```

If that option is missing, the session is not running `hyprlerp`; rebuild it with
`compositor/build.sh` and log in again.

## 6. Updating

Updating, rollback and exporting a live machine are in [`release.md`](release.md).

## 7. Uninstall

```sh
./uninstall.sh --dry-run
./uninstall.sh
```

The default removes the Quickshell configs, helpers, launchers, any legacy `hyprdecor` plugin files,
`hypr-lerp`, the installed themes and the Wayland session entry
under `$XDG_DATA_HOME/wayland-sessions`. It keeps `$XDG_CONFIG_HOME/lerp` (your settings),
`$XDG_CONFIG_HOME/hypr` (`--purge-hypr` removes it) and the backups in
`$XDG_STATE_HOME/lerp/backups/`.

`--purge` also removes `~/.config/lerp`, the Apple emoji fontconfig rule and the whole
`$XDG_STATE_HOME/lerp` state tree (logs, auto-env, update and scale-fix state). Backups are
never removed automatically. `--keep-helpers` leaves `~/.local/bin` untouched.

## Troubleshooting install failures

| Symptom | Fix |
| --- | --- |
| `Hyprland headers not found` | Install the `hyprland` headers; `pkg-config --cflags hyprland` must work. |
| `pkg-config: lua5.4` missing | Install `lua54` (Arch) / `lua5.4` (Debian). |
| `qs: command not found` | Install Quickshell; re-run without `--skip-deps`. |
| `module "UI" is not installed` | Re-run `./install.sh`, or `bin/lerp-start`, which repairs the link. |
| `SettingsCore QML module missing` | Re-run `./install.sh`, or use the `settings-core/build.sh` command above. |
| Shell starts then exits | `$XDG_STATE_HOME/lerp/Lerp.log`, then `bin/lerp-repo doctor`. |
| Blurry text at 1.5× | Check `$XDG_STATE_HOME/lerp/scale-fix.log`. |
