#!/usr/bin/env bash
# Offline checks for native /usr packaging (Arch PKGBUILDs, Fedora .spec,
# shared native build driver, verify-native.sh, and lerp-user-setup provisioning).
set -euo pipefail

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/lerp-native-pkg-test.XXXXXX")
trap 'rm -rf "$TMP"' EXIT INT TERM

fail() {
    printf 'native-packaging-test: FAIL: %s\n' "$1" >&2
    exit 1
}

# 1. Bash syntax checks across all native packaging scripts
for f in \
    "$ROOT/packaging/native/build-hyprlerp-deps.sh" \
    "$ROOT/packaging/native/build-native-stack.sh" \
    "$ROOT/packaging/verify-native.sh" \
    "$ROOT/packaging/arch/sync-pkgbuilds.sh" \
    "$ROOT/packaging/arch/stable/PKGBUILD" \
    "$ROOT/packaging/arch/nightly/PKGBUILD"; do
    [ -f "$f" ] || fail "missing $f"
    bash -n "$f" || fail "bash -n failed on $f"
done

# 2. Arch split PKGBUILD .SRCINFO check (when makepkg is installed)
if command -v makepkg >/dev/null 2>&1; then
    stable_info=$(cd "$ROOT/packaging/arch/stable" && env -u LERP_LOCAL_SRC_ROOT makepkg --printsrcinfo)
    for pkg in hyprlerp greetlerp lerp-core lerpkit lerp-shell lerp; do
        printf '%s\n' "$stable_info" | grep -qx "pkgname = $pkg" \
            || fail "stable PKGBUILD missing split pkgname=$pkg"
    done
    nightly_info=$(cd "$ROOT/packaging/arch/nightly" && env -u LERP_LOCAL_SRC_ROOT makepkg --printsrcinfo)
    for pkg in hyprlerp-git greetlerp-git lerp-core-git lerpkit-git lerp-shell-git lerp-git; do
        printf '%s\n' "$nightly_info" | grep -qx "pkgname = $pkg" \
            || fail "nightly PKGBUILD missing split pkgname=$pkg"
    done
fi

# 3. Fedora .spec structural & bin-list parity validation
python3 - "$ROOT" <<'PY'
import pathlib, re, sys

root = pathlib.Path(sys.argv[1])
actual_bins = sorted(p.name for p in (root / "bin").iterdir() if p.is_file())

for channel in ("stable", "nightly"):
    spec_path = root / "packaging" / "fedora" / channel / "lerp.spec"
    text = spec_path.read_text(encoding="utf-8")
    assert "__provides_exclude_from ^/usr/lib/hyprlerp/lib/" in text, f"{spec_path}: missing __provides_exclude_from"
    assert "__requires_exclude ^lib(aquamarine|" in text, f"{spec_path}: missing __requires_exclude"
    for sub in ("hyprlerp", "greetlerp", "lerp-core", "lerpkit", "lerp-shell"):
        assert f"%package -n {sub}" in text, f"{spec_path}: missing %package -n {sub}"
        assert f"%files -n {sub}" in text, f"{spec_path}: missing %files -n {sub}"

    files_section = text.split("%files -n hyprlerp", 1)[1]
    assert "/opt/lerp" not in files_section, f"{spec_path}: %files must not reference /opt/lerp"

    main_files = text.split("\n%files\n", 1)[1]
    spec_bins = sorted(re.findall(r"^/usr/bin/([^\s]+)$", main_files, flags=re.M))
    expected_bins = sorted(set(actual_bins) | {"hyprlerp-session"})
    missing = set(expected_bins) - set(spec_bins)
    assert not missing, f"{spec_path}: missing /usr/bin entries: {sorted(missing)}"
PY

# 4. sync-pkgbuilds.sh updates pins from channels/stable.lock
MOCK_PKG="$TMP/PKGBUILD"
cp "$ROOT/packaging/arch/stable/PKGBUILD" "$MOCK_PKG"
sed -i 's/^_lerp_commit=.*/_lerp_commit=0000000000000000000000000000000000000000/' "$MOCK_PKG"
bash "$ROOT/packaging/arch/sync-pkgbuilds.sh" --lock "$ROOT/channels/stable.lock" --pkgbuild "$MOCK_PKG" >/dev/null
python3 - "$ROOT/channels/stable.lock" "$MOCK_PKG" <<'PY'
import re, sys, tomllib
lock = tomllib.load(open(sys.argv[1], "rb"))
pkg = open(sys.argv[2], "r", encoding="utf-8").read()
for name in ("lerp", "lerpkit", "shell", "settings"):
    expected = lock["repos"][name]["commit"]
    assert re.search(rf"^_{name}_commit={expected}$", pkg, flags=re.M), f"sync mismatch for {name}"
for name in ("hyprlerp", "greetlerp"):
    expected = lock["packages"][name]["commit"]
    assert re.search(rf"^_{name}_commit={expected}$", pkg, flags=re.M), f"sync mismatch for {name}"
PY

# 5. lerp-user-setup --auto provisions a fresh user from a staged native /usr layout
STAGE_DESKTOP="$TMP/usr/share/lerp/defaults"
mkdir -p \
    "$STAGE_DESKTOP/config/hypr/conf.d" \
    "$STAGE_DESKTOP/share/lerp/themes" \
    "$STAGE_DESKTOP/share/lerp/lib" \
    "$STAGE_DESKTOP/share/lerp/presets" \
    "$STAGE_DESKTOP/share/lerp/wallpapers" \
    "$STAGE_DESKTOP/share/applications"

printf '%s\n' '{"id":"lerp"}' > "$STAGE_DESKTOP/share/lerp/presets/lerp.json"
printf 'wp\n' > "$STAGE_DESKTOP/share/lerp/wallpapers/lerp-dark.jpg"
printf '%s\n' '-- default hyprland.lua' > "$STAGE_DESKTOP/config/hypr/hyprland.lua"
printf '%s\n' '-- local' > "$STAGE_DESKTOP/config/hypr/conf.d/99-local.lua"
printf '# helper\n' > "$STAGE_DESKTOP/share/lerp/lib/lerp-common.sh"
printf '[Default Applications]\n' > "$STAGE_DESKTOP/share/applications/mimeapps.list"
printf 'ghostty.desktop\n' > "$STAGE_DESKTOP/share/xdg-terminals.list"

FAKE_HOME="$TMP/testuser2"
mkdir -p "$FAKE_HOME"
env \
    HOME="$FAKE_HOME" \
    XDG_CONFIG_HOME="$FAKE_HOME/.config" \
    XDG_DATA_HOME="$FAKE_HOME/.local/share" \
    XDG_STATE_HOME="$FAKE_HOME/.local/state" \
    XDG_BIN_HOME="$FAKE_HOME/.local/bin" \
    LERP_DESKTOP_DIR="$STAGE_DESKTOP" \
    sh "$ROOT/bin/lerp-user-setup" --auto

for req in \
    "$FAKE_HOME/.config/lerp/hypr/hyprland.lua" \
    "$FAKE_HOME/.config/lerp/hypr/conf.d/99-local.lua" \
    "$FAKE_HOME/.local/share/lerp/presets/lerp.json" \
    "$FAKE_HOME/Pictures/Wallpapers/lerp-dark.jpg" \
    "$FAKE_HOME/.local/state/lerp/synced-version"; do
    [ -e "$req" ] || fail "lerp-user-setup missing $req"
done

# Second --auto run must be an idempotent no-op
env \
    HOME="$FAKE_HOME" \
    XDG_CONFIG_HOME="$FAKE_HOME/.config" \
    XDG_DATA_HOME="$FAKE_HOME/.local/share" \
    XDG_STATE_HOME="$FAKE_HOME/.local/state" \
    XDG_BIN_HOME="$FAKE_HOME/.local/bin" \
    LERP_DESKTOP_DIR="$STAGE_DESKTOP" \
    sh "$ROOT/bin/lerp-user-setup" --auto

# 6. Tumbleweed, Ubuntu, & Nix packaging invariants
grep -q -- '--distro <arch|fedora|opensuse|ubuntu>' "$ROOT/packaging/verify-native.sh" \
    || fail "verify-native.sh missing opensuse/ubuntu options"
for ch in stable nightly; do
    grep -q '%if 0%{?suse_version}' "$ROOT/packaging/fedora/$ch/lerp.spec" \
        || fail "packaging/fedora/$ch/lerp.spec missing SUSE Tumbleweed conditionals"
    [ -f "$ROOT/packaging/debian/$ch/changelog" ] \
        || fail "missing Debian changelog for $ch"
done
for debf in control rules hyprlerp.install greetlerp.install lerp-core.install lerpkit.install lerp-shell.install lerp.install; do
    [ -f "$ROOT/packaging/debian/common/$debf" ] || fail "missing Debian packaging file: $debf"
done
for nixf in \
    "$ROOT/flake.nix" \
    "$ROOT/nix/overlays.nix" \
    "$ROOT/nix/greetlerp.nix" \
    "$ROOT/nix/lerp-core.nix" \
    "$ROOT/nix/lerpkit.nix" \
    "$ROOT/nix/lerp-shell.nix" \
    "$ROOT/nix/lerp.nix" \
    "$ROOT/nix/nixos-module.nix"; do
    [ -f "$nixf" ] || fail "missing Nix file: $nixf"
done
grep -q 'nixosModules' "$ROOT/flake.nix" || fail "flake.nix missing nixosModules output"
grep -q 'options\.services\.lerp' "$ROOT/nix/nixos-module.nix" || fail "nixos-module.nix missing options.services.lerp"

# 7. Canonical packaging sync check (Arch/Fedora specs + Debian/AUR mirrors must never drift)
python3 "$ROOT/packaging/sync.py" --check \
    || fail "packaging/sync.py --check detected drift"

# 8. Cross-file parity against packaging/manifest.toml and portal templates
python3 - "$ROOT" "$TMP" <<'PY'
import pathlib, subprocess, sys

root = pathlib.Path(sys.argv[1])
tmp = pathlib.Path(sys.argv[2])

core_artifacts = (
    "liblerp-settings-core.so",
    "liblerp-files-core.so",
    "liblerp-system-core.so",
    "liblerp-system-bridges.so",
    "lerp-settingsd",
    "lerp-sync-toolkits",
    "lerp-config-ctl",
    "lerp-icon-cache",
)
for rel in (
    "packaging/builder/build-runtime.sh",
    "packaging/builder/package-runtime.sh",
    "packaging/fedora/stable/lerp.spec",
    "packaging/debian/common/lerp-core.install",
):
    text = (root / rel).read_text(encoding="utf-8")
    for art in core_artifacts:
        assert art in text, f"{rel}: missing native core artifact {art!r}"

actual_bins = sorted(p.name for p in (root / "bin").iterdir() if p.is_file())
deb_install = (root / "packaging/debian/common/lerp.install").read_text(encoding="utf-8")
deb_bins = sorted(
    line.removeprefix("usr/bin/")
    for line in deb_install.splitlines()
    if line.startswith("usr/bin/")
)
expected_deb_bins = sorted(set(actual_bins) | {"hyprlerp-session"})
assert deb_bins == expected_deb_bins, (
    f"packaging/debian/common/lerp.install bin mismatch: "
    f"missing={sorted(set(expected_deb_bins) - set(deb_bins))}, "
    f"extra={sorted(set(deb_bins) - set(expected_deb_bins))}"
)

# Portal setup script output must match canonical packaging/templates/portals/*
p_tmp = tmp / "portal-parity"
p_cfg = p_tmp / "cfg"
p_data = p_tmp / "data"
p_bin = p_tmp / "bin"
p_bin.mkdir(parents=True)
fake_xdph = p_bin / "xdg-desktop-portal-hyprland"
fake_xdph.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
fake_xdph.chmod(0o755)
fake_portal = p_bin / "lerp-portal-globalshortcuts"
fake_portal.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
fake_portal.chmod(0o755)

subprocess.run(
    [
        "sh",
        str(root / "bin" / "lerp-portal-setup"),
        "--no-systemd",
        "--with-session-target",
        "--xdph",
        str(fake_xdph),
    ],
    check=True,
    env={
        "HOME": str(p_tmp),
        "PATH": "/usr/bin:/bin",
        "XDG_CONFIG_HOME": str(p_cfg),
        "XDG_DATA_HOME": str(p_data),
        "XDG_BIN_HOME": str(p_bin),
    },
)

tdir = root / "packaging" / "templates" / "portals"
checks = [
    (p_data / "lerp/portals/lerp.portal", (tdir / "lerp.portal").read_text(encoding="utf-8")),
    (p_cfg / "xdg-desktop-portal/hyprland-portals.conf", (tdir / "hyprland-portals.conf").read_text(encoding="utf-8")),
    (p_cfg / "systemd/user/lerp-session.target", (tdir / "lerp-session.target").read_text(encoding="utf-8")),
    (
        p_data / "dbus-1/services/org.freedesktop.impl.portal.desktop.hyprland.service",
        (tdir / "org.freedesktop.impl.portal.desktop.hyprland.service.in").read_text(encoding="utf-8").replace("@XDPH_EXEC@", str(fake_xdph)),
    ),
    (
        p_cfg / "systemd/user/xdg-desktop-portal-hyprland.service",
        (tdir / "xdg-desktop-portal-hyprland.service.in").read_text(encoding="utf-8").replace("@XDPH_EXEC@", str(fake_xdph)),
    ),
    (
        p_cfg / "systemd/user/lerp-portal-globalshortcuts.service",
        (tdir / "lerp-portal-globalshortcuts.service.in").read_text(encoding="utf-8").replace("@PORTAL_BIN@", str(fake_portal)),
    ),
    (
        p_data / "dbus-1/services/org.freedesktop.impl.portal.desktop.lerp.service",
        (tdir / "org.freedesktop.impl.portal.desktop.lerp.service.in").read_text(encoding="utf-8").replace("@PORTAL_BIN@", str(fake_portal)),
    ),
    (
        p_cfg / "systemd/user/xdg-desktop-portal.service.d/lerp-portal.conf",
        (tdir / "lerp-portal.conf.in").read_text(encoding="utf-8").replace("@PORTAL_DIR@", str(p_data / "lerp/portals")),
    ),
]
for actual_path, expected in checks:
    actual = actual_path.read_text(encoding="utf-8")
    assert actual == expected, f"portal template mismatch for {actual_path.name}:\n{actual!r}\n!=\n{expected!r}"
PY

echo "native-packaging: ok"
