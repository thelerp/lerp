#!/usr/bin/env bash
# Offline checks for channels/{nightly,stable}.lock, promote-stable.sh, and update-nightly-lock.sh.
set -euo pipefail

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/lerp-channels-test.XXXXXX")
trap 'rm -rf "$TMP"' EXIT INT TERM

fail() {
    printf 'channels-test: FAIL: %s\n' "$1" >&2
    exit 1
}

# 1. Validate both checked-in lockfiles with tomllib
python3 - "$ROOT/channels/nightly.lock" "$ROOT/channels/stable.lock" <<'PY'
import re, sys, tomllib

sha_re = re.compile(r"^[0-9a-f]{40}$")
for path, expected_ch in ((sys.argv[1], "nightly"), (sys.argv[2], "stable")):
    with open(path, "rb") as f:
        d = tomllib.load(f)
    assert d["channel"] == expected_ch, f"{path}: channel mismatch"
    assert d["toolchain"]["qt_min"]
    assert d["toolchain"]["bundled_qt"]
    for r in ("lerp", "core", "mac", "greeter"):
        e = d["repos"][r]
        assert sha_re.match(e["commit"]), f"{path}: bad commit for repos.{r}"
        if expected_ch == "stable":
            assert e["tag"] == f"lerp-{d['lerp_release']}"
    for p in ("hyprlerp", "quicklerp", "greetlerp"):
        e = d["packages"][p]
        assert sha_re.match(e["commit"]), f"{path}: bad commit for packages.{p}"
        assert sha_re.match(e["upstream_commit"]), f"{path}: bad upstream_commit for packages.{p}"
        assert e["upstream_repo"].startswith("https://")
        assert e["upstream_branch"] in ("main", "master")
        if expected_ch == "stable":
            assert e["tag"] == f"lerp-{d['lerp_release']}"
PY

# 2. Test promote-stable.sh produces valid stable.lock and rejects bad versions
PROMOTED="$TMP/stable.lock"
bash "$ROOT/channels/promote-stable.sh" v9.9.9 --from "$ROOT/channels/nightly.lock" --to "$PROMOTED" >/dev/null
python3 - "$ROOT/channels/nightly.lock" "$PROMOTED" <<'PY'
import sys, tomllib
n = tomllib.load(open(sys.argv[1], "rb"))
s = tomllib.load(open(sys.argv[2], "rb"))
assert s["channel"] == "stable"
assert s["lerp_release"] == "v9.9.9"
assert s["promoted_from"] == "nightly"
for r in ("lerp", "core", "mac", "greeter"):
    assert s["repos"][r]["commit"] == n["repos"][r]["commit"]
    assert s["repos"][r]["tag"] == "lerp-v9.9.9"
for p in ("hyprlerp", "quicklerp", "greetlerp"):
    assert s["packages"][p]["commit"] == n["packages"][p]["commit"]
    assert s["packages"][p]["tag"] == "lerp-v9.9.9"
PY

if bash "$ROOT/channels/promote-stable.sh" "../bad" --from "$ROOT/channels/nightly.lock" --to "$PROMOTED" >/dev/null 2>&1; then
    fail "promote-stable.sh accepted invalid version"
fi

# 3. Test update-nightly-lock.sh updates commits from mock git repos
SRC="$TMP/src"
MOCK_LOCK="$TMP/nightly.lock"
cp "$ROOT/channels/nightly.lock" "$MOCK_LOCK"
for name in lerp core mac greeter hyprlerp quicklerp greetlerp; do
    mkdir -p "$SRC/$name"
    git -C "$SRC/$name" init -q
    git -C "$SRC/$name" config user.email "test@lerp.invalid"
    git -C "$SRC/$name" config user.name "Lerp Test"
    printf '%s\n' "$name" > "$SRC/$name/README"
    git -C "$SRC/$name" add README
    git -C "$SRC/$name" commit -q -m "init $name"
done
bash "$ROOT/channels/update-nightly-lock.sh" --src-root "$SRC" --lock "$MOCK_LOCK"
python3 - "$SRC" "$MOCK_LOCK" <<'PY'
import subprocess, sys, tomllib
src, lock = sys.argv[1:]
d = tomllib.load(open(lock, "rb"))
for name in ("lerp", "core", "mac", "greeter"):
    head = subprocess.check_output(["git", "-C", f"{src}/{name}", "rev-parse", "HEAD"], text=True).strip()
    assert d["repos"][name]["commit"] == head
for name in ("hyprlerp", "quicklerp", "greetlerp"):
    head = subprocess.check_output(["git", "-C", f"{src}/{name}", "rev-parse", "HEAD"], text=True).strip()
    assert d["packages"][name]["commit"] == head
PY

echo "channels: ok"
