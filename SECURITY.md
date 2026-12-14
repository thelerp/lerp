# Security Policy

This policy covers `thelerp/lerp` and aligns with the organization-wide security policy in [`thelerp/.github`](https://github.com/thelerp/.github/blob/main/SECURITY.md).

## Supported Versions

| Channel / Version | Supported |
| --- | --- |
| Latest `v0.x` stable release (once published) | Best effort |
| Current `nightly` channel & `main` HEAD | Best effort |
| Older commits, forks, and unofficial downstream copies | No |

## Reporting a Vulnerability

Use **GitHub Private Vulnerability Reporting** (*Security → Advisories → Report a vulnerability*) or email `me@dpejoh.com` with `[SECURITY]` in the subject line. Do **not** open a public issue for an unpatched vulnerability.

Please include:
- The commit SHA (`git rev-parse HEAD`) or release tag and affected file/binary;
- The distribution, Qt/Wayland stack, and whether SELinux/AppArmor is enforcing;
- A minimal reproduction without credentials, tokens, or personal paths;
- Impact assessment and any suggested fix.

## Trust Model & Release Verification

- **Bundled releases & `lerp-up`:** Official releases publish `SHA256SUMS`, Minisign signatures (`.minisig`), and GitHub SLSA Build Provenance Attestations (`actions/attest-build-provenance`). `lerp-up` verifies the embedded Minisign public key over `release-manifest.json` before extracting archives; `packaging/install.sh` verifies SHA-256 checksums and supports `--require-signature` for Minisign / `gh attestation verify`.
- **Checkout installer (`install.sh` / `uninstall.sh`):** Runs as the current user, never invokes `sudo`, writes only within XDG roots, and keeps backups under `$XDG_STATE_HOME/lerp/backups/`.
- **Privileged surfaces:**
  - `lerp-syshelper` uses Polkit (`allow_active=auth_admin_keep`), `O_NOFOLLOW | O_CLOEXEC`, and caller bus-name checks.
  - `greetlerp` runs as root for PAM/VT handover and launches the greeter UI as the unprivileged `greeter` user.
  - Lock and greeter UIs run as separate Quickshell processes isolated from desktop shell services.
- **Plugins:** QML plugins run in-process and are **not** sandboxed. Manifest capabilities are review metadata, not enforcement.
- **No telemetry:** Lerp collects zero telemetry, analytics, or automatic crash uploads.

## Out of Scope

- Cosmetic Look styling or theme differences.
- Capabilities explicitly declared by a user-enabled third-party plugin.
- Vulnerabilities originating solely in third-party user apps or upstream distros.

## Recovery & Rollback

- Bundled installs: `lerp-up rollback` / `lerp-up uninstall`.
- Checkout installs: `lerp-update --rollback` and `$XDG_STATE_HOME/lerp/backups/`.
