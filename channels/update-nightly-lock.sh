#!/usr/bin/env bash
# Refresh channels/nightly.lock from live git checkouts under --src-root.
set -euo pipefail

SCRIPT_DIR=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
SRC_ROOT=$(CDPATH='' cd -- "$SCRIPT_DIR/../.." && pwd)
LOCK_FILE="$SCRIPT_DIR/nightly.lock"

while [ "$#" -gt 0 ]; do
    case "$1" in
        --src-root)
            SRC_ROOT="${2:?--src-root requires a directory}"
            shift 2
            ;;
        --lock)
            LOCK_FILE="${2:?--lock requires a file path}"
            shift 2
            ;;
        -h|--help)
            cat <<'EOF'
Usage: update-nightly-lock.sh [--src-root <dir>] [--lock <channels/nightly.lock>]
EOF
            exit 0
            ;;
        *)
            printf 'update-nightly-lock.sh: unknown argument: %s\n' "$1" >&2
            exit 2
            ;;
    esac
done

[ -f "$LOCK_FILE" ] || { printf 'update-nightly-lock.sh: missing %s\n' "$LOCK_FILE" >&2; exit 1; }

TMP_OUT=$(mktemp "${TMPDIR:-/tmp}/nightly-lock.XXXXXX")
trap 'rm -f "$TMP_OUT"' EXIT

python3 - "$SRC_ROOT" "$LOCK_FILE" "$TMP_OUT" <<'PY'
import os
import subprocess
import sys
import tomllib

src_root, lock_path, out_path = sys.argv[1:]
with open(lock_path, "rb") as f:
    data = tomllib.load(f)

def git_rev(repo_dir: str, ref: str) -> str | None:
    if not os.path.isdir(os.path.join(repo_dir, ".git")):
        return None
    res = subprocess.run(
        ["git", "-C", repo_dir, "rev-parse", ref],
        stdout=subprocess.PIPE,
        stderr=subprocess.DEVNULL,
        text=True,
    )
    if res.returncode != 0:
        return None
    return res.stdout.strip()

def q(s: str) -> str:
    return '"' + str(s).replace("\\", "\\\\").replace('"', '\\"') + '"'

toolchain = data.get("toolchain") or {}
lines = [
    "# Rolling nightly snapshot of Lerp (6 active repositories: platform, toolkit, shell, settings, 2 upstream forks).",
    "# Updated automatically by .github/workflows/nightly.yml after all gates pass.",
    'channel = "nightly"',
    'lerp_release = "nightly"',
    "",
    "[toolchain]",
    f"qt_min = {q(toolchain.get('qt_min', '6.8.0'))}",
    f"bundled_qt = {q(toolchain.get('bundled_qt', '6.12.1'))}",
]

for name, entry in (data.get("repos") or {}).items():
    repo_dir = os.path.join(src_root, name)
    commit = git_rev(repo_dir, "HEAD") or entry["commit"]
    lines += [
        "",
        f"[repos.{name}]",
        f"branch = {q(entry.get('branch', 'main'))}",
        f"commit = {q(commit)}",
    ]

for name, entry in (data.get("packages") or {}).items():
    repo_dir = os.path.join(src_root, name)
    commit = git_rev(repo_dir, "HEAD") or entry["commit"]
    up_branch = entry["upstream_branch"]
    up_commit = git_rev(repo_dir, f"upstream/{up_branch}") or entry["upstream_commit"]
    lines += [
        "",
        f"[packages.{name}]",
        f"branch = {q(entry['branch'])}",
        f"commit = {q(commit)}",
        f"upstream_repo = {q(entry['upstream_repo'])}",
        f"upstream_branch = {q(up_branch)}",
        f"upstream_commit = {q(up_commit)}",
    ]

with open(out_path, "w", encoding="utf-8") as out:
    out.write("\n".join(lines) + "\n")
PY

stage_tmp=$(mktemp "$(dirname -- "$LOCK_FILE")/.nightly.lock.XXXXXX")
cp "$TMP_OUT" "$stage_tmp"
chmod 0644 "$stage_tmp"
mv -f "$stage_tmp" "$LOCK_FILE"
