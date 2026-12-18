#!/bin/sh
# Offline tests for greeter compositor config, sync helper, and system installer.
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)

fail() {
    echo "install-test: FAIL: $1" >&2
    exit 1
}

if command -v luac >/dev/null 2>&1; then
    luac -p "$ROOT/config/hyprland.lua" || fail "luac rejected config/hyprland.lua"
fi
sh -n "$ROOT/bin/lerp-greeter-session" || fail "sh -n failed on lerp-greeter-session"
sh -n "$ROOT/bin/lerp-greeter-run" || fail "sh -n failed on lerp-greeter-run"
sh -n "$ROOT/bin/lerp-greeter-sync" || fail "sh -n failed on lerp-greeter-sync"
sh -n "$ROOT/qml/Lerp/Greeter/discover.sh" || fail "sh -n failed on discover.sh"
bash -n "$ROOT/scripts/install.sh" || fail "bash -n failed on scripts/install.sh"

TMP=$(mktemp -d "${TMPDIR:-/tmp}/lerp-greeter-test.XXXXXX")
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

HOME="$TMP/userdir"
XDG_CONFIG_HOME="$TMP/userdir/.config"
XDG_DATA_HOME="$TMP/userdir/.local/share"
export HOME XDG_CONFIG_HOME XDG_DATA_HOME
mkdir -p "$XDG_CONFIG_HOME/lerp" "$XDG_CONFIG_HOME/hypr/conf.d" "$XDG_DATA_HOME/lerp/hyprlerp/bin" "$TMP/cache" "$TMP/etc"
printf '#!/bin/sh\nexit 0\n' >"$XDG_DATA_HOME/lerp/hyprlerp/bin/Hyprland"
chmod 755 "$XDG_DATA_HOME/lerp/hyprlerp/bin/Hyprland"

printf 'fake-png' >"$TMP/userdir/wall.png"
printf 'fake-avatar' >"$TMP/userdir/.face"
cat >"$XDG_CONFIG_HOME/lerp/config.json" <<EOF
{
  "appearance": { "variant": "lerp" },
  "bar": {
    "wallpaperPath": "$TMP/userdir/wall.png",
    "darkMode": false,
    "use24h": false,
    "uiLanguage": "en",
    "clock": { "size": 140, "material": "glass" }
  }
}
EOF
printf 'hl.monitor({ output = "DP-1", mode = "preferred", position = "0x0", scale = 2 })\n' >"$XDG_CONFIG_HOME/hypr/conf.d/00-monitors.lua"
printf 'hl.config({ input = { kb_layout = "us,ara" } })\n' >"$XDG_CONFIG_HOME/hypr/conf.d/60-input.lua"

LERP_GREETER_USER=testuser "$ROOT/bin/lerp-greeter-sync" --dry-run --system \
    --cache-dir "$TMP/cache" --etc-dir "$TMP/etc" --compositor-dest "$TMP/compositor/bin/Hyprland" >/dev/null
[ ! -e "$TMP/cache/users/testuser/profile.json" ] || fail "dry-run wrote profile.json"
[ ! -e "$TMP/compositor/bin/Hyprland" ] || fail "dry-run wrote compositor binary"

LERP_GREETER_USER=testuser "$ROOT/bin/lerp-greeter-sync" --system \
    --cache-dir "$TMP/cache" --etc-dir "$TMP/etc" --compositor-dest "$TMP/compositor/bin/Hyprland" >/dev/null

PROFILE="$TMP/cache/users/testuser/profile.json"
[ -f "$PROFILE" ] || fail "sync did not write profile.json"
[ -f "$TMP/cache/users/testuser/wallpaper.png" ] || fail "sync did not copy wallpaper"
[ -f "$TMP/cache/users/testuser/avatar" ] || fail "sync did not copy avatar"
[ -f "$TMP/etc/monitors.lua" ] || fail "sync --system did not copy monitors.lua"
[ -f "$TMP/etc/input.lua" ] || fail "sync --system did not copy input.lua"
[ -x "$TMP/compositor/bin/Hyprland" ] || fail "sync --system did not mirror hyprlerp binary"
leftover_comp_tmp=$(find "$TMP/compositor/bin" -name '*.tmp.*')
[ -z "$leftover_comp_tmp" ] || fail "sync --system left temp file behind: $leftover_comp_tmp"
! grep -q '\.tmp\.\$\$' "$ROOT/bin/lerp-greeter-sync" \
    || fail "lerp-greeter-sync still uses predictable .tmp.\$\$ temp filename"
jq -e '.variant == "lerp" and .darkMode == false and .use24h == false and .clockCfg.size == 140' "$PROFILE" >/dev/null \
    || fail "profile.json contents unexpected"

for bad_user in "." ".." "../evil" "bad/user" "bad user"; do
    if LERP_GREETER_USER="$bad_user" "$ROOT/bin/lerp-greeter-sync" --dry-run \
        --cache-dir "$TMP/cache" --etc-dir "$TMP/etc" >/dev/null 2>&1; then
        fail "sync accepted invalid username: $bad_user"
    fi
done

if command -v luac >/dev/null 2>&1; then
    printf 'this is not valid lua ((( \n' >"$XDG_CONFIG_HOME/hypr/conf.d/00-monitors.lua"
    if LERP_GREETER_USER=testuser "$ROOT/bin/lerp-greeter-sync" --system \
        --cache-dir "$TMP/cache" --etc-dir "$TMP/etc" --compositor-dest "$TMP/compositor/bin/Hyprland" >/dev/null 2>&1; then
        fail "sync --system deployed invalid Lua file"
    fi
fi

cat >"$XDG_CONFIG_HOME/lerp/config.json" <<EOF
{
  "appearance": { "variant": "lerp" },
  "bar": {
    "darkMode": false,
    "use24h": false,
    "uiLanguage": "auto",
    "clock": { "size": 120 }
  }
}
EOF
LERP_GREETER_USER=emptywall "$ROOT/bin/lerp-greeter-sync" \
    --cache-dir "$TMP/cache" --etc-dir "$TMP/etc" >/dev/null
jq -e '.wallpaper == "" and .variant == "lerp" and .darkMode == false and .use24h == false and .uiLanguage == "" and .clockCfg.size == 120' \
    "$TMP/cache/users/emptywall/profile.json" >/dev/null \
    || fail "profile.json with empty wallpaperPath unexpected"

STAGE="$TMP/stage"
mkdir -p "$STAGE/etc/greetd" "$STAGE/etc/pam.d"
printf '[terminal]\nvt = 1\n# original\n' >"$STAGE/etc/greetd/config.toml"
cat >"$STAGE/etc/pam.d/greetd" <<'EOF'
#%PAM-1.0
auth       include      system-local-login
account    include      system-local-login
session    include      system-local-login
EOF

for bad_user in "." ".." "../evil" 'bad"user' "bad user"; do
    if bash "$ROOT/scripts/install.sh" --dry-run --root "$STAGE" --seamless "$bad_user" >/dev/null 2>&1; then
        fail "install accepted invalid --seamless username: $bad_user"
    fi
done

bash "$ROOT/scripts/install.sh" --dry-run --root "$STAGE" >/dev/null
[ ! -e "$STAGE/usr/share/lerp-greeter/ui/shell.qml" ] || fail "install --dry-run wrote files"

bash "$ROOT/scripts/install.sh" --root "$STAGE" --seamless testuser >/dev/null
[ -f "$STAGE/usr/share/lerp-greeter/qml/Lerp/Greeter/qmldir" ] || fail "missing staged LerpGreeterBackend/qmldir"
[ -f "$STAGE/usr/share/lerp-greeter/qml/Lerp/Greeter/GreeterBackend.qml" ] || fail "missing staged GreeterBackend.qml"
[ -f "$STAGE/usr/share/lerp-greeter/qml/Lerp/Greeter/discover.sh" ] || fail "missing staged discover.sh"
[ -x "$STAGE/usr/share/lerp-greeter/qml/Lerp/Greeter/discover.sh" ] || fail "staged discover.sh is not executable"
[ -f "$STAGE/usr/share/lerp-greeter/ui/shell.qml" ] || fail "missing staged ui/shell.qml"
# Without --theme or LERP_LOOK_DIR, install defaults cleanly to built-in fallback (zero ../mac coupling).
cmp -s "$ROOT/qml/fallback/shell.qml" "$STAGE/usr/share/lerp-greeter/ui/shell.qml" \
    || fail "default install without --theme did not stage built-in fallback shell.qml"
[ -f "$STAGE/usr/share/lerp-greeter/hyprland.lua" ] || fail "missing staged hyprland.lua"
writable_share=$(find "$STAGE/usr/share/lerp-greeter" -perm /022)
[ -z "$writable_share" ] || fail "staged /usr/share/lerp-greeter contains group/world-writable entries: $writable_share"
[ ! -x "$STAGE/usr/share/lerp-greeter/qml/Lerp/Greeter/GreeterBackend.qml" ] || fail "staged GreeterBackend.qml must not be executable"

# Even a permissive 0777/0666 theme source (plus sibling LerpSurfaceKit) must install with locked-down 0755/0644 permissions.
PERMISSIVE_ROOT="$TMP/permissive-root"
PERMISSIVE_THEME="$PERMISSIVE_ROOT/LerpGreeter"
PERMISSIVE_KIT="$PERMISSIVE_ROOT/LerpSurfaceKit"
STAGE_PERM="$TMP/stage-perm"
mkdir -p "$PERMISSIVE_THEME" "$PERMISSIVE_KIT"
printf 'import QtQuick\nItem {}\n' >"$PERMISSIVE_THEME/shell.qml"
printf 'module LerpSurfaceKit\n' >"$PERMISSIVE_KIT/qmldir"
chmod 0777 "$PERMISSIVE_THEME" "$PERMISSIVE_KIT"
chmod 0666 "$PERMISSIVE_THEME/shell.qml" "$PERMISSIVE_KIT/qmldir"
bash "$ROOT/scripts/install.sh" --root "$STAGE_PERM" --theme "$PERMISSIVE_THEME" >/dev/null
perm_writable=$(find "$STAGE_PERM/usr/share/lerp-greeter" -perm /022)
[ -z "$perm_writable" ] || fail "install preserved group/world-writable permissions from theme: $perm_writable"
[ -f "$STAGE_PERM/usr/share/lerp-greeter/qml/LerpSurfaceKit/qmldir" ] || fail "missing staged custom-theme qml/LerpSurfaceKit/qmldir"
[ -x "$STAGE_PERM/usr/share/lerp-greeter/qml/Lerp/Greeter/discover.sh" ] || fail "staged discover.sh lost +x with custom theme"

# Verify lerp-greeter-session never falls back to predictable /tmp/lerp-greeter-cache when XDG_RUNTIME_DIR is unset.
! grep -q '/tmp/lerp-greeter-cache' "$ROOT/bin/lerp-greeter-session" \
    || fail "lerp-greeter-session still references predictable /tmp/lerp-greeter-cache"
SESS_STATE="$TMP/sess-state"
mkdir -p "$SESS_STATE"
env -u XDG_RUNTIME_DIR LERP_GREETER_STATE="$SESS_STATE" LERP_GREETER_HYPR_CONFIG="$TMP/nonexistent-hypr.lua" \
    sh "$ROOT/bin/lerp-greeter-session" >/dev/null 2>&1 || true
[ -d "$SESS_STATE/cache" ] || fail "lerp-greeter-session did not fall back to \$state_dir/cache when XDG_RUNTIME_DIR is unset"
cache_mode=$(stat -c '%a' "$SESS_STATE/cache")
[ "$cache_mode" = "700" ] || fail "expected 700 permissions on fallback \$state_dir/cache, got $cache_mode"
[ -x "$STAGE/usr/local/bin/lerp-greeter-session" ] || fail "missing staged lerp-greeter-session"
[ -x "$STAGE/usr/local/bin/lerp-greeter-run" ] || fail "missing staged lerp-greeter-run"
[ -x "$STAGE/usr/local/bin/lerp-greeter-sync" ] || fail "missing staged lerp-greeter-sync"
grep -q '^vt = next$' "$STAGE/etc/greetd/config.toml" || fail "missing vt = next in greetd config"
grep -q '\[initial_session\]' "$STAGE/etc/greetd/config.toml" || fail "missing [initial_session]"
grep -q 'user = "testuser"' "$STAGE/etc/greetd/config.toml" || fail "missing seamless user"
grep -Eq '^-auth[[:space:]]+optional[[:space:]]+pam_gnome_keyring\.so$' "$STAGE/etc/pam.d/greetd" || fail "missing pam_gnome_keyring auth line"
grep -Eq '^-session[[:space:]]+optional[[:space:]]+pam_gnome_keyring\.so[[:space:]]+auto_start$' "$STAGE/etc/pam.d/greetd" || fail "missing pam_gnome_keyring session line"

# Pre-existing lerp.desktop must prevent installing a duplicate lerp-session.desktop.
STAGE_DUP="$TMP/stage-dup"
mkdir -p "$STAGE_DUP/usr/share/wayland-sessions"
printf '[Desktop Entry]\nName=Lerp\nExec=/usr/local/bin/hyprlerp-session\n' >"$STAGE_DUP/usr/share/wayland-sessions/lerp.desktop"
bash "$ROOT/scripts/install.sh" --root "$STAGE_DUP" >/dev/null
[ ! -e "$STAGE_DUP/usr/share/wayland-sessions/lerp-session.desktop" ] || fail "install created duplicate lerp-session.desktop alongside lerp.desktop"

# Re-running install must not duplicate pam_gnome_keyring lines.
bash "$ROOT/scripts/install.sh" --root "$STAGE" --seamless testuser >/dev/null
[ "$(grep -c 'pam_gnome_keyring\.so' "$STAGE/etc/pam.d/greetd")" -eq 2 ] || fail "pam_gnome_keyring lines duplicated on reinstall"

# Debian/Ubuntu @include PAM layout works too.
STAGE_DEB="$TMP/stage-deb"
mkdir -p "$STAGE_DEB/etc/pam.d"
cat >"$STAGE_DEB/etc/pam.d/greetd" <<'EOF'
#%PAM-1.0
@include common-auth
@include common-account
@include common-session
EOF
bash "$ROOT/scripts/install.sh" --root "$STAGE_DEB" >/dev/null
grep -Eq '^-auth[[:space:]]+optional[[:space:]]+pam_gnome_keyring\.so$' "$STAGE_DEB/etc/pam.d/greetd" || fail "missing pam_gnome_keyring auth on debian PAM"
grep -Eq '^-session[[:space:]]+optional[[:space:]]+pam_gnome_keyring\.so[[:space:]]+auto_start$' "$STAGE_DEB/etc/pam.d/greetd" || fail "missing pam_gnome_keyring session on debian PAM"

bash "$ROOT/scripts/install.sh" --uninstall --root "$STAGE" >/dev/null
[ ! -e "$STAGE/usr/share/lerp-greeter" ] || fail "uninstall left /usr/share/lerp-greeter"
[ ! -e "$STAGE/usr/local/bin/lerp-greeter-session" ] || fail "uninstall left lerp-greeter-session"
grep -q '# original' "$STAGE/etc/greetd/config.toml" || fail "uninstall did not restore greetd config backup"
! grep -q 'pam_gnome_keyring\.so' "$STAGE/etc/pam.d/greetd" || fail "uninstall did not restore greetd PAM backup"

# --root isolation: seamless [initial_session] command must inspect staged root, never host paths.
STAGE_ROOT_ISO="$TMP/stage-root-iso"
bash "$ROOT/scripts/install.sh" --root "$STAGE_ROOT_ISO" --seamless testuser >/dev/null
grep -q '^command = "Hyprland"$' "$STAGE_ROOT_ISO/etc/greetd/config.toml" \
    || fail "--root seamless leaked host session command instead of falling back to Hyprland"

mkdir -p "$STAGE_ROOT_ISO/usr/bin"
printf '#!/bin/sh\nexit 0\n' >"$STAGE_ROOT_ISO/usr/bin/start-hyprland"
chmod 755 "$STAGE_ROOT_ISO/usr/bin/start-hyprland"
bash "$ROOT/scripts/install.sh" --root "$STAGE_ROOT_ISO" --seamless testuser >/dev/null
grep -q '^command = "start-hyprland"$' "$STAGE_ROOT_ISO/etc/greetd/config.toml" \
    || fail "--root seamless did not pick staged start-hyprland"

mkdir -p "$STAGE_ROOT_ISO/usr/local/bin"
printf '#!/bin/sh\nexit 0\n' >"$STAGE_ROOT_ISO/usr/local/bin/hyprlerp-session"
chmod 755 "$STAGE_ROOT_ISO/usr/local/bin/hyprlerp-session"
bash "$ROOT/scripts/install.sh" --root "$STAGE_ROOT_ISO" --seamless testuser >/dev/null
grep -q '^command = "/usr/local/bin/hyprlerp-session"$' "$STAGE_ROOT_ISO/etc/greetd/config.toml" \
    || fail "--root seamless did not pick staged hyprlerp-session"

# --uninstall without backup and without agreety must remove Lerp-managed config cleanly.
bash "$ROOT/scripts/install.sh" --uninstall --root "$STAGE_ROOT_ISO" >/dev/null
[ ! -e "$STAGE_ROOT_ISO/etc/greetd/config.toml" ] \
    || fail "uninstall without backup or agreety left broken config.toml behind"

# --uninstall without backup when agreety is present must revert to safe agreety config.
STAGE_AGREETY="$TMP/stage-agreety"
mkdir -p "$STAGE_AGREETY/usr/bin"
printf '#!/bin/sh\nexit 0\n' >"$STAGE_AGREETY/usr/bin/agreety"
chmod 755 "$STAGE_AGREETY/usr/bin/agreety"
bash "$ROOT/scripts/install.sh" --root "$STAGE_AGREETY" >/dev/null
bash "$ROOT/scripts/install.sh" --uninstall --root "$STAGE_AGREETY" >/dev/null
[ -f "$STAGE_AGREETY/etc/greetd/config.toml" ] || fail "uninstall with agreety did not write fallback config.toml"
grep -q 'command = "agreety --cmd /bin/sh"' "$STAGE_AGREETY/etc/greetd/config.toml" \
    || fail "uninstall fallback config did not revert to agreety"
! grep -q 'lerp-greeter-session' "$STAGE_AGREETY/etc/greetd/config.toml" \
    || fail "uninstall fallback config still references deleted lerp-greeter-session"

# Bundled greetlerp (/opt/lerp/current/bin/greetd) provisions greetlerp.service + minimal PAM, and cleans up on uninstall.
STAGE_BUNDLED="$TMP/stage-bundled"
mkdir -p "$STAGE_BUNDLED/opt/lerp/current/bin" "$STAGE_BUNDLED/usr/bin"
printf '#!/bin/sh\nexit 0\n' >"$STAGE_BUNDLED/opt/lerp/current/bin/greetd"
printf '#!/bin/sh\nexit 0\n' >"$STAGE_BUNDLED/opt/lerp/current/bin/agreety"
printf '#!/bin/sh\nexit 0\n' >"$STAGE_BUNDLED/usr/bin/hyprlerp-session"
chmod 755 "$STAGE_BUNDLED/opt/lerp/current/bin/greetd" "$STAGE_BUNDLED/opt/lerp/current/bin/agreety" "$STAGE_BUNDLED/usr/bin/hyprlerp-session"
bash "$ROOT/scripts/install.sh" --root "$STAGE_BUNDLED" --seamless testuser --bin-dir /usr/bin >/dev/null
[ -x "$STAGE_BUNDLED/usr/bin/lerp-greeter-session" ] || fail "missing --bin-dir /usr/bin/lerp-greeter-session"
grep -q '^command = "/usr/bin/hyprlerp-session"$' "$STAGE_BUNDLED/etc/greetd/config.toml" \
    || fail "seamless did not prefer /usr/bin/hyprlerp-session"
grep -q '^command = "/usr/bin/lerp-greeter-session"$' "$STAGE_BUNDLED/etc/greetd/config.toml" \
    || fail "--bin-dir did not update [default_session] command"
[ -f "$STAGE_BUNDLED/etc/systemd/system/greetlerp.service" ] \
    || fail "bundled greetlerp did not install greetlerp.service"
grep -q '^ExecStart=/opt/lerp/current/bin/greetd$' "$STAGE_BUNDLED/etc/systemd/system/greetlerp.service" \
    || fail "greetlerp.service ExecStart mismatch"
for pat in 'systemd-logind\.service' 'accounts-daemon\.service' '^PartOf=graphical\.target$' '^OnFailure=plymouth-quit\.service$' '^KillMode=mixed$' '^KeyringMode=shared$'; do
    grep -q "$pat" "$STAGE_BUNDLED/etc/systemd/system/greetlerp.service" \
        || fail "greetlerp.service missing expected directive: $pat"
done
[ -f "$STAGE_BUNDLED/etc/pam.d/greetd" ] || fail "bundled greetlerp did not provision minimal /etc/pam.d/greetd"
grep -q '^# Managed by Lerp greeter' "$STAGE_BUNDLED/etc/pam.d/greetd" \
    || fail "managed /etc/pam.d/greetd missing Lerp marker comment"

# Debian-style @include common-* staged root must provision loginuid, limits, keyinit, env, and kwallet5.
STAGE_DEB_PAM="$TMP/stage-deb-pam"
mkdir -p "$STAGE_DEB_PAM/opt/lerp/current/bin" "$STAGE_DEB_PAM/etc/pam.d"
printf '#!/bin/sh\nexit 0\n' >"$STAGE_DEB_PAM/opt/lerp/current/bin/greetd"
chmod 755 "$STAGE_DEB_PAM/opt/lerp/current/bin/greetd"
printf '# stub\n' >"$STAGE_DEB_PAM/etc/pam.d/common-auth"
bash "$ROOT/scripts/install.sh" --root "$STAGE_DEB_PAM" >/dev/null
for pat in 'pam_loginuid\.so' 'pam_limits\.so' 'pam_keyinit\.so' 'pam_env\.so' 'pam_kwallet5\.so' 'pam_gnome_keyring\.so' '@include common-session'; do
    grep -q "$pat" "$STAGE_DEB_PAM/etc/pam.d/greetd" \
        || fail "Debian /etc/pam.d/greetd missing expected PAM entry: $pat"
done

# openSUSE-style common-*-pc staged root must use include common-* without duplicating pam_selinux or /etc/default/locale.
STAGE_SUSE_PAM="$TMP/stage-suse-pam"
mkdir -p "$STAGE_SUSE_PAM/opt/lerp/current/bin" "$STAGE_SUSE_PAM/etc/pam.d"
printf '#!/bin/sh\nexit 0\n' >"$STAGE_SUSE_PAM/opt/lerp/current/bin/greetd"
chmod 755 "$STAGE_SUSE_PAM/opt/lerp/current/bin/greetd"
printf '# stub\n' >"$STAGE_SUSE_PAM/etc/pam.d/common-auth-pc"
ln -s common-auth-pc "$STAGE_SUSE_PAM/etc/pam.d/common-auth"
bash "$ROOT/scripts/install.sh" --root "$STAGE_SUSE_PAM" >/dev/null
for pat in 'auth[[:space:]]+include[[:space:]]+common-auth' 'session[[:space:]]+include[[:space:]]+common-session' 'pam_loginuid\.so' 'pam_keyinit\.so' 'pam_gnome_keyring\.so' 'pam_kwallet5\.so'; do
    grep -Eq "$pat" "$STAGE_SUSE_PAM/etc/pam.d/greetd" \
        || fail "openSUSE /etc/pam.d/greetd missing expected PAM entry: $pat"
done
! grep -q '@include' "$STAGE_SUSE_PAM/etc/pam.d/greetd" \
    || fail "openSUSE /etc/pam.d/greetd unexpectedly used Debian @include"
! grep -q '/etc/default/locale' "$STAGE_SUSE_PAM/etc/pam.d/greetd" \
    || fail "openSUSE /etc/pam.d/greetd unexpectedly referenced Debian /etc/default/locale"
! grep -q 'pam_selinux\.so' "$STAGE_SUSE_PAM/etc/pam.d/greetd" \
    || fail "openSUSE /etc/pam.d/greetd duplicated pam_selinux.so (already in common-session)"
bash "$ROOT/scripts/install.sh" --uninstall --root "$STAGE_BUNDLED" --bin-dir /usr/bin >/dev/null
[ ! -e "$STAGE_BUNDLED/etc/systemd/system/greetlerp.service" ] \
    || fail "uninstall left managed greetlerp.service behind"
[ ! -e "$STAGE_BUNDLED/etc/pam.d/greetd" ] \
    || fail "uninstall left Lerp-created /etc/pam.d/greetd behind"
[ ! -e "$STAGE_BUNDLED/etc/greetd/config.toml" ] \
    || fail "bundled uninstall wrote agreety fallback pointing at /opt/lerp/current/bin/agreety"

# LERP_UNINSTALL_BUNDLED=1 must skip /opt/lerp/current/bin/agreety even if unit is absent.
STAGE_BUNDLED_ENV="$TMP/stage-bundled-env"
mkdir -p "$STAGE_BUNDLED_ENV/opt/lerp/current/bin" "$STAGE_BUNDLED_ENV/etc/greetd"
printf '#!/bin/sh\nexit 0\n' >"$STAGE_BUNDLED_ENV/opt/lerp/current/bin/agreety"
chmod 755 "$STAGE_BUNDLED_ENV/opt/lerp/current/bin/agreety"
printf '# Managed by Lerp greeter\n[default_session]\ncommand = "/usr/local/bin/lerp-greeter-session"\n' >"$STAGE_BUNDLED_ENV/etc/greetd/config.toml"
LERP_UNINSTALL_BUNDLED=1 bash "$ROOT/scripts/install.sh" --uninstall --root "$STAGE_BUNDLED_ENV" >/dev/null
[ ! -e "$STAGE_BUNDLED_ENV/etc/greetd/config.toml" ] \
    || fail "LERP_UNINSTALL_BUNDLED=1 did not ignore bundled agreety"

# Non-/opt/lerp install must still call ensure_greeter_user when no greeter user exists.
MOCK_HOST_BIN="$TMP/mock-host-bin"
mkdir -p "$MOCK_HOST_BIN"
for tool in greetd qs Hyprland jq; do
    printf '#!/bin/sh\nexit 0\n' >"$MOCK_HOST_BIN/$tool"
    chmod 755 "$MOCK_HOST_BIN/$tool"
done
dry_out=$(
    MOCK_HOST_BIN="$MOCK_HOST_BIN" INSTALL_SH="$ROOT/scripts/install.sh" bash -c '
        id() {
            case "${2:-}" in
                greeter|_greetd|greetd) return 1 ;;
                *) command id "$@" ;;
            esac
        }
        export -f id
        PATH="$MOCK_HOST_BIN:$PATH" bash "$INSTALL_SH" --dry-run --no-enable 2>&1
    '
)
printf '%s\n' "$dry_out" | grep -q '\[dry-run\] useradd .* greeter' \
    || fail "install did not invoke ensure_greeter_user for non-/opt/lerp greetd"

# Verify discover.sh produces valid JSON and handles quoted Exec + TryExec filtering.
DISC="$TMP/discover"
mkdir -p "$DISC/etc" "$DISC/cache/users/alice" "$DISC/state" "$DISC/wl" "$DISC/xs" "$DISC/bin dir"
printf '{"variant":"lerp"}\n' >"$DISC/etc/config.json"
printf '{"lastUser":"alice"}\n' >"$DISC/state/state.json"
printf '{"darkMode":false}\n' >"$DISC/cache/users/alice/profile.json"
printf 'wp' >"$DISC/cache/users/alice/wallpaper.png"
printf '#!/bin/sh\nexit 0\n' >"$DISC/bin dir/my compositor"
chmod 755 "$DISC/bin dir/my compositor"
cat >"$DISC/wl/quoted.desktop" <<EOF
[Desktop Entry]
Name=Quoted
Exec="$DISC/bin dir/my compositor" --flag
Type=Application
EOF
cat >"$DISC/wl/missing.desktop" <<'EOF'
[Desktop Entry]
Name=Missing
TryExec=/nonexistent-binary-for-lerp-test
Exec=/bin/true
Type=Application
EOF
disc_json=$(sh "$ROOT/qml/Lerp/Greeter/discover.sh" \
    "$DISC/etc" "$DISC/cache" "$DISC/state" "$DISC/wl" "$DISC/xs")
printf '%s' "$disc_json" | jq -e '
    (.config | fromjson | .variant == "lerp")
    and (.state | fromjson | .lastUser == "alice")
    and (.profiles | any(.user == "alice" and (.wallpaper | endswith("/wallpaper.png"))))
    and (.sessions | any(.path | endswith("/quoted.desktop")))
    and (.sessions | all(.path | endswith("/missing.desktop") | not))
' >/dev/null || fail "discover.sh JSON output unexpected"

# Verify discover.sh prefers getent passwd (for NSS/LDAP/homed users) and falls back cleanly.
MOCK_GETENT_BIN="$TMP/mock-getent-bin"
mkdir -p "$MOCK_GETENT_BIN"
cat >"$MOCK_GETENT_BIN/getent" <<'EOF'
#!/bin/sh
if [ "$1" = "passwd" ]; then
    printf 'ldapuser:x:2000:2000:LDAP User:/home/ldapuser:/bin/bash\n'
    exit 0
fi
exit 1
EOF
chmod 755 "$MOCK_GETENT_BIN/getent"
disc_nss=$(PATH="$MOCK_GETENT_BIN:$PATH" sh "$ROOT/qml/Lerp/Greeter/discover.sh" \
    "$DISC/etc" "$DISC/cache" "$DISC/state" "$DISC/wl" "$DISC/xs")
printf '%s' "$disc_nss" | jq -e '.passwd | contains("ldapuser:x:2000:2000:")' >/dev/null \
    || fail "discover.sh did not include getent passwd output"

printf '#!/bin/sh\nexit 1\n' >"$MOCK_GETENT_BIN/getent"
chmod 755 "$MOCK_GETENT_BIN/getent"
disc_fb=$(PATH="$MOCK_GETENT_BIN:$PATH" sh "$ROOT/qml/Lerp/Greeter/discover.sh" \
    "$DISC/etc" "$DISC/cache" "$DISC/state" "$DISC/wl" "$DISC/xs")
printf '%s' "$disc_fb" | jq -e '(.passwd | length) > 0' >/dev/null \
    || fail "discover.sh did not fall back to /etc/passwd when getent failed"

# Verify greeter installer copies cursor assets without app icons and lerp-greeter-session exports cursor env.
STAGE_CURSOR="$TMP/stage-cursor"
CURSOR_SRC="$TMP/assets-icons/MacOS-Like-Dark"
mkdir -p "$CURSOR_SRC/cursors" "$CURSOR_SRC/cursors_scalable/default" "$CURSOR_SRC/apps"
printf 'cursor-bin' >"$CURSOR_SRC/cursors/default"
ln -sfn default "$CURSOR_SRC/cursors/left_ptr"
printf '<svg/>' >"$CURSOR_SRC/cursors_scalable/default/default.svg"
printf '[Icon Theme]\nName=MacOS-Like-Dark\n' >"$CURSOR_SRC/index.theme"
printf 'GPLv3\n' >"$CURSOR_SRC/COPYING"
printf 'heavy-app-icon' >"$CURSOR_SRC/apps/big.svg"

LERP_GREETER_ICONS_SRC="$CURSOR_SRC" \
    bash "$ROOT/scripts/install.sh" --root "$STAGE_CURSOR" >/dev/null
INSTALLED_CUR="$STAGE_CURSOR/usr/share/lerp-greeter/icons/MacOS-Like-Dark"
[ -f "$INSTALLED_CUR/cursors/default" ] || fail "installer did not copy greeter cursors"
[ -L "$INSTALLED_CUR/cursors/left_ptr" ] || fail "installer broke cursor relative symlink"
[ -f "$INSTALLED_CUR/cursors_scalable/default/default.svg" ] || fail "installer did not copy cursors_scalable"
[ -f "$INSTALLED_CUR/index.theme" ] || fail "installer did not copy cursor index.theme"
[ ! -e "$INSTALLED_CUR/apps" ] || fail "installer unnecessarily copied app icon tree into greeter"

MOCK_HYPR="$TMP/mock-hypr"
mkdir -p "$MOCK_HYPR/bin" "$TMP/empty-runtime/bin"
cat >"$MOCK_HYPR/bin/Hyprland" <<'EOF'
#!/bin/sh
if [ "${1:-}" = "--version" ]; then
    exit 0
fi
printf 'XCURSOR_THEME=%s\nHYPRCURSOR_THEME=%s\nXCURSOR_SIZE=%s\nXCURSOR_PATH=%s\nXDG_DATA_DIRS=%s\n' \
    "${XCURSOR_THEME:-}" "${HYPRCURSOR_THEME:-}" "${XCURSOR_SIZE:-}" "${XCURSOR_PATH:-}" "${XDG_DATA_DIRS:-}"
EOF
chmod 755 "$MOCK_HYPR/bin/Hyprland"

env_out=$(env -u XCURSOR_THEME -u HYPRCURSOR_THEME -u XCURSOR_PATH -u XDG_DATA_DIRS \
    HYPRLERP_PREFIX="$MOCK_HYPR" \
    LERP_GREETER_DIR="$STAGE_CURSOR/usr/share/lerp-greeter" \
    LERP_GREETER_HYPR_CONFIG="$STAGE_CURSOR/usr/share/lerp-greeter/hyprland.lua" \
    LERP_GREETER_STATE="$TMP/cur-state" \
    XDG_RUNTIME_DIR="$TMP/cur-run" \
    sh "$ROOT/bin/lerp-greeter-session")
printf '%s\n' "$env_out" | grep -q '^XCURSOR_THEME=MacOS-Like-Dark$' \
    || fail "lerp-greeter-session did not export XCURSOR_THEME=MacOS-Like-Dark: $env_out"
printf '%s\n' "$env_out" | grep -q '^HYPRCURSOR_THEME=MacOS-Like-Dark$' \
    || fail "lerp-greeter-session did not export HYPRCURSOR_THEME=MacOS-Like-Dark: $env_out"
printf '%s\n' "$env_out" | grep -q "^XCURSOR_PATH=$STAGE_CURSOR/usr/share/lerp-greeter/icons" \
    || fail "lerp-greeter-session did not prepend greeter icons to XCURSOR_PATH: $env_out"
printf '%s\n' "$env_out" | grep -q "^XDG_DATA_DIRS=$STAGE_CURSOR/usr/share/lerp-greeter:" \
    || fail "lerp-greeter-session did not prepend greeter dir to XDG_DATA_DIRS: $env_out"

echo "install-test: ok"
