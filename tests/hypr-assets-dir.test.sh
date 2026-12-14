#!/bin/sh
# Paths.assets_dir() must pick the same directory as A11yBridge, and 85-accessibility.lua
# must use it for the persisted invert shader and expose it to the invert hotkey.
set -eu

root=$(CDPATH='' cd -- "$(dirname "$0")/.." && pwd)
command -v lua >/dev/null 2>&1 || { echo "hypr-assets-dir: skipped (no lua)"; exit 0; }
lua_bin=$(command -v lua)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/lerp-assets-dir.XXXXXX")
trap 'rm -rf "$tmp"' EXIT INT TERM

rel=qml/Lerp/Core/assets
mk() { mkdir -p "$1"; : >"$1/a11y-invert-smart.glsl"; }
mk "$tmp/override"
mk "$tmp/desktop/share/lerp/$rel"
mk "$tmp/runtime/$rel"
mk "$tmp/fakehome/.local/share/lerp/$rel"
mkdir -p "$tmp/empty"

dir_for() {
    env -i HOME="$tmp/fakehome" PATHS_LUA="$root/config/hypr/lerp-paths.lua" "$@" "$lua_bin" -e \
        'io.write(dofile(os.getenv("PATHS_LUA")).assets_dir())'
}
expect() {
    want=$1; shift
    got=$(dir_for "$@")
    [ "$got" = "$want" ] || { echo "hypr-assets-dir: want $want, got $got ($*)" >&2; exit 1; }
}

expect "$tmp/fakehome/.local/share/lerp/$rel"
expect "$tmp/runtime/$rel" LERP_RUNTIME_PREFIX="$tmp/runtime"
expect "$tmp/desktop/share/lerp/$rel" LERP_RUNTIME_PREFIX="$tmp/runtime" LERP_DESKTOP_DIR="$tmp/desktop"
expect "$tmp/override" LERP_RUNTIME_PREFIX="$tmp/runtime" LERP_DESKTOP_DIR="$tmp/desktop" LERP_ASSETS_DIR="$tmp/override"
# A candidate without the shader is skipped.
expect "$tmp/runtime/$rel" LERP_RUNTIME_PREFIX="$tmp/runtime" LERP_ASSETS_DIR="$tmp/empty"

# Startup script applies the shader from the runtime layout and exposes the lookup.
mkdir -p "$tmp/cfg/conf.d" "$tmp/state/lerp"
cp "$root/config/hypr/lerp-paths.lua" "$tmp/cfg/lerp-paths.lua"
cp "$root/config/hypr/conf.d/85-accessibility.lua" "$tmp/cfg/conf.d/85-accessibility.lua"
printf 'invert=1\ninvert_mode=smart\n' >"$tmp/state/lerp/a11y.env"
cat >"$tmp/harness.lua" <<'LUA'
hl = {
    config = function(t)
        if t.decoration then print("shader=" .. t.decoration.screen_shader) end
    end,
    bind = function() end,
    get_config = function() return nil end,
}
dofile(arg[1])
print("global=" .. tostring(_G.lerp_assets_dir()))
LUA
out=$(env -i HOME="$tmp/fakehome" XDG_STATE_HOME="$tmp/state" LERP_HYPR_CONFIG_DIR="$tmp/cfg" \
    LERP_RUNTIME_PREFIX="$tmp/runtime" "$lua_bin" "$tmp/harness.lua" "$tmp/cfg/conf.d/85-accessibility.lua")
printf '%s\n' "$out" | grep -qx "shader=$tmp/runtime/$rel/a11y-invert-smart.glsl" \
    || { echo "hypr-assets-dir: startup shader not applied from runtime layout: $out" >&2; exit 1; }
printf '%s\n' "$out" | grep -qx "global=$tmp/runtime/$rel" \
    || { echo "hypr-assets-dir: _G.lerp_assets_dir missing or wrong: $out" >&2; exit 1; }

echo "hypr-assets-dir: ok"
