#!/bin/sh
# Regression tests for v1 blockers and high-priority fixes:
# PATH resolution, hyprland.lua VM lock restore & non-mutation, script hardening,
# lerp-user-setup backups, and uninstall.sh cleanup.
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/lerp-v1-fixes.XXXXXX")
trap 'rm -rf "$TMP"' EXIT INT TERM

fail() {
    printf 'v1-fixes: FAIL: %s\n' "$1" >&2
    exit 1
}

lua_bin=""
for cand in lua lua5.4 lua5.3 luajit; do
    if lua_path=$(command -v "$cand" 2>/dev/null); then
        lua_bin=$lua_path
        break
    fi
done
[ -n "$lua_bin" ] || fail "lua interpreter required"

# 1. Paths.bin(name) checks bin_home, then PATH, skips directories, falls back to bin_home.
mkdir -p "$TMP/p-home" "$TMP/p-bin" "$TMP/p-path/lerp-dir" "$TMP/p-empty"
: > "$TMP/p-bin/in-home"
: > "$TMP/p-path/in-path"
: > "$TMP/p-path/in-home"

got=$(env -i HOME="$TMP/p-home" XDG_BIN_HOME="$TMP/p-bin" PATH="$TMP/p-path" \
    PATHS_LUA="$ROOT/config/hypr/lerp-paths.lua" "$lua_bin" -e '
    local P = dofile(os.getenv("PATHS_LUA"))
    print("1=" .. P.bin("in-home"))
    print("2=" .. P.bin("in-path"))
    print("3=" .. P.bin("lerp-dir"))
    print("4=" .. P.bin("missing-tool"))
')
printf '%s\n' "$got" | grep -qx "1=$TMP/p-bin/in-home" || fail "Paths.bin did not prefer bin_home: $got"
printf '%s\n' "$got" | grep -qx "2=$TMP/p-path/in-path" || fail "Paths.bin did not resolve from PATH: $got"
printf '%s\n' "$got" | grep -qx "3=$TMP/p-bin/lerp-dir" || fail "Paths.bin matched a directory: $got"
printf '%s\n' "$got" | grep -qx "4=$TMP/p-bin/missing-tool" || fail "Paths.bin fallback mismatch: $got"

# 2. 70-binds.lua resolves nvim-help via Paths.bin("nvim-help") (e.g. from PATH).
mkdir -p "$TMP/cfg70/conf.d" "$TMP/bin70" "$TMP/path70"
cp "$ROOT/config/hypr/lerp-paths.lua" "$TMP/cfg70/lerp-paths.lua"
cp "$ROOT/config/hypr/conf.d/70-binds.lua" "$TMP/cfg70/conf.d/70-binds.lua"
: > "$TMP/path70/nvim-help"
cat > "$TMP/harness70.lua" <<'LUA'
hl = { dsp = {} }
function hl.dsp.window() end
hl.dsp.window = {
    close = function() return "close" end,
    float = function() return "float" end,
    snap = function() return "snap" end,
    move = function() return "move" end,
    drag = function() return "drag" end,
    resize = function() return "resize" end,
}
hl.dsp.workspace = {
    toggle_special = function() return "spec" end,
    layout = function() return "layout" end,
}
function hl.dsp.exec_cmd(s) return { kind = "exec", value = s } end
function hl.dsp.layout(s) return s end
function hl.dsp.focus(s) return s end
function hl.bind(chord, target)
    if chord == "SUPER + H" then print(target.value) end
end
dofile(arg[1])
LUA
bind_out=$(env -i HOME="$TMP/p-home" XDG_CONFIG_HOME="$TMP/cfg70" LERP_HYPR_CONFIG_DIR="$TMP/cfg70" \
    XDG_BIN_HOME="$TMP/bin70" PATH="$TMP/path70" "$lua_bin" "$TMP/harness70.lua" "$TMP/cfg70/conf.d/70-binds.lua")
[ "$bind_out" = "bash -lc '$TMP/path70/nvim-help'" ] || fail "70-binds.lua nvim-help mismatch: $bind_out"

# 3. hyprland.lua: no forced en_US.UTF-8, no gsettings mutation, allow_session_lock_restore in VM.
mkdir -p "$TMP/hlcfg/conf.d" "$TMP/hlstate/lerp"
cp "$ROOT/config/hypr/lerp-paths.lua" "$TMP/hlcfg/lerp-paths.lua"
cp "$ROOT/config/hypr/lerp-apply.lua" "$TMP/hlcfg/lerp-apply.lua"
cp "$ROOT/config/hypr/lerp.lua" "$TMP/hlcfg/lerp.lua"
cp "$ROOT/config/hypr/hyprland.lua" "$TMP/hlcfg/hyprland.lua"
printf '%s\n' '-- stub' > "$TMP/hlcfg/conf.d/00-stub.lua"
cat > "$TMP/harness-hl.lua" <<'LUA'
local orig_require = require
function require(mod)
    if mod:match("%*%.lua$") then return end
    if mod:match("%.lua$") then return dofile(mod) end
    return orig_require(mod)
end
local envs, cmds, lock_restore, liquid_set = {}, {}, nil, false
hl = { dsp = {}, json = nil }
function hl.env(k, v) envs[k] = v end
function hl.exec_cmd(c) cmds[#cmds + 1] = c end
function hl.on() end
function hl.bind() end
function hl.unbind() end
function hl.layer_rule() end
function hl.window_rule() end
function hl.monitor() end
function hl.get_config(k)
    if k == "decoration.lerp_liquid.enabled" then return false end
    return nil
end
function hl.config(t)
    if t.misc and t.misc.allow_session_lock_restore ~= nil then
        lock_restore = t.misc.allow_session_lock_restore
    end
    if t.decoration and t.decoration.lerp_liquid ~= nil then
        liquid_set = true
    end
end
function hl.dsp.exec_cmd(s) return s end
function hl.dsp.global(s) return s end
function hl.dsp.lock_session() return "lock" end
dofile(arg[1])
assert(envs["LC_TIME"] == nil, "hyprland.lua forced LC_TIME")
assert(envs["LC_NUMERIC"] == nil, "hyprland.lua forced LC_NUMERIC")
for _, c in ipairs(cmds) do
    assert(not c:find("gsettings", 1, true), "hyprland.lua called gsettings: " .. c)
end
assert(lock_restore == true, "allow_session_lock_restore not enabled in VM on hyprlerp")
assert(liquid_set == false, "lerp_liquid unexpectedly enabled in VM")
LUA
env -i HOME="$TMP/p-home" XDG_CONFIG_HOME="$TMP/hlcfg" XDG_STATE_HOME="$TMP/hlstate" \
    XDG_BIN_HOME="$TMP/bin70" LERP_HYPR_CONFIG_DIR="$TMP/hlcfg" LERP_VM=1 LERP_TITLEBARS_DISABLE=1 \
    "$lua_bin" "$TMP/harness-hl.lua" "$TMP/hlcfg/hyprland.lua"

# 4. lerp-reload & hypr-titlebars fall back to PATH when $bin_home has no tools.
mkdir -p "$TMP/tb-empty-bin" "$TMP/tb-path-bin" "$TMP/tb-state"
cat > "$TMP/tb-path-bin/hyprctl" <<'EOF'
#!/bin/sh
if [ "${1:-}" = "getoption" ]; then
    printf 'bool: true\n'
fi
exit 0
EOF
cat > "$TMP/tb-path-bin/lerp-titlebars" <<EOF
#!/bin/sh
printf 'titlebars-from-path\n' > "$TMP/tb-called"
exit 1
EOF
cat > "$TMP/tb-path-bin/lerp-reload" <<EOF
#!/bin/sh
printf 'reload-from-path\n' >> "$TMP/tb-called"
exit 0
EOF
cat > "$TMP/tb-path-bin/notify-send" <<'EOF'
#!/bin/sh
exit 0
EOF
chmod +x "$TMP/tb-path-bin/"*
XDG_BIN_HOME="$TMP/tb-empty-bin" XDG_STATE_HOME="$TMP/tb-state" PATH="$TMP/tb-path-bin:$PATH" \
    "$ROOT/bin/hypr-titlebars"
grep -qx 'titlebars-from-path' "$TMP/tb-called" || fail "hypr-titlebars did not fall back to PATH lerp-titlebars"
grep -qx 'reload-from-path' "$TMP/tb-called" || fail "hypr-titlebars did not fall back to PATH lerp-reload"

mkdir -p "$TMP/rl-empty-bin" "$TMP/rl-path-bin" "$TMP/rl-state" "$TMP/rl-cfg"
cat > "$TMP/rl-path-bin/hyprctl" <<'EOF'
#!/bin/sh
exit 0
EOF
cat > "$TMP/rl-path-bin/lerp-titlebars" <<EOF
#!/bin/sh
printf 'tb\n' > "$TMP/rl-log"
EOF
cat > "$TMP/rl-path-bin/lerp-start" <<EOF
#!/bin/sh
printf 'start:%s\n' "\$*" >> "$TMP/rl-log"
EOF
cat > "$TMP/rl-path-bin/sleep" <<'EOF'
#!/bin/sh
exit 0
EOF
cat > "$TMP/rl-path-bin/pgrep" <<'EOF'
#!/bin/sh
exit 1
EOF
cat > "$TMP/rl-path-bin/pkill" <<'EOF'
#!/bin/sh
exit 0
EOF
cat > "$TMP/rl-path-bin/setsid" <<'EOF'
#!/bin/sh
exec "$@"
EOF
chmod +x "$TMP/rl-path-bin/"*
XDG_BIN_HOME="$TMP/rl-empty-bin" XDG_STATE_HOME="$TMP/rl-state" XDG_CONFIG_HOME="$TMP/rl-cfg" \
    PATH="$TMP/rl-path-bin:$PATH" "$ROOT/bin/lerp-reload" --no-cover >/dev/null
grep -qx 'tb' "$TMP/rl-log" || fail "lerp-reload did not fall back to PATH lerp-titlebars"
grep -qx 'start:Lerp' "$TMP/rl-log" || fail "lerp-reload did not fall back to PATH lerp-start"

# 5. lerp-portal-setup resolves portal binary via PATH and writes resolved XDG_DATA_HOME/lerp/portals.
mkdir -p "$TMP/ps-empty-bin" "$TMP/ps-path-bin" "$TMP/ps-cfg" "$TMP/ps-custom-data"
: > "$TMP/ps-path-bin/lerp-portal-globalshortcuts"
chmod +x "$TMP/ps-path-bin/lerp-portal-globalshortcuts"
HOME="$TMP/p-home" XDG_BIN_HOME="$TMP/ps-empty-bin" XDG_CONFIG_HOME="$TMP/ps-cfg" \
    XDG_DATA_HOME="$TMP/ps-custom-data" PATH="$TMP/ps-path-bin:$PATH" \
    "$ROOT/bin/lerp-portal-setup" --no-systemd
grep -qx "ExecStart=$TMP/ps-path-bin/lerp-portal-globalshortcuts" \
    "$TMP/ps-cfg/systemd/user/lerp-portal-globalshortcuts.service" \
    || fail "lerp-portal-setup service did not use resolved portal_bin"
grep -qx "Exec=$TMP/ps-path-bin/lerp-portal-globalshortcuts" \
    "$TMP/ps-custom-data/dbus-1/services/org.freedesktop.impl.portal.desktop.lerp.service" \
    || fail "lerp-portal-setup dbus service did not use resolved portal_bin"
grep -qx "Environment=XDG_DESKTOP_PORTAL_DIR=$TMP/ps-custom-data/lerp/portals" \
    "$TMP/ps-cfg/systemd/user/xdg-desktop-portal.service.d/lerp-portal.conf" \
    || fail "lerp-portal-setup conf did not respect XDG_DATA_HOME"

# 6. lerp-scale-fix validates monitor fields and rejects injection attempts.
mkdir -p "$TMP/sf-bin" "$TMP/sf-state"
cat > "$TMP/sf-bin/sleep" <<'EOF'
#!/bin/sh
exit 0
EOF
cat > "$TMP/sf-bin/hyprctl" <<EOF
#!/bin/sh
case "\$1" in
    monitors)
        cat <<'JSON'
[
  {"name": "DP-1", "width": 2560, "height": 1440, "refreshRate": 144.0, "x": -1920, "y": 0, "scale": 1.25},
  {"name": "DP-2\", os.execute(\"id\"), \"", "width": 1920, "height": 1080, "refreshRate": 60.0, "x": 0, "y": 0, "scale": 1.5}
]
JSON
        ;;
    eval)
        printf '%s\n' "\$2" >> "$TMP/sf-eval.log"
        ;;
esac
EOF
chmod +x "$TMP/sf-bin/"*
: > "$TMP/sf-eval.log"
XDG_STATE_HOME="$TMP/sf-state" LERP_SCALE_FIX_DELAY=0 PATH="$TMP/sf-bin:$PATH" \
    "$ROOT/bin/lerp-scale-fix"
[ "$(wc -l < "$TMP/sf-eval.log" | tr -d ' ')" -eq 1 ] \
    || fail "lerp-scale-fix evaluated unexpected monitor entry: $(cat "$TMP/sf-eval.log")"
grep -qF 'output = "DP-1", mode = "2560x1440@144", position = "-1920x0", scale = 1.25' "$TMP/sf-eval.log" \
    || fail "lerp-scale-fix did not emit valid monitor eval"

# 7. lerp-capture passes -- before title/body in notify-send.
mkdir -p "$TMP/cap-bin"
cat > "$TMP/cap-bin/notify-send" <<EOF
#!/bin/sh
printf '%s\n' "\$*" > "$TMP/cap-notify.log"
EOF
cat > "$TMP/cap-bin/slurp" <<'EOF'
#!/bin/sh
printf '0,0 10x10\n'
EOF
cat > "$TMP/cap-bin/grim" <<'EOF'
#!/bin/sh
printf 'img\n'
EOF
cat > "$TMP/cap-bin/tesseract" <<'EOF'
#!/bin/sh
printf '%s\n' '--malicious-flag'
EOF
cat > "$TMP/cap-bin/wl-copy" <<'EOF'
#!/bin/sh
cat >/dev/null
EOF
chmod +x "$TMP/cap-bin/"*
PATH="$TMP/cap-bin:$PATH" "$ROOT/bin/lerp-capture" ocr >/dev/null
grep -qx -- '-a Lerp -- Copied text (OCR) --malicious-flag' "$TMP/cap-notify.log" \
    || fail "lerp-capture notify-send missing -- separator: $(cat "$TMP/cap-notify.log")"

# 8. lerp-hook skips non-executable hooks and runs executable ones.
mkdir -p "$TMP/hk-cfg/lerp/hooks/theme-changed.d"
cat > "$TMP/hk-cfg/lerp/hooks/theme-changed.d/10-noexec.sh" <<EOF
#!/bin/sh
printf 'bad\n' >> "$TMP/hk.log"
EOF
chmod 644 "$TMP/hk-cfg/lerp/hooks/theme-changed.d/10-noexec.sh"
cat > "$TMP/hk-cfg/lerp/hooks/theme-changed.d/20-exec.sh" <<EOF
#!/bin/sh
printf 'good:%s\n' "\$1" >> "$TMP/hk.log"
EOF
chmod 755 "$TMP/hk-cfg/lerp/hooks/theme-changed.d/20-exec.sh"
: > "$TMP/hk.log"
XDG_CONFIG_HOME="$TMP/hk-cfg" "$ROOT/bin/lerp-hook" theme-changed '{}'
grep -qx 'good:theme-changed' "$TMP/hk.log" || fail "lerp-hook did not run executable hook"
if grep -q 'bad' "$TMP/hk.log"; then
    fail "lerp-hook executed non-executable hook"
fi

# 9. lerp-user-setup backs up mimeapps.list, xdg-terminals.list, and fontconfig/conf.d/* once.
mkdir -p "$TMP/us-desk/config/fontconfig/conf.d" "$TMP/us-desk/share/applications" \
    "$TMP/us-cfg/fontconfig/conf.d" "$TMP/us-data/applications" "$TMP/us-state" "$TMP/us-bin" "$TMP/us-home"
printf 'new-fc\n' > "$TMP/us-desk/config/fontconfig/conf.d/75-apple-emoji.conf"
printf 'new-mime\n' > "$TMP/us-desk/share/applications/mimeapps.list"
printf 'new-term\n' > "$TMP/us-desk/share/xdg-terminals.list"
printf 'user-fc\n' > "$TMP/us-cfg/fontconfig/conf.d/75-apple-emoji.conf"
printf 'user-mime\n' > "$TMP/us-data/applications/mimeapps.list"
printf 'user-term\n' > "$TMP/us-data/xdg-terminals.list"

env HOME="$TMP/us-home" XDG_CONFIG_HOME="$TMP/us-cfg" XDG_DATA_HOME="$TMP/us-data" \
    XDG_STATE_HOME="$TMP/us-state" XDG_BIN_HOME="$TMP/us-bin" LERP_DESKTOP_DIR="$TMP/us-desk" \
    "$ROOT/bin/lerp-user-setup" --force
[ "$(cat "$TMP/us-cfg/fontconfig/conf.d/75-apple-emoji.conf.lerp-backup")" = 'user-fc' ] \
    || fail "lerp-user-setup did not back up fontconfig rule"
[ "$(cat "$TMP/us-data/applications/mimeapps.list.lerp-backup")" = 'user-mime' ] \
    || fail "lerp-user-setup did not back up mimeapps.list"
[ "$(cat "$TMP/us-data/xdg-terminals.list.lerp-backup")" = 'user-term' ] \
    || fail "lerp-user-setup did not back up xdg-terminals.list"

env HOME="$TMP/us-home" XDG_CONFIG_HOME="$TMP/us-cfg" XDG_DATA_HOME="$TMP/us-data" \
    XDG_STATE_HOME="$TMP/us-state" XDG_BIN_HOME="$TMP/us-bin" LERP_DESKTOP_DIR="$TMP/us-desk" \
    "$ROOT/bin/lerp-user-setup" --force
[ "$(cat "$TMP/us-data/applications/mimeapps.list.lerp-backup")" = 'user-mime' ] \
    || fail "second lerp-user-setup run overwrote .lerp-backup"

# 10. uninstall.sh cleans up LerpSettingsBackend, xdg-terminals.list, xdph.conf, stops service, and has no broken footer.
mkdir -p "$TMP/un-home" "$TMP/un-cfg/hypr" "$TMP/un-data/lerp/qml/Lerp/SettingsBackend" \
    "$TMP/un-state" "$TMP/un-bin" "$TMP/un-fake-bin"
: > "$TMP/un-data/lerp/qml/Lerp/SettingsBackend/qmldir"
: > "$TMP/un-data/xdg-terminals.list"
: > "$TMP/un-cfg/hypr/xdph.conf"
cat > "$TMP/un-fake-bin/systemctl" <<EOF
#!/bin/sh
printf '%s\n' "\$*" >> "$TMP/un-systemctl.log"
EOF
chmod +x "$TMP/un-fake-bin/systemctl"
: > "$TMP/un-systemctl.log"
HOME="$TMP/un-home" XDG_CONFIG_HOME="$TMP/un-cfg" XDG_DATA_HOME="$TMP/un-data" \
    XDG_STATE_HOME="$TMP/un-state" XDG_BIN_HOME="$TMP/un-bin" PATH="$TMP/un-fake-bin:$PATH" \
    LERP_DEV="${LERP_DEV:-$ROOT/build/tools/lerp-dev}" \
    "$ROOT/uninstall.sh" --purge-hypr > "$TMP/un.out"
[ ! -e "$TMP/un-data/lerp/qml/Lerp/SettingsBackend" ] || fail "uninstall.sh kept LerpSettingsBackend"
[ ! -e "$TMP/un-data/xdg-terminals.list" ] || fail "uninstall.sh kept xdg-terminals.list"
[ ! -e "$TMP/un-cfg/hypr/xdph.conf" ] || fail "uninstall.sh --purge-hypr kept xdph.conf"
grep -qx -- '--user stop lerp-portal-globalshortcuts.service' "$TMP/un-systemctl.log" \
    || fail "uninstall.sh did not stop lerp-portal-globalshortcuts.service"
grep -qx -- '--user daemon-reload' "$TMP/un-systemctl.log" \
    || fail "uninstall.sh did not run systemctl --user daemon-reload"
if grep -q 'lerp-reload' "$TMP/un.out"; then
    fail "uninstall.sh footer still tells user to run lerp-reload"
fi

echo "v1-fixes: ok"
