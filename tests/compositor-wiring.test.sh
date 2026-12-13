#!/bin/sh
# Offline checks for compositor/ wiring: lockfile pin, shell script syntax,
# hyprlerp-session environment/exec contract, and regression test list integrity.
set -eu

root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/lerp-compositor-wiring.XXXXXX")
trap 'rm -rf "$tmp"' EXIT INT TERM

fail() {
    printf 'compositor-wiring: %s\n' "$1" >&2
    exit 1
}

# 1. Lockfile sources cleanly and pins the expected hyprlerp commit.
lock="$root/compositor/hyprlerp.lock"
[ -f "$lock" ] || fail "missing $lock"
(
    upstream_tag=''
    upstream_commit=''
    fork_branch=''
    fork_commit=''
    # shellcheck disable=SC1090
    . "$lock"
    printf '%s\n' "$upstream_tag" | grep -Eq '^v[0-9]+\.[0-9]+\.[0-9]+(\.[0-9]+)?$' || fail "unexpected upstream_tag: $upstream_tag"
    printf '%s\n' "$upstream_commit" | grep -Eq '^[0-9a-f]{40}$' || fail "unexpected upstream_commit: $upstream_commit"
    [ "$fork_branch" = "main" ] || fail "unexpected fork_branch: $fork_branch"
    printf '%s\n' "$fork_commit" | grep -Eq '^[0-9a-f]{40}$' || fail "unexpected fork_commit: $fork_commit"
)

# 2. Syntax check all compositor shell scripts.
for script in \
    "$root/compositor/build.sh" \
    "$root/compositor/hyprlerp-session" \
    "$root/compositor/install-session.sh" \
    "$root/compositor/run-nested.sh" \
    "$root/compositor/test.sh"; do
    [ -f "$script" ] || fail "missing script: $script"
    sh -n "$script" || fail "syntax check failed: $script"
done

# 3. hyprlerp-session sets LERP_COMPOSITOR, PATH, PKG_CONFIG_PATH and execs
#    start-hyprland with --path <prefix>/bin/Hyprland.
prefix="$tmp/prefix"
mkdir -p "$prefix/bin" "$prefix/share/pkgconfig"
printf '#!/bin/sh\nexit 0\n' > "$prefix/bin/Hyprland"
cat > "$prefix/bin/start-hyprland" <<'EOF'
#!/bin/sh
printf 'LERP_COMPOSITOR=%s\n' "${LERP_COMPOSITOR:-}"
printf 'PATH=%s\n' "${PATH:-}"
printf 'PKG_CONFIG_PATH=%s\n' "${PKG_CONFIG_PATH:-}"
printf 'ARGS=%s\n' "$*"
EOF
chmod +x "$prefix/bin/Hyprland" "$prefix/bin/start-hyprland"

out="$tmp/session.out"
XDG_DATA_HOME="$tmp/data" HYPRLERP_PREFIX="$prefix" PKG_CONFIG_PATH="/existing/pc" \
    "$root/compositor/hyprlerp-session" --extra-arg > "$out"

grep -qx 'LERP_COMPOSITOR=hyprlerp' "$out" || fail "LERP_COMPOSITOR not exported as hyprlerp"
grep -q "^PATH=$prefix/bin:" "$out" || fail "PATH does not start with $prefix/bin:"
grep -qx "PKG_CONFIG_PATH=$prefix/share/pkgconfig:/existing/pc" "$out" || fail "PKG_CONFIG_PATH not prefixed properly"
grep -qx "ARGS=--no-nixgl --path $prefix/bin/Hyprland --extra-arg" "$out" || fail "start-hyprland args mismatch"

# 4. Regression list covers global-shortcut and Liquid layer tests and has no duplicates.
regress="$root/compositor/test/regress.txt"
[ -f "$regress" ] || fail "missing $regress"
for name in \
    globalShortcutDestroyRemovesState \
    globalShortcutHyprctlOutput \
    globalShortcutPressReleaseDispatch \
    liquidLayerRuleAndMaskCache; do
    grep -qx "$name" "$regress" || fail "regress.txt missing $name"
done

dups=$(sort "$regress" | uniq -d)
[ -z "$dups" ] || fail "regress.txt has duplicate entries: $dups"

# 5. hyprlerp-session NVIDIA Optimus guard: skip NVIDIA env on hybrid GPUs,
#    apply when NVIDIA is the only GPU (or LERP_FORCE_NVIDIA=1), and respect user overrides.
cat > "$prefix/bin/start-hyprland" <<'EOF'
#!/bin/sh
printf 'GBM_BACKEND=%s\n' "${GBM_BACKEND:-}"
printf '__GLX_VENDOR_LIBRARY_NAME=%s\n' "${__GLX_VENDOR_LIBRARY_NAME:-}"
printf 'LIBVA_DRIVER_NAME=%s\n' "${LIBVA_DRIVER_NAME:-}"
printf 'NVD_BACKEND=%s\n' "${NVD_BACKEND:-}"
EOF
chmod +x "$prefix/bin/start-hyprland"

nv_mod="$tmp/nvidia_drm"
mkdir -p "$nv_mod" "$tmp/drm-hybrid/card0/device" "$tmp/drm-hybrid/card1/device" \
    "$tmp/drm-only/card0/device"
printf '0x8086\n' > "$tmp/drm-hybrid/card0/device/vendor"
printf '0x10de\n' > "$tmp/drm-hybrid/card1/device/vendor"
printf '0x10de\n' > "$tmp/drm-only/card0/device/vendor"

out_hybrid="$tmp/nvidia-hybrid.out"
env -u GBM_BACKEND -u __GLX_VENDOR_LIBRARY_NAME -u LIBVA_DRIVER_NAME -u NVD_BACKEND -u LERP_FORCE_NVIDIA \
    XDG_DATA_HOME="$tmp/data" HYPRLERP_PREFIX="$prefix" \
    LERP_NVIDIA_DRM_SYSFS="$nv_mod" LERP_DRM_SYSFS="$tmp/drm-hybrid" \
    "$root/compositor/hyprlerp-session" > "$out_hybrid"
grep -qx 'GBM_BACKEND=' "$out_hybrid" || fail "hybrid Optimus unexpectedly forced GBM_BACKEND"
grep -qx '__GLX_VENDOR_LIBRARY_NAME=' "$out_hybrid" || fail "hybrid Optimus unexpectedly forced __GLX_VENDOR_LIBRARY_NAME"

out_only="$tmp/nvidia-only.out"
env -u __GLX_VENDOR_LIBRARY_NAME -u LIBVA_DRIVER_NAME -u NVD_BACKEND -u LERP_FORCE_NVIDIA \
    GBM_BACKEND=custom \
    XDG_DATA_HOME="$tmp/data" HYPRLERP_PREFIX="$prefix" \
    LERP_NVIDIA_DRM_SYSFS="$nv_mod" LERP_DRM_SYSFS="$tmp/drm-only" \
    "$root/compositor/hyprlerp-session" > "$out_only"
grep -qx 'GBM_BACKEND=custom' "$out_only" || fail "hyprlerp-session overwrote user GBM_BACKEND"
grep -qx '__GLX_VENDOR_LIBRARY_NAME=nvidia' "$out_only" || fail "single NVIDIA did not set __GLX_VENDOR_LIBRARY_NAME"
grep -qx 'LIBVA_DRIVER_NAME=nvidia' "$out_only" || fail "single NVIDIA did not set LIBVA_DRIVER_NAME"
grep -qx 'NVD_BACKEND=direct' "$out_only" || fail "single NVIDIA did not set NVD_BACKEND"

out_force="$tmp/nvidia-force.out"
env -u GBM_BACKEND -u __GLX_VENDOR_LIBRARY_NAME -u LIBVA_DRIVER_NAME -u NVD_BACKEND \
    LERP_FORCE_NVIDIA=1 \
    XDG_DATA_HOME="$tmp/data" HYPRLERP_PREFIX="$prefix" \
    LERP_NVIDIA_DRM_SYSFS="$nv_mod" LERP_DRM_SYSFS="$tmp/drm-hybrid" \
    "$root/compositor/hyprlerp-session" > "$out_force"
grep -qx 'GBM_BACKEND=nvidia-drm' "$out_force" || fail "LERP_FORCE_NVIDIA=1 did not set GBM_BACKEND"

# 6. Top-level hyprlerp-session resets failed units, scrubs stale session vars,
#    snapshots/restores baseline systemd --user env, and tears down lerp-session.target
#    on exit, while nested sessions (WAYLAND_DISPLAY set) skip all systemctl calls.
mock_bin="$tmp/mock-systemctl-bin"
mkdir -p "$mock_bin"
sc_log="$tmp/systemctl.log"
cat > "$mock_bin/systemctl" <<EOF
#!/bin/sh
printf '%s\n' "\$*" >> "$sc_log"
if [ "\${1:-}" = "--user" ] && [ "\${2:-}" = "show-environment" ]; then
    printf 'PATH=/usr/bin\nQT_QPA_PLATFORM=xcb\nLANG=en_US.UTF-8\n'
fi
EOF
chmod +x "$mock_bin/systemctl"

: > "$sc_log"
env -u WAYLAND_DISPLAY -u DISPLAY -u HYPRLAND_INSTANCE_SIGNATURE -u LERP_SESSION_SKIP_CLEANUP \
    XDG_RUNTIME_DIR="$tmp" PATH="$mock_bin:$PATH" XDG_DATA_HOME="$tmp/data" HYPRLERP_PREFIX="$prefix" \
    "$root/compositor/hyprlerp-session" >/dev/null
grep -qx -- '--user reset-failed' "$sc_log" \
    || fail "top-level hyprlerp-session did not call systemctl --user reset-failed on startup"
grep -q -- '^--user unset-environment DISPLAY XAUTHORITY WAYLAND_DISPLAY WAYLAND_SOCKET HYPRLAND_INSTANCE_SIGNATURE KDE_FULL_SESSION' "$sc_log" \
    || fail "top-level hyprlerp-session did not scrub stale session vars on startup"
grep -qx -- '--user show-environment' "$sc_log" \
    || fail "top-level hyprlerp-session did not snapshot systemd --user env on startup"
grep -q -- '^--user stop --no-block lerp-session.target' "$sc_log" \
    || fail "top-level hyprlerp-session did not stop lerp-session.target on exit"
grep -q -- '^--user unset-environment WAYLAND_DISPLAY HYPRLAND_INSTANCE_SIGNATURE' "$sc_log" \
    || fail "top-level hyprlerp-session did not unset activation env on exit"
grep -qx -- '--user set-environment -- QT_QPA_PLATFORM=xcb' "$sc_log" \
    || fail "top-level hyprlerp-session did not restore baseline QT_QPA_PLATFORM on exit"
if ls "$tmp"/lerp-session-env.* >/dev/null 2>&1; then
    fail "top-level hyprlerp-session left temp env snapshot file behind"
fi

: > "$sc_log"
WAYLAND_DISPLAY=wayland-0 XDG_RUNTIME_DIR="$tmp" PATH="$mock_bin:$PATH" XDG_DATA_HOME="$tmp/data" HYPRLERP_PREFIX="$prefix" \
    "$root/compositor/hyprlerp-session" >/dev/null
[ ! -s "$sc_log" ] || fail "nested hyprlerp-session unexpectedly ran systemctl cleanup"

echo "compositor-wiring: ok"
