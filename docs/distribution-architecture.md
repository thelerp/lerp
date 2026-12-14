# Dual-Mode Distribution & Channel Architecture

## 1. Clear Goal

Lerp ships as one desktop codebase built cleanly for **two delivery modes** and **two release channels**:

1. **Dual-Mode Distribution from One Source Tree**
   - **Native Distro Mode (`/usr`)**: Compiled per distribution and installed into standard FHS `/usr` locations. `quicklerp`, `lerp-core`, and `greetlerp` link directly against the distro's system Qt 6, Wayland, and system libraries—delivering shared physical RAM for Qt 6 across desktop and user apps, working system Qt plugins (`fcitx5-qt`, `qt6-imageformats`), automatic distro CVE patching, system-wide multi-user availability, and direct readiness for official distro repositories (Arch, Fedora, NixOS, Gentoo). `hyprlerp` links dynamically against system Wayland, GPU, Mesa, DRM, Cairo, Pango, and `libinput` libraries while keeping its small `flake.lock`-matched Hypr\* helper libraries (`aquamarine`, `hyprutils`, `hyprgraphics`, `hyprlang`, `hyprwire`, `hyprtoolkit`, `hyprcursor`, `hyprland-protocols`) privately inside `/usr/lib/hyprlerp/lib` (`RPATH=$ORIGIN/../lib`). This guarantees zero conflicts with stock `/usr/bin/Hyprland` + distro `aquamarine`, zero SONAME breakage across rolling updates, and lets Lerp cut a `stable` release at any mid-cycle upstream commit without maintaining two compositor implementations.
   - **Universal Bundled Mode (`/opt/lerp`)**: Built once in CI against Ubuntu 24.04 glibc + pinned Qt 6 + pinned Hypr\* dependencies and delivered through `lerp-up` and AUR `lerp-bin`, with atomic `/opt/lerp/releases/<ver>` + `/opt/lerp/current` rollback and thin OS entrypoints in `/usr`. This covers LTS distributions with older system Qt (Ubuntu 24.04, Debian), immutable distributions with a read-only `/usr` (Fedora Silverblue/Bazzite, SteamOS), and users who want zero SONAME breakage across rolling updates.

2. **Two Release Channels (`stable` and `nightly`) — Decoupled from Upstream Release Tags**
   - Covers both Lerp's desktop repositories (`thelerp/lerp`, `thelerp/core`, `thelerp/mac`, `thelerp/greeter`) **and all three forked runtime packages**:
     - **Compositor**: `thelerp/hyprlerp` (fork of `hyprwm/Hyprland`)
     - **Shell runtime**: `thelerp/quicklerp` (fork of `quickshell-mirror/quickshell`)
     - **Greeter / login daemon**: `thelerp/greetlerp` (fork of `greetd`) alongside `thelerp/greeter` (Lerp QML greeter backend)
   - **Single patch stack per fork**: Each fork maintains **one active development branch** (`main` / `quicklerp` / `greetlerp`) continuously tracking upstream `main`/`master` so features (native titlebars, Lua config, Liquid Glass, seamless handover) are implemented **once**, never backported across two upstream bases.
   - **`nightly` channel**: Rolling tip of all 4 desktop repos + the single active branch of all 3 forks, synced daily from upstream and published only when all CI gates pass.
   - **`stable` channel**: A **frozen, soak-tested snapshot** promoted from a green `nightly` whenever Lerp is ready to release (`channels/nightly.lock` -> `channels/stable.lock` + annotated release tags such as `lerp-v0.1.0` across all 7 repos). Optional short-lived `release/X.Y` hotfix branches may be cut from a release tag for targeted bugfixes without maintaining a second upstream rebase line.

3. **Atomic Last-Known-Good Guarantee**
   - Both build modes (`/usr` native and `/opt/lerp` bundled) and both channels (`stable` and `nightly`) pass automated CI compilation, unit tests, ABI/conflict checks, headless compositor + QML smoke runs, and multi-user provisioning checks before anything is published. A broken upstream nightly never overwrites a working user channel.

---

## 2. Repository Map & Current State Inventory

| Repository | Role | Current Branch / Upstream Base | Current Packaging Status & Gaps |
| --- | --- | --- | --- |
| `thelerp/lerp` | Hyprland Lua config, themes, CLI helpers, `tools/lerp-dev`, `tools/lerp-portal`, `packaging/installer` (`lerp-up`), `packaging/builder`, `packaging/aur/lerp-bin`, CI/CD | `main` | Single-repo `compositor/hyprlerp.lock`; `tools/lerp-dev/CMakeLists.txt` lacks `GNUInstallDirs` (`DESTINATION libexec/lerp`); additional hardcoded `/opt/lerp` sites across `bin/*`, `config/hypr/lerp.lua`, and `tools/lerp-dev/plugin_look.cpp`; `packaging/aur/lerp-bin/lerp-user-setup` omits `LerpSettingsBackend`; no native `/usr` packages or channel lockfiles yet. |
| `thelerp/core` | `LerpCore` QML services & schemas; C++ `settings-core` (`SettingsCore`, `LerpFiles`, `LerpPlugins`, `LerpSystem`, `LerpSettingsBackend`, `lerp-icon-cache`, `lerp-syshelper`) | `main` | Already uses `find_package(Qt6 6.4 REQUIRED)` and `GNUInstallDirs`, but its `install()` rules assume prefix is the QML dir (`DESTINATION "qml/Lerp/Files"` / `"."`), not FHS `/usr`; two hardcoded `/opt/lerp` paths in C++ and one in `_common.sh`. |
| `thelerp/mac` | Quickshell configs (`Mac`, `LerpSettings`, `LerpLock`, `LerpGreeter`, `LerpSurfaceKit`) | `main` | Hardcoded `/opt/lerp/current/qml` fallback in `LerpLock/lock-watchdog.sh` (without `/usr` native path). |
| `thelerp/greeter` | QML greeter backend (`LerpGreeterBackend`), `bin/lerp-greeter-session`, `bin/lerp-greeter-run`, `scripts/install.sh` | `main` | Hardcoded `/opt/lerp/current` paths ahead of system fallbacks in session/run scripts; `scripts/install.sh` hardcodes `/usr/local/bin/hyprlerp-session` (`L318`) and `/usr/local/bin/lerp-greeter-session` (`L332`), expects `/opt/lerp/current/bin`, and needs systemd unit (`greetd.service` / `greetlerp.service`) + `greeter` user provisioning when bundled `greetlerp` replaces host `greetd`. |
| `thelerp/hyprlerp` | Compositor fork (native titlebars, Liquid Glass, genie minimize, Lua config support, seamless handover) | `main` (merged with upstream `Hyprland` `main` past `v0.57.2.1`) | Keeps upstream `add_executable(Hyprland ...)` in `CMakeLists.txt`; requires `aquamarine>=0.15.0`, `hyprutils>=0.14.3`, `hyprgraphics>=0.5.1`, `hyprtoolkit>=0.6.0`, `hyprtoolkit-lua>=0.1.0`. Single patch stack — needs automated upstream sync workflow (`nightly-sync.yml`), no separate upstream-tag branch. |
| `thelerp/quicklerp` | Quickshell fork (shared RHI rendering, memory trimming; `QT_MIN_VERSION "6.6.0"`) | `quicklerp` (25 commits ahead of `v0.3.2`) | Single patch stack — needs automated upstream sync workflow (`nightly-sync.yml`). |
| `thelerp/greetlerp` | Rust `greetd` fork with 2-VT `KD_GRAPHICS` seamless handover (`[terminal] seamless = true`) | `greetlerp` (3 Lerp commits on top of upstream `master` past `0.10.3`) | **Critical gap**: not yet checked out in `.github/workflows/release.yml` or compiled in `packaging/builder/build-runtime.sh`; `lerp-up` (`greeter.rs`) falls back to host `greetd`, losing seamless handover on bundled installs. Single patch stack — needs automated upstream sync workflow (`nightly-sync.yml`). |

---

## 3. Filesystem Layout Comparison

| Artifact / Layer | Native Distro Mode (`/usr`) | Bundled Mode (`/opt/lerp`) | Local Dev Override (`$HOME`) |
| --- | --- | --- | --- |
| **Compositor (`hyprlerp`)** | `/usr/lib/hyprlerp/{bin/{Hyprland,start-hyprland,hyprctl},lib/lib{aquamarine,hypr*}.so*,share/...}` (`-DCMAKE_INSTALL_PREFIX=/usr/lib/hyprlerp`, `RPATH=$ORIGIN/../lib`), dynamically linked to host Wayland/Mesa/DRM/Cairo/Pango/libinput | `/opt/lerp/current/bin/{Hyprland,start-hyprland,hyprctl}` -> `/opt/lerp/releases/<ver>/runtime/...` | `$XDG_DATA_HOME/lerp/hyprlerp/bin/Hyprland` |
| **Shell runtime (`quicklerp`)** | `/usr/lib/quicklerp/bin/{quickshell,qs}` (linked against system Qt 6) | `/opt/lerp/current/bin/{quickshell,qs}` (linked against bundled Qt 6) | `PATH` / system `qs` |
| **Greeter daemon (`greetlerp`)** | `/usr/lib/greetlerp/bin/{greetd,agreety}` + `/usr/lib/systemd/system/greetlerp.service` (`Conflicts=greetd.service gdm.service sddm.service`) | `/opt/lerp/current/bin/{greetd,agreety}` (Cargo build linking only host glibc + `libpam`) | `/usr/local/bin/greetd` (manual install) |
| **C++ QML modules** (`SettingsCore`, `LerpFiles`, `LerpPlugins`, `LerpSystem`, `LerpSettingsBackend`) | `/usr/lib/lerp/qml/<Module>/` (`SETTINGSCORE_QML_INSTALL_DIR`, uniform on Arch `lib` and Fedora `lib64`, exposed via `QML_IMPORT_PATH`) | `/opt/lerp/current/qml/<Module>/` | `$XDG_DATA_HOME/lerp/qml/<Module>/` |
| **Daemon / internal binaries** (`lerp-dev`, `lerp-portal`, `lerp-syshelper`, `lerp-icon-cache`) | `/usr/libexec/lerp/` (or `/usr/lib/lerp/` via distro `CMAKE_INSTALL_LIBEXECDIR`) | `/opt/lerp/current/bin/{lerp-dev,lerp-portal}`, `/opt/lerp/current/qml/Lerp/Files/lerp-icon-cache` | `$XDG_BIN_HOME/{lerp-dev,lerp-portal}` |
| **D-Bus & Polkit system policy** (`lerp-syshelper`) | `/usr/share/dbus-1/system-services/`, `/usr/share/dbus-1/system.d/`, `/usr/share/polkit-1/actions/` | Shipped only by native package or optional helper setup | Local build unit tests |
| **Desktop assets & configs** (`LerpCore`, `Mac`, `LerpSettings`, `LerpLock`, `LerpGreeter`, `LerpSurfaceKit`, Lua configs, themes, greeter backend, scripts) | `/usr/share/lerp/{qml/Lerp/Core,themes,lib,greeter,defaults/...}` | `/opt/lerp/desktop/...` + `/opt/lerp/assets/...` | Repo checkouts via `./install.sh` -> `~/.config/` & `~/.local/share/lerp/` |
| **OS entrypoints & CLI** | `/usr/bin/lerp*`, `/usr/bin/hyprlerp-session`, `/usr/bin/lerp-user-setup`, `/usr/share/wayland-sessions/lerp.desktop`, `/usr/share/applications/org.lerp.Settings.desktop`, `/etc/pam.d/lerp-lock` | Thin hooks in `/usr/bin/` (AUR `lerp-bin`) or `/usr/local/bin/` (`lerp-up`), `/usr/share/wayland-sessions/lerp.desktop`, `/etc/pam.d/lerp-lock` | `$XDG_BIN_HOME/lerp*` + `/usr/local/bin/hyprlerp-session` |

### Why private `/usr/lib/{hyprlerp,quicklerp,greetlerp}` directories in Native Mode?
1. **Zero package conflicts with stock upstream packages**: Installing `hyprlerp` into `/usr/lib/hyprlerp`, `quicklerp` into `/usr/lib/quicklerp`, and `greetlerp` into `/usr/lib/greetlerp` allows users to keep stock `/usr/bin/Hyprland` and `/usr/bin/quickshell` installed side-by-side. That preserves the GDM/greetd stock fallback session and avoids file collisions in `pacman`/`dnf`.
2. **Low-conflict upstream rebases**: `hyprlerp`'s `CMakeLists.txt` keeps upstream target names (`Hyprland`, `start-hyprland`, `hyprctl`, `hyprland.pc`) untouched, avoiding ongoing rebase friction across build files and `argv[0]` assumptions. *(Alternative: a 1-line `set_target_properties(Hyprland PROPERTIES OUTPUT_NAME hyprlerp)` if `/usr/bin/hyprlerp` is ever wanted directly, though `/usr/lib/hyprlerp` also avoids `hyprctl`, `start-hyprland`, and `hyprland.pc` clashes.)*
3. **System-wide multi-user safety**: Every user on the machine executes the exact same `/usr` or `/opt/lerp` compositor, shell runtime, and greeter. Promoting `packaging/aur/lerp-bin/lerp-user-setup` to shared `bin/lerp-user-setup` lets `hyprlerp-session` automatically initialize any newly switched or newly created user account via `lerp-user-setup --auto`, seeding per-user `~/.config/lerp/hypr`, `~/.config/quickshell`, portals, and `$XDG_STATE_HOME/lerp/synced-version` from whichever desktop root (`/usr/share/lerp/defaults` or `/opt/lerp/desktop`) is active. Switching Linux users never loses the compositor or desktop.
4. **Private `flake.lock`-matched Hypr\* helper libs for `hyprlerp`**: Installing `hyprlerp`'s small `flake.lock`-matched Hypr\* libraries privately inside `/usr/lib/hyprlerp/lib` (`RPATH=$ORIGIN/../lib`) keeps stock `extra/hyprland` and `extra/aquamarine` untouched and prevents rolling-release SONAME breakage across mid-cycle Lerp snapshots, while `quicklerp` and `lerp-core` continue to link 100% dynamically against system Qt 6.

---

## 4. Runtime Path Discovery Contract (Zero Drift Between Modes)

All session launchers, greeter scripts, shell scripts, and C++ bridges MUST resolve executables, QML module trees, and desktop assets in this single deterministic order:

1. **Explicit environment override**: `LERP_RUNTIME_PREFIX`, `HYPRLERP_PREFIX`, `LERP_DESKTOP_DIR`
2. **User dev build override** (only when present): `$XDG_DATA_HOME/lerp/hyprlerp`, `$XDG_DATA_HOME/lerp/qml`
3. **Native `/usr` installation**: `/usr/lib/hyprlerp`, `/usr/lib/quicklerp`, `/usr/lib/greetlerp`, `/usr/lib/lerp/qml`, `/usr/libexec/lerp` (and `/usr/lib/lerp` on Arch), `/usr/share/lerp`
4. **Bundled `/opt/lerp` installation**: `/opt/lerp/current`, `/opt/lerp/desktop`, `/opt/lerp/assets`
5. **Stock system fallback**: `/usr/bin/start-hyprland`, `/usr/bin/qs`, `/usr/bin/greetd`

### Hardcoded `/opt/lerp` Call Sites to Migrate
Every call site below currently hardcodes `/opt/lerp` directly (or misses `/usr` native paths) and must adopt the discovery order above:

| File | Lines | Current Behavior / Required Change |
| --- | --- | --- |
| `greeter/bin/lerp-greeter-session` | `L17–18, L42` | Hardcodes `/opt/lerp/current/bin` and `/opt/lerp/current/qml` before probing compositor paths. Add `/usr/lib/hyprlerp`, `/usr/lib/quicklerp`, `/usr/lib/lerp/qml`, `/usr/share/lerp` ahead of `/opt/lerp/current`. |
| `greeter/bin/lerp-greeter-run` | `L16, L19, L28` | Hardcodes `/opt/lerp/current/bin/qs` and `/opt/lerp/current/qml`. Probe `/usr/lib/quicklerp/bin/qs` and `/usr/lib/lerp/qml` before `/opt/lerp/current`. |
| `greeter/scripts/install.sh` | `L259, L318, L332, L367` | Prepends `/opt/lerp/current/bin` directly (`L259`), `seamless_cmd` misses `/usr/bin/hyprlerp-session` (`L318`), hardcodes `/usr/local/bin/lerp-greeter-session` (`L332`), and enables host `greetd.service` (`L367`) without provisioning a systemd unit or `greeter` user when bundled `greetlerp` is used. Resolve native `/usr/lib/{hyprlerp,quicklerp,greetlerp}/bin` as well as `/opt/lerp/current/bin`, detect `/usr/bin` vs `/usr/local/bin` entrypoints, and install a `greetd.service` / `greetlerp.service` unit + `greeter` user for bundled `greetlerp`. |
| `core/qml/Lerp/Core/assets/_common.sh` | `L96` | Looks for `lerp-dev` in `/opt/lerp/current/bin/lerp-dev` without checking `/usr/libexec/lerp/lerp-dev` or `/usr/lib/lerp/lerp-dev`. |
| `core/settings-core/src/UpdatesBridge.cpp` | `L859` | Probes `/opt/lerp/current/bin/lerp-up`. Extend `UpdatesBridge` to detect native distro packages (`pacman` / `dnf`), `lerp-up`, and git checkout mode cleanly. |
| `core/settings-core/src/A11yBridge.cpp` | `L138` | Hardcodes `/opt/lerp/current/qml/Lerp/Core/assets`. Resolve `$XDG_DATA_HOME/lerp/qml/Lerp/Core/assets`, `/usr/share/lerp/qml/Lerp/Core/assets`, `/usr/lib/lerp/qml/Lerp/Core/assets`, then `/opt/lerp/current/qml/Lerp/Core/assets`. |
| `mac/config/quickshell/LerpLock/lock-watchdog.sh` | `L20` | Probes `/opt/lerp/current/qml` without `/usr/lib/lerp/qml` or `/usr/share/lerp/qml`. Add both `/usr` paths before `/opt/lerp/current/qml`. |
| `lerp/compositor/hyprlerp-session` | `L11` | Dev session script only checks `$XDG_DATA_HOME/lerp/hyprlerp` and falls directly back to `/usr/bin/start-hyprland`. Unify with `packaging/aur/lerp-bin/hyprlerp-session` onto the Section 4 discovery order (`/usr/lib/hyprlerp` and `/opt/lerp/current` before stock `/usr/bin/start-hyprland`). |
| `lerp/bin/lerp-start` | `L11, L56, L164–169, L185` | Probes `/opt/lerp/current/bin`, `/opt/lerp/current/share/lerp/lib/lerp-common.sh`, and `/opt/lerp/current/qml` without `/usr/lib/quicklerp/bin`, `/usr/share/lerp/lib/lerp-common.sh`, `/usr/lib/lerp/qml`, or `/usr/share/lerp/qml`. |
| `lerp/bin/lerp-settings` | `L12–17, L88, L134–139` | Missing `/usr` native probes for `qs`, `lerp-common.sh`, and QML import paths before `/opt/lerp/current`. |
| `lerp/bin/lerp-capture`, `lerp/bin/lerp-share-picker`, `lerp/bin/lerp-portal-globalshortcuts` | `L17`, `L16`, `L15` | Probe `/opt/lerp/current/bin/{lerp-dev,lerp-portal}` without `/usr/libexec/lerp/` or `/usr/lib/lerp/`. |
| `lerp/bin/{lerp,lerp-reload,lerp-repo,lerp-shell-select,lerp-update,lerp-setup,lerp-profile}` | `lerp-common.sh` loop (`lerp` `L29, L68, L1097`) | `lerp-common.sh` lookup falls back to `/opt/lerp/current/share/lerp/lib/lerp-common.sh` without checking `/usr/share/lerp/lib/lerp-common.sh` (and `lerp/bin/lerp` `L1097` portal probe misses `/usr/libexec/lerp`). |
| `lerp/config/hypr/lerp.lua` | `L67` | `lock_qml_path` appends only `/opt/lerp/current/qml` without `/usr/lib/lerp/qml` or `/usr/share/lerp/qml`. |
| `lerp/tools/lerp-dev/plugin_look.cpp` | `L486–487` | Appends only `/opt/lerp/current/qml` without `/usr/lib/lerp/qml` or `/usr/share/lerp/qml`. |
| `lerp/packaging/aur/lerp-bin/lerp-user-setup` | `L6–8, L182` | Hardcodes `/opt/lerp` root and omits `LerpSettingsBackend` from the QML module symlink loop; promote to shared `lerp/bin/lerp-user-setup` supporting both `/usr/share/lerp` and `/opt/lerp/desktop`. |

### CMake Install Fixes for Native `/usr` Packaging
- **`core/settings-core/CMakeLists.txt`**: Keep `find_package(Qt6 6.4 REQUIRED ...)` and `include(GNUInstallDirs)`. Introduce `SETTINGSCORE_QML_INSTALL_DIR` (default `${CMAKE_INSTALL_LIBDIR}/lerp/qml`) and update `install(TARGETS lerp-icon-cache ...)` plus `install(DIRECTORY ...)` for all 5 QML modules (`SettingsCore`, `LerpFiles`, `LerpPlugins`, `LerpSystem`, `LerpSettingsBackend`) to install under `${SETTINGSCORE_QML_INSTALL_DIR}` instead of `"."` / `"qml/Lerp/Files"`. Keep `SETTINGSCORE_INSTALL_SYSHELPER` placing `lerp-syshelper` in `${CMAKE_INSTALL_LIBEXECDIR}` and D-Bus/Polkit files in `${CMAKE_INSTALL_DATADIR}`, with full `DESTDIR` staging support.
- **`lerp/tools/lerp-dev/CMakeLists.txt`**: Add `include(GNUInstallDirs)` so `install(TARGETS lerp-dev lerp-portal RUNTIME DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/lerp")` resolves cleanly to `/usr/libexec/lerp` on Fedora and `/usr/lib/lerp` on Arch (while `build-runtime.sh` can continue overriding or copying to `$PREFIX/bin` cleanly).

---

## 5. Two-Channel Architecture (`stable` vs. `nightly` — Decoupled from Upstream Tags)

### 5.1 Single-Stack Fork Branching & Promotion Model
To avoid implementing features twice across two different upstream bases:
- **Each fork keeps one active development branch** tracking upstream `main`/`master`:
  - `thelerp/hyprlerp`: `main` -> tracks `hyprwm/Hyprland` `main`
  - `thelerp/quicklerp`: `quicklerp` -> tracks `quickshell-mirror/quickshell` `master`
  - `thelerp/greetlerp`: `greetlerp` -> tracks `greetd` `master`
- **`nightly` channel**: Builds from the rolling green tip of those active branches plus `main` of `lerp`, `core`, `mac`, and `greeter`.
- **`stable` channel**: Cut by **promoting a green `channels/nightly.lock` snapshot** into `channels/stable.lock` and creating annotated release tags (e.g., `lerp-v0.1.0`) across all 7 repos whenever Lerp is ready to ship. If an urgent point fix (`v0.1.1`) is ever needed without taking newer upstream changes, a short-lived `release/0.1` hotfix branch can be cut from that tag for the targeted fix only.

### 5.2 Automated Upstream Sync Workflow (Per Fork)
Each fork runs a daily scheduled (`.github/workflows/nightly-sync.yml`, plus `workflow_dispatch`) workflow targeting its single active branch:
1. Fetch `upstream` (`main` or `master`) and check whether upstream HEAD moved since the last recorded `upstream_commit`.
2. Rebase (or merge, preserving clean history) Lerp's patch stack onto `upstream/<branch>` inside a temporary detached worktree.
3. Compile and run that fork's own unit and integration suite before pushing anything:
   - `hyprlerp`: `hyprland_gtests` + headless `hyprtester`
   - `quicklerp`: `ctest`
   - `greetlerp`: `cargo test`
4. **Green**: Advance the fork's active branch (`main` / `quicklerp` / `greetlerp`).
5. **Red (conflict or compile/test failure)**: Do **not** touch the active branch. Open or update a single deduplicated GitHub Issue labeled `nightly-sync-blocked` containing the conflicting commit SHA and build log excerpt.

### 5.3 Unified Channel Lockfiles in `thelerp/lerp`
Replace the single-repo `compositor/hyprlerp.lock` with structured channel lockfiles `channels/stable.lock` and `channels/nightly.lock` (keep `compositor/hyprlerp.lock` generated or synchronized for backward compatibility during transition). Both `build-runtime.sh` (`/opt/lerp`) and native packaging scripts (`/usr`) read from the same channel lockfile.

```toml
# channels/stable.lock (promoted frozen Lerp snapshot; channels/nightly.lock uses identical keys)
channel = "stable"
lerp_release = "v0.1.0"
promoted_from = "nightly"

[toolchain]
qt_min = "6.6.0"
bundled_qt = "6.12.1"

[repos.lerp]
tag = "lerp-v0.1.0"
commit = "<sha>"

[repos.core]
tag = "lerp-v0.1.0"
commit = "<sha>"

[repos.mac]
tag = "lerp-v0.1.0"
commit = "<sha>"

[repos.greeter]
tag = "lerp-v0.1.0"
commit = "<sha>"

[packages.hyprlerp]
branch = "main"
tag = "lerp-v0.1.0"
commit = "<sha>"
upstream_repo = "https://github.com/hyprwm/Hyprland"
upstream_branch = "main"
upstream_commit = "fca078ad8..."

[packages.quicklerp]
branch = "quicklerp"
tag = "lerp-v0.1.0"
commit = "<sha>"
upstream_repo = "https://github.com/quickshell-mirror/quickshell"
upstream_branch = "master"
upstream_commit = "<sha>"

[packages.greetlerp]
branch = "greetlerp"
tag = "lerp-v0.1.0"
commit = "<sha>"
upstream_repo = "https://git.sr.ht/~kennylevinsen/greetd"
upstream_branch = "master"
upstream_commit = "9cba565..."
```

### 5.4 Dependency & ABI Alignment Between `stable` and `nightly`
- **Bundled `/opt/lerp` mode**: `.github/workflows/release.yml` already extracts exact commits for `aquamarine`, `hyprutils`, `hyprgraphics`, `hyprlang`, `hyprwire`, `hyprtoolkit`, `hyprcursor`, `hyprland-protocols`, and `hyprwayland-scanner` dynamically from `src/hyprlerp/flake.lock` and feeds them as build args into `Dockerfile.deps`. Because the lock commits come from whichever `hyprlerp` revision is checked out, `Dockerfile.deps` and `build-runtime.sh` automatically track both `stable` snapshots and `nightly` `main` without manual intervention.
- **Native `/usr` mode (Arch & Fedora)**:
  - **`quicklerp`, `lerp-core`, and `greetlerp`**: Link strictly against system Qt 6 (>= `6.6.0`), Wayland, and `libpam` on both `stable` and `nightly` (`-git`).
  - **`hyprlerp`** (both `stable` and `nightly` / `hyprlerp-git`): Builds its `flake.lock`-matched Hypr\* helper libraries (`aquamarine`, `hyprutils`, `hyprgraphics`, `hyprlang`, `hyprwire`, `hyprtoolkit`, `hyprcursor`, `hyprland-protocols`) privately into `/usr/lib/hyprlerp/lib` (`RPATH=$ORIGIN/../lib`) while linking dynamically against all host system/GPU/Wayland/Mesa/Cairo/Pango/`libinput` libraries. No `-git` Hypr\* AUR dependencies are needed, stock `extra/hyprland` + `extra/aquamarine` stay untouched, and both Arch and Fedora COPR build any mid-cycle `hyprlerp` snapshot reliably.
- **Qt 6 version floor**: `quicklerp` requires Qt >= `6.6.0` (`SettingsCore` requires >= `6.4`). Fast-moving native targets (Arch, Fedora) satisfy this natively; Ubuntu 24.04 (Qt 6.4) and Debian stable rely on Bundled `/opt/lerp` mode (`bundled_qt = "6.12.1"`).

---

## 6. Unified CI / CD Pipeline Design

```mermaid
flowchart TD
    Up["Upstream Repos: Hyprland / Quickshell / greetd"] -->|"Daily cron sync + fork tests"| Sync["Fork CI: hyprlerp, quicklerp, greetlerp"]
    Sync -->|"Pass: update fork branch"| NightlyTrigger["thelerp/lerp nightly.yml (daily)"]
    NightlyTrigger -->|"Promote green nightly.lock -> tag v*"| StableTrigger["thelerp/lerp release.yml (stable)"]
    Sync -->|"Fail: keep old branch"| Issue["Open/update nightly-sync-blocked issue"]

    NightlyTrigger -->|"Channel = nightly"| Split{"Dual-Mode Build & Verify"}
    StableTrigger -->|"Channel = stable"| Split

    Split -->|"Track A: Bundled /opt/lerp"| BuildBundle["Build lerp-up + runtime (incl. greetlerp) + desktop + assets"]
    BuildBundle --> ABIAudit["ABI boundary & ldd audit (package-runtime.sh)"]
    ABIAudit --> Matrix6["verify-distros: Ubuntu 24.04 / 26.04, Debian 13, Fedora, Arch, Tumbleweed"]

    Split -->|"Track B: Native /usr"| NativeArch["verify-native-arch: makepkg split pkgs against system Qt6"]
    Split -->|"Track B: Native /usr"| NativeFedora["verify-native-fedora: rpmbuild against system Qt6"]
    NativeArch --> NativeGate["Install alongside stock hyprland/quickshell (0 conflicts) + ldd + headless smoke + 2nd user test"]
    NativeFedora --> NativeGate

    Matrix6 --> PublishGate{"All Gates Green?"}
    NativeGate --> PublishGate
    PublishGate -->|"Yes"| Publish["Publish GitHub Release + update channels/nightly.lock + push AUR / trigger COPR"]
    PublishGate -->|"No"| Abort["Abort publish: previous last-known-good channel stays live"]
```

### Verification Gates Required Before Publish
1. **Track A (`/opt/lerp` Bundled)**:
   - `build-runtime.sh` builds all runtime components including `greetlerp` (`greetd` and `agreety`).
   - `package-runtime.sh` ABI audit passes with `0` forbidden host libraries and `0` unresolved symbols under `ldd` with empty `LD_LIBRARY_PATH`.
   - `verify-distros` passes across all 6 containers (`ubuntu:24.04`, `ubuntu:26.04`, `debian:13`, `fedora:latest`, `archlinux:latest`, `opensuse/tumbleweed`).
2. **Track B (`/usr` Native)**:
   - **`verify-native-arch`** (`archlinux:latest`): Builds split packages (`hyprlerp`, `quicklerp`, `greetlerp`, `lerp-core`, `lerp-shell`, `lerp` for `stable`; `*-git` for `nightly`) via `makepkg`. Installs alongside stock `extra/hyprland`, `extra/aquamarine`, and `extra/quickshell` to prove **zero file conflicts**, verifies `quicklerp` and `lerp-core` link strictly against system `/usr/lib/libQt6*.so` (zero private Qt copies), verifies `hyprlerp` links dynamically against host Wayland/Mesa/DRM and resolves its private Hypr\* libs cleanly from `/usr/lib/hyprlerp/lib`, verifies `QML_IMPORT_PATH` plugin loading, runs headless compositor + `qs` smoke check, and creates a second unprivileged Linux user (`testuser2`) to verify `lerp-user-setup --auto` provisions a working multi-user profile.
   - **`verify-native-fedora`** (`fedora:latest`): Builds `.spec` RPMs via `rpmbuild` against system Qt 6, installs via `dnf`, and runs the identical conflict, `ldd`, headless smoke, and 2-user checks.
3. **Atomic Publish Gate**:
   - Publishes GitHub Release (`vX.Y.Z` for `stable`; rolling `nightly` tag for `nightly`) with `"channel": "stable" | "nightly"` and component commit SHAs in `release-manifest.json`.
   - Updates `channels/nightly.lock` (on green nightly runs) and triggers AUR / Fedora COPR updates **only** after Track A and Track B both succeed.

---

## 7. User Installation & Channel-Switching UX

| Mode & Distro | Channel | Install / Switch Command | Where Files Live |
| --- | --- | --- | --- |
| **Universal Bundled (`lerp-up`)** | `stable` | `curl -fsSL https://github.com/thelerp/lerp/releases/latest/download/install.sh \| sh` | `/opt/lerp/current` + `/usr/{local/bin,share/wayland-sessions}` |
| **Universal Bundled (`lerp-up`)** | `nightly` | `curl -fsSL https://github.com/thelerp/lerp/releases/download/nightly/install.sh \| sh` (or `lerp-up install --channel nightly`) | `/opt/lerp/current` + `/usr/{local/bin,share/wayland-sessions}` |
| **Universal Bundled (`lerp-up`)** | Switch & Rollback | `lerp-up channel set nightly && lerp-up update` (or `stable`); `lerp-up rollback` | Channel persisted in `$XDG_STATE_HOME/lerp/ledger.json` (`"channel": "stable" \| "nightly"`) |
| **Arch Linux Native (AUR)** | `stable` | `paru -S lerp` (split: `hyprlerp`, `quicklerp`, `greetlerp`, `lerp-core`, `lerp-shell`, `lerp`) | `/usr` (system Qt 6 + private `/usr/lib/hyprlerp/lib` for pinned Hypr\* libs) |
| **Arch Linux Native (AUR)** | `nightly` | `paru -S lerp-git` (`hyprlerp-git`, `quicklerp-git`, `greetlerp-git`, `lerp-core-git`, `lerp-shell-git`, `lerp-git`) | `/usr` (system Qt 6 + rolling tip with zero `-git` Hypr\* AUR conflicts) |
| **Arch Linux Bundled (AUR)** | `stable` | `paru -S lerp-bin` | `/opt/lerp/current` + `/usr` thin entrypoints |
| **Fedora Native (COPR)** | `stable` | `sudo dnf copr enable thelerp/lerp && sudo dnf install lerp` | `/usr` (system Qt 6 + private `/usr/lib/hyprlerp/lib` for pinned Hypr\* libs) |
| **Fedora Native (COPR)** | `nightly` | `sudo dnf copr enable thelerp/lerp-nightly && sudo dnf install lerp` | `/usr` (system Qt 6 + rolling tip) |

**Lerp Settings integration (`UpdatesBridge`)**: Automatically detects install mode (`native-pacman`, `native-dnf`, `lerp-up`, `git-checkout`) and active channel (`stable` vs. `nightly`), displays both under **Settings -> General -> Software Update**, triggers `lerp-up channel set <channel> && lerp-up update` directly when using `lerp-up`, or presents the exact package-manager command (`paru` / `dnf`) for native installs.

---

## 8. Phased Implementation Plan

### Phase 1 — Prefix-Agnostic Source & Bundled `greetlerp`
- **Scope**:
  - Add configurable `SETTINGSCORE_QML_INSTALL_DIR` and FHS-clean `install()` rules across all 5 QML modules and helpers in `core/settings-core/CMakeLists.txt`.
  - Add `include(GNUInstallDirs)` to `lerp/tools/lerp-dev/CMakeLists.txt` (`DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/lerp"`).
  - Migrate all hardcoded `/opt/lerp` call sites listed in Section 4 (`greeter/bin/lerp-greeter-session`, `greeter/bin/lerp-greeter-run`, `greeter/scripts/install.sh`, `core/qml/Lerp/Core/assets/_common.sh`, `core/settings-core/src/UpdatesBridge.cpp`, `core/settings-core/src/A11yBridge.cpp`, `mac/config/quickshell/LerpLock/lock-watchdog.sh`, `lerp/compositor/hyprlerp-session`, `lerp/bin/{lerp-start,lerp-settings,lerp-capture,lerp-share-picker,lerp-portal-globalshortcuts,lerp,lerp-reload,lerp-repo,lerp-shell-select,lerp-update,lerp-setup,lerp-profile}`, `lerp/config/hypr/lerp.lua`, `lerp/tools/lerp-dev/plugin_look.cpp`) to the Section 4 discovery order.
  - Promote `lerp/packaging/aur/lerp-bin/lerp-user-setup` to shared `lerp/bin/lerp-user-setup` (including `LerpSettingsBackend` in the QML module symlinks) so both native `/usr` and bundled `/opt/lerp` installs use one multi-user provisioning script.
  - Check out `thelerp/greetlerp` in `lerp/.github/workflows/release.yml`, compile `greetd` + `agreety` inside `lerp/packaging/builder/build-runtime.sh`, ship them in `package-runtime.sh`, and teach `lerp/packaging/installer/src/install/greeter.rs` + `greeter/scripts/install.sh` to prefer bundled `greetlerp` over host `greetd` and provision its systemd unit (`greetd.service` / `greetlerp.service`) + `greeter` system user when host `greetd` is absent.
- **Verification**:
  - `cmake --install` with `DESTDIR=/tmp/lerp-stage` targeting `/usr` installs QML modules, helpers, and syshelper files into clean FHS paths without writing outside `DESTDIR`.
  - `rg '/opt/lerp'` across source repos finds `/opt/lerp` only inside the central discovery fallback chain and bundled packaging scripts.
  - `build-runtime.sh` + `package-runtime.sh` produce `greetd` and `agreety` and pass the zero-violation ABI audit.

### Phase 2 — Two-Channel Lockfiles, Fork Sync Workflows, & `lerp-up` Channel Support
- **Scope**:
  - Add `channels/stable.lock` and `channels/nightly.lock` in `lerp` (keeping `compositor/hyprlerp.lock` synced during transition), plus a snapshot promotion helper/procedure (`channels/nightly.lock` -> `channels/stable.lock` + `lerp-vX.Y.Z` tags across all 7 repos) for cutting Lerp `stable` releases.
  - Add `.github/workflows/nightly-sync.yml` to `hyprlerp` (`main`), `quicklerp` (`quicklerp`), and `greetlerp` (`greetlerp`) targeting each fork's single active branch with upstream sync + per-fork test gate + deduplicated `nightly-sync-blocked` issue alerts.
  - Parameterize `lerp/.github/workflows/release.yml` by channel and add `.github/workflows/nightly.yml` (daily schedule calling the reusable release workflow with `channel = nightly`), emitting `"channel": "stable" | "nightly"` into `release-manifest.json`.
  - Extend `lerp-up` (`packaging/installer/src/{main.rs,ledger.rs,archive.rs,install/mod.rs,install/lifecycle.rs}`) and `packaging/install.sh` with `--channel <stable|nightly>`, `lerp-up channel <get|set>`, and channel tracking inside `ledger.json`.
- **Verification**:
  - `cargo test` in `packaging/installer` passes unit tests for channel persistence in `ledger.json`, `stable` <-> `nightly` transitions, manifest validation, and rollback.
  - `jq` validates the `"channel"` field on generated `release-manifest.json`.
  - Manual `workflow_dispatch` dry-run of `nightly-sync.yml` cleanly syncs and passes each fork's native test suite.

### Phase 3 — Native `/usr` Packaging (Arch + Fedora) & Dual-Mode CI Matrix
- **Scope**:
  - Add `lerp/packaging/arch/{stable,nightly}/` split PKGBUILDs (`hyprlerp`, `quicklerp`, `greetlerp`, `lerp-core`, `lerp-shell`, `lerp`, plus `*-git` variants for nightly), building `hyprlerp`'s `flake.lock`-matched Hypr\* helper libs privately into `/usr/lib/hyprlerp/lib` (`RPATH=$ORIGIN/../lib`) while keeping Qt 6 and all host libs system-linked.
  - Add `lerp/packaging/fedora/{stable,nightly}/` `.spec` files for RPM / COPR (`thelerp/lerp` and `thelerp/lerp-nightly`) using the same private `/usr/lib/hyprlerp/lib` + system Qt 6 split.
  - Add `lerp/packaging/verify-native.sh` and wire `verify-native-arch` and `verify-native-fedora` jobs into `.github/workflows/release.yml` ahead of `publish-release`.
- **Verification**:
  - Both Arch and Fedora container jobs pass `makepkg` / `rpmbuild`, install cleanly alongside upstream `hyprland`, `aquamarine`, and `quickshell` with zero file conflicts, verify `quicklerp` and `lerp-core` link against system `/usr/lib/libQt6*.so` (and `hyprlerp` resolves its private Hypr\* libs from `/usr/lib/hyprlerp/lib` + host Wayland/Mesa/DRM), pass headless compositor + `qs` smoke checks, and verify multi-user login provisioning under a second unprivileged user account.

### Phase 4 — Settings Integration, Developer Ergonomics, & Docs
- **Scope**:
  - Update `core/settings-core/src/UpdatesBridge.{h,cpp}` and the Settings Software Update QML page to detect install mode (`native-pacman`, `native-dnf`, `lerp-up`, `git-checkout`) and active channel (`stable` / `nightly`).
  - Update `lerp/docs/{install.md,release.md,architecture.md,README.md}` to document both installation modes and both channels consistently.
- **Verification**:
  - `ctest` in `core/settings-core` passes unit tests covering install-mode and channel detection across native `/usr`, bundled `/opt/lerp`, and git checkout layouts.

---

## 9. Non-Goals & Guardrails

- **Never bundle `libQt6*.so` or host/GPU/system libraries inside `/usr`**: `quicklerp`, `lerp-core`, and `greetlerp` MUST link dynamically against the host distro's Qt 6 and system libraries. Only `hyprlerp` may ship its small `flake.lock`-matched Hypr\* helper libraries privately under `/usr/lib/hyprlerp/lib` (`RPATH=$ORIGIN/../lib`) so mid-cycle `stable` snapshots never conflict with or break stock `Hyprland`. Private bundled Qt 6 and full runtime dependencies belong strictly in `/opt/lerp`.
- **Never maintain parallel upstream-tag backport branches for runtime forks**: Implement features once on each fork's single active branch (`main` / `quicklerp` / `greetlerp`) and cut Lerp `stable` by promoting a green snapshot into `channels/stable.lock` + release tags.
- **Never write unmanaged files into `/usr` from `lerp-up`**: `lerp-up` only installs into `/opt/lerp` (plus thin entrypoints in `/usr/local/bin` and `/usr/share/wayland-sessions` / `/etc/pam.d`), and must always respect `is_usr_read_only()` on immutable distributions.
- **Never rename internal upstream CMake targets or C++ symbols across `hyprlerp`, `quicklerp`, or `greetlerp`**: Keep upstream merges/rebases low-friction; isolate native installs with `-DCMAKE_INSTALL_PREFIX=/usr/lib/<name>` (or `OUTPUT_NAME` properties if ever exposed on `PATH`).
- **Never force-push or publish a failing `nightly` build over a working `nightly` release**: Both per-fork `nightly-sync.yml` and the top-level `nightly.yml` publish gate must keep the last green state intact until all checks pass.
- **Keep stock `/usr/bin/Hyprland` and `/usr/bin/quickshell` co-installable with native `/usr` Lerp**: Users must always retain a working stock fallback session entry in their display manager.
