#!/usr/bin/env bash
# Offline tests for packaging/release-inputs.py: deterministic input hashes,
# invalidation on targeted edits, and fail-closed reuse validation.
set -euo pipefail

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
SCRIPT="$ROOT/packaging/release-inputs.py"

fail() {
    printf 'release-inputs: FAIL: %s\n' "$*" >&2
    exit 1
}

tmp=$(mktemp -d "${TMPDIR:-/tmp}/lerp-release-inputs.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

# Create tiny local sibling repos for LERP_ORG_URL=file://...
# (intentionally omit optional lerp-media / lerp-sysmon first to test graceful optional handling)
org="$tmp/org"
mkdir -p "$org"
for repo in shell hyprlerp greetlerp lerpkit settings files capture photos calculator editor archive; do
    git init -q --initial-branch=main "$org/$repo.git"
    git -C "$org/$repo.git" config user.email "test@example.com"
    git -C "$org/$repo.git" config user.name "Test"
    printf '%s v1\n' "$repo" >"$org/$repo.git/README.md"
    git -C "$org/$repo.git" add README.md
    git -C "$org/$repo.git" commit -qm "init $repo"
done

# 1. Resolve nightly plan against current lerp repo (with missing prev release -> no reuse)
out1="$tmp/out1.txt"
LERP_ORG_URL="file://$org" \
NIGHTLY_RELEASE_BASE="$tmp/empty-nightly" \
    python3 "$SCRIPT" --lerp-dir "$ROOT" --channel nightly --version nightly --github-output "$out1"

grep -q '^channel=nightly$' "$out1" || fail "expected channel=nightly"
grep -q '^reuse_runtime=false$' "$out1" || fail "missing INPUT_HASHES should disable runtime reuse"
grep -q '^reuse_assets=false$' "$out1" || fail "missing INPUT_HASHES should disable assets reuse"
grep -q '^reuse_installer=false$' "$out1" || fail "missing INPUT_HASHES should disable installer reuse"
grep -q '^run_verify_native=true$' "$out1" || fail "missing INPUT_HASHES should run verify-native"

# 2. Seed matching INPUT_HASHES.json + SHA256SUMS -> all 3 layers reuse & verify-native skips
rt_hash=$(sed -n 's/^runtime_input_hash=//p' "$out1")
as_hash=$(sed -n 's/^assets_input_hash=//p' "$out1")
inst_hash=$(sed -n 's/^installer_input_hash=//p' "$out1")
nat_hash=$(sed -n 's/^native_input_hash=//p' "$out1")

rt_sha="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
as_sha="bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
inst_sha="cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc"

prev="$tmp/prev-nightly"
mkdir -p "$prev"
cat >"$prev/INPUT_HASHES.json" <<EOF
{
  "schema_version": 1,
  "runtime_input_hash": "$rt_hash",
  "assets_input_hash": "$as_hash",
  "installer_input_hash": "$inst_hash",
  "native_input_hash": "$nat_hash",
  "native_verified": true,
  "artifacts": {
    "runtime": { "name": "lerp-runtime-x86_64.tar.zst", "sha256": "$rt_sha" },
    "assets": { "name": "lerp-assets-nightly.tar.zst", "sha256": "$as_sha" },
    "installer": { "name": "lerp-up-x86_64-linux-musl", "sha256": "$inst_sha" }
  }
}
EOF
cat >"$prev/SHA256SUMS" <<EOF
$rt_sha  lerp-runtime-x86_64.tar.zst
$as_sha  lerp-assets-nightly.tar.zst
$inst_sha  lerp-up-x86_64-linux-musl
EOF

out2="$tmp/out2.txt"
LERP_ORG_URL="file://$org" \
NIGHTLY_RELEASE_BASE="$prev" \
    python3 "$SCRIPT" --lerp-dir "$ROOT" --channel nightly --version nightly --github-output "$out2"

grep -q '^reuse_runtime=true$' "$out2" || fail "matching nightly should reuse runtime"
grep -q "^reused_runtime_sha256=$rt_sha\$" "$out2" || fail "wrong reused_runtime_sha256"
grep -q '^reuse_assets=true$' "$out2" || fail "matching nightly should reuse assets"
grep -q '^reuse_installer=true$' "$out2" || fail "matching nightly should reuse installer"
grep -q '^run_verify_native=false$' "$out2" || fail "matching nightly should skip verify-native"

# 3. --force-rebuild and stable channel never reuse and always run verify-native
out_force="$tmp/out_force.txt"
LERP_ORG_URL="file://$org" \
NIGHTLY_RELEASE_BASE="$prev" \
    python3 "$SCRIPT" --lerp-dir "$ROOT" --channel nightly --version nightly --force-rebuild --github-output "$out_force"
grep -q '^reuse_runtime=false$' "$out_force" || fail "--force-rebuild reused runtime"
grep -q '^run_verify_native=true$' "$out_force" || fail "--force-rebuild skipped verify-native"

out_stable="$tmp/out_stable.txt"
LERP_ORG_URL="file://$org" \
NIGHTLY_RELEASE_BASE="$prev" \
    python3 "$SCRIPT" --lerp-dir "$ROOT" --channel stable --version v0.1.0 --github-output "$out_stable"
grep -q '^reuse_runtime=false$' "$out_stable" || fail "stable channel reused runtime"
grep -q '^run_verify_native=true$' "$out_stable" || fail "stable channel skipped verify-native"

# 4. Advancing files only invalidates runtime while keeping assets, installer, and native unchanged
printf 'files v2\n' >"$org/files.git/README.md"
git -C "$org/files.git" add README.md
git -C "$org/files.git" commit -qm "update files"

out_files="$tmp/out_files.txt"
LERP_ORG_URL="file://$org" \
NIGHTLY_RELEASE_BASE="$prev" \
    python3 "$SCRIPT" --lerp-dir "$ROOT" --channel nightly --version nightly --github-output "$out_files"
grep -q '^reuse_runtime=false$' "$out_files" || fail "files edit must invalidate runtime"
grep -q '^reuse_assets=true$' "$out_files" || fail "files-only edit should still reuse assets"
grep -q '^reuse_installer=true$' "$out_files" || fail "files-only edit should still reuse installer"
grep -q '^run_verify_native=false$' "$out_files" || fail "files-only edit should skip verify-native"

# 5. Advancing hyprlerp invalidates runtime + native while keeping assets + installer reused
printf 'hyprlerp v2\n' >"$org/hyprlerp.git/README.md"
git -C "$org/hyprlerp.git" add README.md
git -C "$org/hyprlerp.git" commit -qm "update hyprlerp"

out_hypr="$tmp/out_hypr.txt"
LERP_ORG_URL="file://$org" \
NIGHTLY_RELEASE_BASE="$prev" \
    python3 "$SCRIPT" --lerp-dir "$ROOT" --channel nightly --version nightly --github-output "$out_hypr"
grep -q '^reuse_runtime=false$' "$out_hypr" || fail "hyprlerp edit must invalidate runtime"
grep -q '^reuse_assets=true$' "$out_hypr" || fail "hyprlerp edit should still reuse assets"
grep -q '^reuse_installer=true$' "$out_hypr" || fail "hyprlerp edit should still reuse installer"
grep -q '^run_verify_native=true$' "$out_hypr" || fail "hyprlerp edit must run verify-native"

# 5b. Advancing lerpkit or a native app repo invalidates runtime while keeping assets + installer reused
printf 'lerpkit v2\n' >"$org/lerpkit.git/README.md"
git -C "$org/lerpkit.git" add README.md
git -C "$org/lerpkit.git" commit -qm "update lerpkit"

out_lk="$tmp/out_lk.txt"
LERP_ORG_URL="file://$org" \
NIGHTLY_RELEASE_BASE="$prev" \
    python3 "$SCRIPT" --lerp-dir "$ROOT" --channel nightly --version nightly --github-output "$out_lk"
grep -q '^reuse_runtime=false$' "$out_lk" || fail "lerpkit edit must invalidate runtime"
grep -q '^reuse_assets=true$' "$out_lk" || fail "lerpkit edit should still reuse assets"
grep -q '^reuse_installer=true$' "$out_lk" || fail "lerpkit edit should still reuse installer"
grep -q '^lerp_media_ref=$' "$out_lk" || fail "missing optional lerp-media should resolve to empty ref"

# 6. Mismatched SHA256SUMS fails closed (never reuses unverified digest)
printf '%s  lerp-runtime-x86_64.tar.zst\n' "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd" >"$prev/SHA256SUMS"
out_tamper="$tmp/out_tamper.txt"
LERP_ORG_URL="file://$org" \
NIGHTLY_RELEASE_BASE="$prev" \
    python3 "$SCRIPT" --lerp-dir "$ROOT" --channel nightly --version nightly --github-output "$out_tamper"
grep -q '^reuse_runtime=false$' "$out_tamper" || fail "SHA256SUMS mismatch must disable runtime reuse"

echo "release-inputs: ok"