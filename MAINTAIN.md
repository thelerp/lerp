# Maintaining Lerp

Runbook for releasing, updating forks, and maintaining `thelerp/lerp`.

## Repository Map

| Repository | Role | Default Branch | License |
| --- | --- | --- | --- |
| `thelerp/lerp` | Desktop engine, `core/` (`Lerp.*` SDK), `greeter/` backend, installer (`lerp-up`), packaging | `main` | `GPL-3.0-or-later` |
| `thelerp/mac` | macOS-inspired Look implementing `look.toml` | `main` | `GPL-3.0-or-later` / `OFL-1.1` |
| `thelerp/hyprlerp` | Hyprland compositor fork (in-tree titlebars + `lerp-blur-v1`) | `main` | `BSD-3-Clause` |
| `thelerp/quicklerp` | Quickshell fork (PAM/IPC/Wayland fixes) | `main` | `LGPL-3.0-only` |
| `thelerp/greetlerp` | `greetd` fork (opt-in Wayland seamless handover) | `main` | `GPL-3.0-only` |
| `thelerp/.github` | Org-wide profile, `SECURITY.md`, `CODE_OF_CONDUCT.md`, `AI_POLICY.md`, templates | `main` | `CC0-1.0` / `GPL-3.0-or-later` |

## Cutting a Stable Release (`vX.Y.Z`)

1. Bump the root `VERSION` file (and `packaging/installer/Cargo.toml`) to `X.Y.Z`.
2. Run `python3 packaging/sync.py` and verify `python3 packaging/sync.py --check`.
3. Run all offline suites locally:
   ```sh
   sh tests/run.sh
   (cd core && sh tests/run.sh)
   (cd greeter && sh tests/run.sh)
   (cd packaging/installer && cargo test --locked)
   ```
4. Freeze `channels/stable.lock` with the verified 40-char commit SHAs for `mac`, `hyprlerp`, `quicklerp`, and `greetlerp`, and verify `cmp -s ../hyprlerp/protocols/lerp-blur-v1.xml core/settings-core/protocols/lerp-blur-v1.xml`.
5. Commit, sign, and push tag `vX.Y.Z`. `.github/workflows/release.yml` runs `verify-integration`, builds the bundles + static `lerp-up`, runs the 6-distro E2E and 4-distro native packaging matrices, signs release artifacts with Minisign (when `MINISIGN_SECRET_KEY` is configured in the `release` environment), attaches `actions/attest-build-provenance` attestations, and publishes the release.
6. Update AUR `lerp-bin`:
   ```sh
   packaging/aur/update-aur.sh vX.Y.Z --push
   ```
7. Build the 5 offline Fedora COPR specs under `packaging/copr/` in order (`hyprlerp`, `quicklerp`, `greetlerp` → `lerp` → `lerp-look-mac`).

## Syncing Upstream Forks

- `hyprlerp`: `.github/workflows/nightly-sync.yml` opens an automated PR tracking upstream Hyprland; merge only after `ci.yaml` (`hyprland_gtests` + `clang-format`) is green and `protocols/lerp-blur-v1.xml` matches `lerp/core/settings-core/protocols/lerp-blur-v1.xml`.
- `quicklerp` & `greetlerp`: rebase `main` on `upstream`, run `ctest` / `cargo test --workspace --locked`, and verify via `release.yml`'s `verify-integration` and `verify-distros` gates.
