#!/bin/sh
# End-to-end headless verification script executed inside each target distro container.
# Expects staged release files in /dist (or $1):
#   install.sh, lerp-up-x86_64-linux-musl[.sha256],
#   lerp-runtime-x86_64.tar.zst[.sha256],
#   lerp-desktop-*.tar.zst[.sha256],
#   lerp-assets-*.tar.zst[.sha256],
#   and optionally release-manifest.json (with local filenames).
# Optional env:
#   MANIFEST_V2: path or URL to a second manifest to test `lerp-up update` end-to-end.
set -eu

DIST_DIR="${1:-/dist}"
LERP_UP="$DIST_DIR/lerp-up-x86_64-linux-musl"

# The artifact round-trip drops the executable bit and /dist is read-only,
# so run lerp-up from a local copy.
cp "$LERP_UP" /tmp/lerp-up
chmod +x /tmp/lerp-up
LERP_UP=/tmp/lerp-up
DATA_HOME="${XDG_DATA_HOME:-$HOME/.local/share}"

step() {
    printf '=== [verify-distro] %s ===\n' "$*"
}

check_doctor_healthy() {
    doc_out=$(/usr/local/bin/lerp-up doctor)
    printf '%s\n' "$doc_out"
    printf '%s\n' "$doc_out" | grep -q 'Doctor result: HEALTHY' \
        || { echo "ERROR: lerp-up doctor did not report HEALTHY" >&2; exit 1; }
}

check_ldd_clean() {
    target=$1
    [ -e "$target" ] || { echo "ERROR: missing ELF for ldd check: $target" >&2; exit 1; }
    ldd_out=$(env -u LD_LIBRARY_PATH ldd -r "$target" 2>&1 || true)
    if printf '%s\n' "$ldd_out" | grep -qE 'not found|undefined symbol'; then
        echo "ERROR: ldd -r failed for $target:" >&2
        printf '%s\n' "$ldd_out" | grep -E 'not found|undefined symbol' >&2
        exit 1
    fi
}

step "Host OS"
if [ -r /etc/os-release ]; then
    grep -E '^(PRETTY_NAME|ID|VERSION_ID)=' /etc/os-release || true
fi

step "1. Bootstrap install via install.sh (with --greeter)"
if [ -f "$DIST_DIR/release-manifest.json" ]; then
    sh "$DIST_DIR/install.sh" --local-dir "$DIST_DIR" -- \
        --profile core --config-mode isolated --greeter --yes
else
    desktop=$(ls "$DIST_DIR"/lerp-desktop-*.tar.zst | head -n 1)
    assets=$(ls "$DIST_DIR"/lerp-assets-*.tar.zst | head -n 1)
    sh "$DIST_DIR/install.sh" --local-dir "$DIST_DIR" -- \
        --local-runtime "$DIST_DIR/lerp-runtime-x86_64.tar.zst" \
        --local-desktop "$desktop" \
        --local-assets "$assets" \
        --profile core --config-mode isolated --greeter --yes
fi

step "2. Verify persisted lerp-up binary & run doctor"
PERSISTED_LERP_UP="${HOME}/.local/bin/lerp-up"
[ -x "$PERSISTED_LERP_UP" ] || { echo "ERROR: lerp-up was not persisted to $PERSISTED_LERP_UP" >&2; exit 1; }
[ -x /usr/local/bin/lerp-up ] || { echo "ERROR: lerp-up was not installed to /usr/local/bin/lerp-up" >&2; exit 1; }
check_doctor_healthy

step "3. Verify bundled runtime binaries (LD_LIBRARY_PATH unset)"
unset LD_LIBRARY_PATH || true
RT="/opt/lerp/current"
[ -d "$RT/bin" ] || RT="/opt/lerp/current/runtime"

ICON_CACHE_BIN="$RT/bin/lerp-icon-cache"

"$RT/bin/Hyprland" --version
QT_QPA_PLATFORM=offscreen "$RT/bin/lerp-greeter" --version
QT_QPA_PLATFORM=offscreen /usr/local/bin/lerp-greeter --version
QT_QPA_PLATFORM=offscreen "$RT/bin/lerp-lock" --version
"$RT/bin/lerp-dev" sounds --help >/dev/null
"$ICON_CACHE_BIN" --help >/dev/null
"$RT/bin/lerp-config-ctl" --help >/dev/null

step "4. Verify deployed runtime, LerpKit plugins, ldd -r & assets"
for req in \
    "$RT/bin/qt.conf" \
    "$RT/plugins/platforms/libqoffscreen.so" \
    "$RT/plugins/imageformats/libqsvg.so" \
    "$DATA_HOME/icons/MacOS-Like-Light/index.theme" \
    "$DATA_HOME/icons/MacOS-Like-Dark/index.theme"; do
    if [ ! -e "$req" ]; then
        echo "ERROR: missing expected deployed file: $req" >&2
        exit 1
    fi
done

for elf in \
    "$RT/bin/Hyprland" \
    "$RT/bin/lerp-shell" \
    "$RT/bin/lerp-shell-ctl" \
    "$RT/bin/lerp-settingsd" \
    "$RT/bin/lerp-config-ctl" \
    "$RT/bin/lerp-dialog-fallback" \
    "$RT/bin/lerp-greeter" \
    "$RT/bin/lerp-lock" \
    "$RT/bin/lerpkit-pool" \
    "$RT/bin/lerpkit-worker" \
    "$RT/bin/lerpkit-launch" \
    "$RT/lib/liblerpkit.so.1" \
    "$RT/lib/liblerpkit-qt-shim.so.1" \
    "$RT/lib/liblerp-settings-core.so" \
    "$RT/lib/liblerp-files-core.so" \
    "$RT/lib/liblerp-system-core.so" \
    "$RT/lib/liblerp-system-bridges.so"; do
    check_ldd_clean "$elf"
done

plugin_count=0
for plugin in "$RT"/lib/lerpkit/liblerpkit-*.so; do
    [ -e "$plugin" ] || continue
    plugin_count=$((plugin_count + 1))
    check_ldd_clean "$plugin"
done
echo "  Verified $plugin_count LerpKit app plugins with ldd -r"
[ "$plugin_count" -ge 1 ] || { echo "ERROR: no LerpKit app plugins found in $RT/lib/lerpkit/" >&2; exit 1; }

step "5. Verify Clear icon generation"
"$ICON_CACHE_BIN" --ensure-clear
for variant in Light Dark; do
    out_dir="$DATA_HOME/icons/MacOS-Like-Clear-$variant"
    [ -f "$out_dir/index.theme" ] || { echo "ERROR: missing $out_dir/index.theme" >&2; exit 1; }
    png_count=$(find "$out_dir/apps/192" -type f -name '*.png' 2>/dev/null | wc -l)
    echo "  MacOS-Like-Clear-$variant: $png_count app PNGs"
    [ "$png_count" -ge 100 ] || { echo "ERROR: too few generated PNGs in $out_dir ($png_count)" >&2; exit 1; }
    if [ -e "$out_dir/places" ]; then
        echo "ERROR: Clear theme unexpectedly generated places/ in $out_dir" >&2
        exit 1
    fi
done
# Second run exercises the fast fingerprint noop path.
"$ICON_CACHE_BIN" --ensure-clear

step "5b. Verify Wayland session entry & greetd greeter"
[ -f /usr/share/wayland-sessions/lerp.desktop ] || { echo "ERROR: missing /usr/share/wayland-sessions/lerp.desktop" >&2; exit 1; }
grep -q '^Name=Lerp$' /usr/share/wayland-sessions/lerp.desktop || { echo "ERROR: lerp.desktop Name is not Lerp" >&2; exit 1; }
if [ -e /usr/share/wayland-sessions/lerp-session.desktop ]; then
    echo "ERROR: duplicate /usr/share/wayland-sessions/lerp-session.desktop installed alongside lerp.desktop" >&2
    exit 1
fi
[ -L /usr/local/bin/lerp-greeter ] || { echo "ERROR: /usr/local/bin/lerp-greeter should be a symlink into /opt/lerp/" >&2; exit 1; }
for greq in \
    /etc/greetd/config.toml \
    /usr/share/lerp-greeter/hyprland.lua \
    /usr/local/bin/lerp-greeter \
    /usr/local/bin/lerp-greeter-session \
    /usr/local/bin/lerp-greeter-run \
    /usr/local/bin/lerp-greeter-sync; do
    [ -e "$greq" ] || { echo "ERROR: missing greeter file: $greq" >&2; exit 1; }
done
grep -q '^vt = next$' /etc/greetd/config.toml || { echo "ERROR: /etc/greetd/config.toml does not set vt = next" >&2; exit 1; }
grep -q 'command = "/usr/local/bin/lerp-greeter-session"' /etc/greetd/config.toml || { echo "ERROR: /etc/greetd/config.toml missing lerp-greeter-session" >&2; exit 1; }

greeter_user=""
for cand in greeter _greetd greetd; do
    if id -u "$cand" >/dev/null 2>&1; then
        greeter_user=$cand
        break
    fi
done
[ -n "$greeter_user" ] || { echo "ERROR: no greeter system user found (greeter/_greetd/greetd)" >&2; exit 1; }
echo "  Greeter user: $greeter_user"
su -s /bin/sh "$greeter_user" -c "
    set -eu
    [ -x /opt/lerp/current/bin/Hyprland ] || { echo 'ERROR: Hyprland not executable by greeter user' >&2; exit 1; }
    [ -x /opt/lerp/current/bin/lerp-greeter ] || { echo 'ERROR: lerp-greeter not executable by greeter user' >&2; exit 1; }
    [ -r /usr/share/lerp-greeter/hyprland.lua ] || { echo 'ERROR: hyprland.lua not readable by greeter user' >&2; exit 1; }
    [ -w /var/lib/lerp-greeter ] || { echo 'ERROR: /var/lib/lerp-greeter not writable by greeter user' >&2; exit 1; }
    env -u LD_LIBRARY_PATH /opt/lerp/current/bin/Hyprland --version >/dev/null
    env -u LD_LIBRARY_PATH QT_QPA_PLATFORM=offscreen /usr/local/bin/lerp-greeter --version >/dev/null
"

if [ -n "${MANIFEST_V2:-}" ]; then
    step "5c. Verify lerp-up update to MANIFEST_V2"
    /usr/local/bin/lerp-up update --manifest "$MANIFEST_V2" --yes
    check_doctor_healthy
    env -u LD_LIBRARY_PATH QT_QPA_PLATFORM=offscreen /usr/local/bin/lerp-greeter --version
fi

step "6. Verify clean uninstall"
"$PERSISTED_LERP_UP" uninstall --yes
if [ -e "$PERSISTED_LERP_UP" ] || [ -e /usr/local/bin/lerp-up ]; then
    echo "ERROR: persisted lerp-up still exists after uninstall" >&2
    exit 1
fi
if [ -e /opt/lerp/current ]; then
    echo "ERROR: /opt/lerp/current still exists after uninstall" >&2
    exit 1
fi
if [ -e /usr/share/lerp-greeter ] || [ -e /usr/local/bin/lerp-greeter ] || [ -e /usr/local/bin/lerp-greeter-session ]; then
    echo "ERROR: greeter files still exist after uninstall" >&2
    exit 1
fi
if [ -e /usr/share/wayland-sessions/lerp.desktop ]; then
    echo "ERROR: /usr/share/wayland-sessions/lerp.desktop still exists after uninstall" >&2
    exit 1
fi

step "All checks passed"
