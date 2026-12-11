# Updating, releasing and rolling back

Source checkouts update straight from git; prebuilt release bundles update with `lerp-up`
against a local ledger. This page covers the update and export commands, the local release
helper, and the rollback paths. Installing is in [`install.md`](install.md).

## Update and export commands

| Command | Direction | Use it when |
| --- | --- | --- |
| `lerp update` | dispatcher (`lerp-up` or `lerp-update`) | You want the right updater chosen automatically. |
| `lerp-up update` | prebuilt bundle → live install | You installed a prebuilt release bundle. |
| `bin/lerp-update` | remote git → checkout → live session | You run from a git checkout and want a newer commit. |
| `bin/lerp-repo export` | live machine → checkout | You maintain the desktop config and want to export local state. |

`lerp update` and `lerp doctor` both route to `lerp-up` when `$XDG_STATE_HOME/lerp/ledger.json`
and `lerp-up` are present, falling back to `bin/lerp-update` or the built-in session check
otherwise, and print the selected backend on stderr.

`bin/lerp-repo export` runs `scripts/export.sh`. It reads `$XDG_CONFIG_HOME`, sanitizes `config.json`
and `env`, strips the `hyprland.lua` user block and writes the checkout. It never writes to the
live machine: it is not the pull/apply updater. Review the diff and commit.

## Update a checkout

Run the checkout copy, set `LERP_ROOT` to the clone, or run the installed copy from
inside the clone; otherwise the helper refuses rather than guessing a directory. It never invents
a remote.

```sh
bin/lerp-update --check       # read-only: no fetch, no writes
bin/lerp-update --dry-run
bin/lerp-update
```

`--check` reports the branch, HEAD, remote, upstream, tree state and the previous update. It fails
when there is no git remote (`git -C "$ROOT" remote add origin <url>`), no upstream and no
`--branch`/`--ref`, tracked changes (commit, stash or `--allow-dirty`), or no `install.sh`.

The apply path:

1. Backs up `$XDG_CONFIG_HOME/lerp` to
   `$XDG_STATE_HOME/lerp/backups/update-<stamp>/lerp-config.tar` (or a `cp -a` copy
   without `tar`) and reports the size.
2. Fetches and fast-forwards: `git pull --ff-only` by default; `--branch NAME` pulls
   `<remote> NAME`; `--ref REF` resolves `refs/remotes/<remote>/REF`, then local `REF`, then
   `<remote>/REF`, and merges only fast-forward. A stale local branch cannot shadow the fetch.
3. Stops if HEAD did not move (no reinstall, restart or state write).
4. Records `prev_head`, `prev_branch`, `stamp`, `ref` and `from_version` in
   `$XDG_STATE_HOME/lerp/update-state`.
5. Runs `./install.sh --skip-deps --no-start`.
6. Runs `lerp-reload` unless `--no-restart`. Outside a live Hyprland session it says so. Never
   a plain `hyprctl reload` (see the warning in [`install.md`](install.md#4-first-start)).

Failure handling: a dirty tree is rejected before any fetch; `--ff-only` reports divergence rather
than merging. If `install.sh` fails after the pull, the checkout stays at the new HEAD and the
backup remains; fix the build and re-run, or roll back. The updater never pushes and never resets
except in `--rollback`.

| Flag | Effect |
| --- | --- |
| `--check` | Read-only preflight. |
| `--dry-run` | Print the plan; change nothing. |
| `--no-restart` | Skip `lerp-reload`. |
| `--allow-dirty` | Do not reject tracked changes up front; git may still refuse the pull. |
| `--ref REF` / `--branch NAME` | Fetch and fast-forward to that ref or branch. |
| `--rollback` | Reset to the recorded previous HEAD, then reinstall. |
| `--force` | Let `--rollback` reset over uncommitted tracked changes. Destructive. |
| `--yes` | Confirm `--rollback` without the prompt. |

## Rollback

```sh
bin/lerp-update --rollback --dry-run
bin/lerp-update --rollback
```

Rollback is a **git reset plus reinstall**, not a package transaction. It reads `prev_head`
(failing clearly if no update is recorded or the commit is gone), shows both HEADs, backs up the
current config again, refuses tracked changes unless `--force`, and requires typing `rollback`
unless `--yes`. It then runs `git reset --hard <prev_head>`, the installer, and
`lerp-reload`, and records `rolled_back_from`, `rolled_back_to` and `stamp`.

There is only **one** recorded update, not a history. Roll back one step at a time.

Config backups are restored with `lerp-restore`. It writes a `backups/restore-<stamp>/` safety
copy before replacing anything:

```sh
lerp-restore --list
lerp-restore --latest --dry-run
lerp-restore --latest
```

It does not reset the checkout; use `--rollback` for code. To extract an update archive by hand,
close the shell first; this overwrites the `lerp` config directory:

```sh
tar -C "$XDG_CONFIG_HOME" -xf \
  "$XDG_STATE_HOME/lerp/backups/update-<stamp>/lerp-config.tar"
```

## Local release artefacts

`scripts/release.sh` builds a tarball and checksums locally. It does not upload, tag a remote or
use the network.

```sh
scripts/release.sh --dry-run
scripts/release.sh --tag v1.0.0
scripts/release.sh --checksums
```

- Requires a git checkout with a clean working tree.
- `--tag VERSION` refuses an existing tag, creates an annotated tag (`git tag -s` when GPG works,
  otherwise `git tag -a` with a warning) and archives `HEAD`.
- Without `--tag`, the version comes from `[project].version` in `manifest.toml`; no tag is made.
- Writes `dist/lerp-<version>.tar.gz` (`git archive`) and `dist/SHA256SUMS`.
  `--checksums` only rewrites the sums for existing tarballs.

`dist/` is git-ignored. Verify with `cd dist && sha256sum -c SHA256SUMS`, and the tag with
`git tag -v v1.0.0`. An unsigned annotated tag is the expected result without a usable GPG key;
do not claim a signature unless `git tag -v` verifies one. Publishing is manual. See
[`../SECURITY.md`](../SECURITY.md) for the support and reporting policy.

## System-level snapshots (optional)

Nothing here installs or configures snapshots. A snapshot before `bin/lerp-update` or
`lerp-up update` is a useful extra layer if you want a full filesystem fallback outside git.
Make sure your config directory is inside the snapshot if it sits on a separate subvolume.

## Known gaps

- No automatic background updater or signature chain on source checkouts.
- `bin/lerp-update` keeps only one recorded rollback step (`prev_head`), not a multi-step history.
- No config-schema rollback beyond the git reset and the installer/updater backup.
