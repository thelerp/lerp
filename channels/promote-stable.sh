#!/usr/bin/env bash
# Promote a green channels/nightly.lock snapshot into channels/stable.lock
# and optionally create annotated lerp-<vX.Y.Z> tags across all 6 repositories.
set -euo pipefail

SCRIPT_DIR=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
FROM_LOCK="$SCRIPT_DIR/nightly.lock"
TO_LOCK="$SCRIPT_DIR/stable.lock"
ROOT_DIR=$(CDPATH='' cd -- "$SCRIPT_DIR/../.." && pwd)
TAG_REPOS=0
DRY_RUN=0
VERSION=""

usage() {
    cat <<'EOF'
Usage: promote-stable.sh <vX.Y.Z> [--from <nightly.lock>] [--to <stable.lock>] [--root-dir <workspace>] [--tag-repos] [--dry-run]
EOF
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --from)
            FROM_LOCK="${2:?--from requires a file path}"
            shift 2
            ;;
        --to)
            TO_LOCK="${2:?--to requires a file path}"
            shift 2
            ;;
        --root-dir)
            ROOT_DIR="${2:?--root-dir requires a directory}"
            shift 2
            ;;
        --tag-repos)
            TAG_REPOS=1
            shift
            ;;
        --dry-run)
            DRY_RUN=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        -*)
            printf 'promote-stable.sh: unknown option: %s\n' "$1" >&2
            exit 2
            ;;
        *)
            if [ -z "$VERSION" ]; then
                VERSION="$1"
                shift
            else
                printf 'promote-stable.sh: unexpected argument: %s\n' "$1" >&2
                exit 2
            fi
            ;;
    esac
done

[ -n "$VERSION" ] || { usage >&2; exit 2; }
if ! printf '%s\n' "$VERSION" | grep -Eq '^v[0-9]+\.[0-9]+\.[0-9]+([.-][0-9A-Za-z._-]+)?$'; then
    printf 'promote-stable.sh: invalid version %s (expected vX.Y.Z)\n' "$VERSION" >&2
    exit 1
fi
[ -f "$FROM_LOCK" ] || { printf 'promote-stable.sh: missing source lockfile %s\n' "$FROM_LOCK" >&2; exit 1; }

TAG_NAME="lerp-${VERSION}"
TMP_OUT=$(mktemp "${TMPDIR:-/tmp}/stable-lock.XXXXXX")
trap 'rm -f "$TMP_OUT"' EXIT

python3 - "$FROM_LOCK" "$TMP_OUT" "$VERSION" "$TAG_NAME" <<'PY'
import re
import sys
import tomllib

src_path, dst_path, ver, tag_name = sys.argv[1:]
with open(src_path, "rb") as f:
    data = tomllib.load(f)

sha_re = re.compile(r"^[0-9a-f]{40}$")
required_repos = ("lerp", "lerpkit", "shell", "settings")
required_pkgs = ("hyprlerp", "greetlerp")

repos = data.get("repos") or {}
pkgs = data.get("packages") or {}
toolchain = data.get("toolchain") or {}
qt_min = toolchain.get("qt_min", "6.8.0")
bundled_qt = toolchain.get("bundled_qt", "6.12.1")

for name in required_repos:
    entry = repos.get(name)
    if not isinstance(entry, dict) or not sha_re.match(str(entry.get("commit", ""))):
        raise SystemExit(f"promote-stable.sh: invalid or missing commit for repos.{name} in {src_path}")

for name in required_pkgs:
    entry = pkgs.get(name)
    if not isinstance(entry, dict) or not sha_re.match(str(entry.get("commit", ""))):
        raise SystemExit(f"promote-stable.sh: invalid or missing commit for packages.{name} in {src_path}")
    for key in ("branch", "upstream_repo", "upstream_branch", "upstream_commit"):
        if not entry.get(key):
            raise SystemExit(f"promote-stable.sh: missing packages.{name}.{key} in {src_path}")

def q(s: str) -> str:
    return '"' + str(s).replace("\\", "\\\\").replace('"', '\\"') + '"'

lines = [
    "# Promoted frozen stable snapshot of Lerp (6 active repositories: platform, toolkit, shell, settings, 2 upstream forks).",
    "# Generated from channels/nightly.lock via channels/promote-stable.sh.",
    'channel = "stable"',
    f"lerp_release = {q(ver)}",
    'promoted_from = "nightly"',
    "",
    "[toolchain]",
    f"qt_min = {q(qt_min)}",
    f"bundled_qt = {q(bundled_qt)}",
]

for name in required_repos:
    entry = repos[name]
    lines += [
        "",
        f"[repos.{name}]",
        f"branch = {q(entry.get('branch', 'main'))}",
        f"tag = {q(tag_name)}",
        f"commit = {q(entry['commit'])}",
    ]

for name in required_pkgs:
    entry = pkgs[name]
    lines += [
        "",
        f"[packages.{name}]",
        f"branch = {q(entry['branch'])}",
        f"tag = {q(tag_name)}",
        f"commit = {q(entry['commit'])}",
        f"upstream_repo = {q(entry['upstream_repo'])}",
        f"upstream_branch = {q(entry['upstream_branch'])}",
        f"upstream_commit = {q(entry['upstream_commit'])}",
    ]

with open(dst_path, "w", encoding="utf-8") as out:
    out.write("\n".join(lines) + "\n")
PY

if [ "$DRY_RUN" = 1 ]; then
    printf '[dry-run] write %s:\n' "$TO_LOCK"
    cat "$TMP_OUT"
else
    mkdir -p -- "$(dirname -- "$TO_LOCK")"
    stage_tmp=$(mktemp "$(dirname -- "$TO_LOCK")/.stable.lock.XXXXXX")
    cp "$TMP_OUT" "$stage_tmp"
    chmod 0644 "$stage_tmp"
    mv -f "$stage_tmp" "$TO_LOCK"
    printf 'Promoted %s -> %s (%s)\n' "$FROM_LOCK" "$TO_LOCK" "$VERSION"
fi

if [ "$TAG_REPOS" = 1 ]; then
    while IFS=' ' read -r name commit; do
        repo_dir="$ROOT_DIR/$name"
        [ -d "$repo_dir/.git" ] || { printf 'promote-stable.sh: missing git repo %s\n' "$repo_dir" >&2; exit 1; }
        if [ "$DRY_RUN" = 1 ]; then
            printf '[dry-run] git -C %s tag -a %s %s -m %s\n' "$repo_dir" "$TAG_NAME" "$commit" "Lerp $VERSION"
        else
            git -C "$repo_dir" tag -f -a "$TAG_NAME" "$commit" -m "Lerp $VERSION"
        fi
    done < <(python3 - "$TMP_OUT" <<'PY'
import sys, tomllib
d = tomllib.load(open(sys.argv[1], "rb"))
for sec in ("repos", "packages"):
    for k, v in d[sec].items():
        print(k, v["commit"])
PY
    )
fi
