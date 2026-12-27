#!/bin/sh
# Behavioural test for displays.json loading in config/hypr/hyprland.lua + lerp-apply.lua.
set -eu

root=$(CDPATH='' cd -- "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/lerp-hypr-displays.XXXXXX")
trap 'rm -rf "$tmp"' EXIT INT TERM
command -v lua >/dev/null 2>&1 || { echo "hypr-displays-lua: skipped (no lua)"; exit 0; }
command -v python3 >/dev/null 2>&1 || { echo "hypr-displays-lua: skipped (no python3)"; exit 0; }

mkdir -p "$tmp/config/hypr/conf.d" "$tmp/config/lerp" "$tmp/state/lerp" "$tmp/bin" "$tmp/home"
cp "$root/config/hypr/hyprland.lua" "$tmp/config/hypr/hyprland.lua"
cp "$root/config/hypr/lerp-paths.lua" "$tmp/config/hypr/lerp-paths.lua"
cp "$root/config/hypr/lerp-apply.lua" "$tmp/config/hypr/lerp-apply.lua"
cp "$root/config/hypr/conf.d/00-monitors.lua" "$tmp/config/hypr/conf.d/00-monitors.lua"

# Minimal stub lerp.lua so hyprland.lua exercises its own display loader cleanly.
printf -- '-- stub\n' >"$tmp/config/hypr/lerp.lua"

cat >"$tmp/json2lua.py" <<'PY'
import json, sys

def lua_str(s):
    return '"' + ''.join(f'\\{b:03d}' for b in s.encode('utf-8')) + '"'

def to_lua(v):
    if v is None:
        return 'nil'
    if isinstance(v, bool):
        return 'true' if v else 'false'
    if isinstance(v, (int, float)):
        return repr(v)
    if isinstance(v, str):
        return lua_str(v)
    if isinstance(v, list):
        return '{' + ','.join(to_lua(x) for x in v) + '}'
    if isinstance(v, dict):
        return '{' + ','.join(f'[{lua_str(k)}]={to_lua(val)}' for k, val in v.items()) + '}'
    raise TypeError(type(v))

def reject_const(_):
    raise ValueError('non-standard JSON constant')

try:
    with open(sys.argv[1], encoding='utf-8') as fh:
        data = json.load(fh, parse_constant=reject_const)
    print(to_lua(data))
except Exception:
    sys.exit(1)
PY

cat >"$tmp/harness.lua" <<'LUA'
local calls = {}
local real_require = require
function require(mod)
    if mod:match("%*%.lua$") then
        local dir = mod:gsub("/[^/]*%*%.lua$", "")
        dofile(dir .. "/00-monitors.lua")
        return
    end
    if mod:match("%.lua$") then
        dofile(mod)
        return
    end
    return real_require(mod)
end

local helper_dir = assert(os.getenv("TEST_HELPER_DIR"))
local function decode_json(src)
    if type(src) ~= "string" then return nil, "expected string" end
    local tmp_path = helper_dir .. "/decode-input.json"
    local f = assert(io.open(tmp_path, "w"))
    f:write(src)
    f:close()
    local cmd = string.format("python3 %q %q 2>/dev/null", helper_dir .. "/json2lua.py", tmp_path)
    local p = io.popen(cmd, "r")
    if not p then return nil, "popen failed" end
    local out = p:read("a") or ""
    local ok = p:close()
    if not ok or out == "" then return nil, "invalid json" end
    local fn, err = load("return " .. out)
    if not fn then return nil, err end
    return fn()
end

local connected_spec = os.getenv("MOCK_MONITORS") or "DP-1:Dell U2723QE"
local mock_monitors = {}
for item in connected_spec:gmatch("[^,]+") do
    local name, desc = item:match("^([^:]+):(.*)$")
    if name then
        mock_monitors[#mock_monitors + 1] = { name = name, description = desc }
    end
end

hl = {
    dsp = {
        exec_cmd = function(s) return { kind = "exec", value = s } end,
        global = function(s) return { kind = "global", value = s } end,
    },
    version = function() return "0.57.0" end,
    get_loaded_plugins = function() return {} end,
    get_config = function() return nil end,
    get_monitors = function() return mock_monitors end,
    on = function() end,
    env = function() end,
    exec_cmd = function() end,
    bind = function() end,
    config = function() end,
    layer_rule = function() end,
    monitor = function(tbl)
        calls[#calls + 1] = tbl
    end,
}

if os.getenv("NO_HL_JSON") ~= "1" then
    hl.json = { decode = decode_json }
end

dofile(assert(arg[1]))
for _, c in ipairs(calls) do
    if c.disabled then
        print(string.format("%s\tdisabled", tostring(c.output or "")))
    else
        print(string.format("%s\t%s\t%s\t%s",
            tostring(c.output or ""), tostring(c.mode or ""),
            tostring(c.position or ""), tostring(c.scale or "")))
    end
end
LUA

run_case() {
    HOME="$tmp/home" XDG_CONFIG_HOME="$tmp/config" XDG_STATE_HOME="$tmp/state" \
        XDG_BIN_HOME="$tmp/bin" TEST_HELPER_DIR="$tmp" \
        lua "$tmp/harness.lua" "$tmp/config/hypr/hyprland.lua"
}

fail() { printf 'hypr-displays-lua: FAIL: %s\n' "$1" >&2; exit 1; }

# 1. Missing displays.json leaves only the wildcard 00-monitors.lua rule.
if lua -e "local p = dofile('$tmp/config/hypr/lerp-paths.lua'); os.exit(p.is_vm and 0 or 1)"; then
    default_rule=$(printf '\tpreferred\tauto\t1')
else
    default_rule=$(printf '\thighres\tauto\tauto')
fi
out=$(run_case)
[ "$out" = "$default_rule" ] || fail "missing displays.json produced unexpected rules: $out"

# 2. Valid compositor-owned displays.json in XDG_STATE_HOME applies matched topology.
cat >"$tmp/state/lerp/displays.json" <<'JSON'
{
  "_version": 1,
  "topologies": {
    "desc:BOE|desc:Dell U2723QE": {
      "outputs": [
        { "selector": "desc:BOE", "connector": "eDP-1", "disabled": true },
        { "selector": "desc:Dell U2723QE", "connector": "DP-1", "disabled": false, "mode": "2560x1440@143.9Hz", "position": "1920x0", "scale": 1.6 }
      ]
    }
  },
  "active": {
    "outputs": [
      { "selector": "desc:BOE", "connector": "eDP-1", "disabled": true },
      { "selector": "desc:Dell U2723QE", "connector": "DP-1", "disabled": false, "mode": "2560x1440@143.9Hz", "position": "1920x0", "scale": 1.6 }
    ]
  }
}
JSON

# 2a. Docked (both connected): disables eDP-1 and configures DP-1.
out=$(MOCK_MONITORS="eDP-1:BOE,DP-1:Dell U2723QE" run_case)
expected=$(printf '%s\ndesc:BOE\tdisabled\ndesc:Dell U2723QE\t2560x1440@143.90\t1920x0\t1.6' "$default_rule")
[ "$out" = "$expected" ] || fail "matched docked topology mismatch: $out"

# 2b. Undocked (only eDP-1 connected): MUST NOT fall back to docked `active` or disable eDP-1!
out=$(MOCK_MONITORS="eDP-1:BOE" run_case)
[ "$out" = "$default_rule" ] || fail "undocked boot emitted unexpected rule (safety violation): $out"

# 3. Corrupt JSON or non-object JSON must never break hyprland.lua.
for bad_json in '{ broken' '[]' 'null' '42' ''; do
    printf '%s' "$bad_json" >"$tmp/state/lerp/displays.json"
    out=$(run_case)
    [ "$out" = "$default_rule" ] || fail "bad JSON ($bad_json) produced unexpected rules: $out"
done

# 4. Absent hl.json degrades cleanly without error.
cat >"$tmp/state/lerp/displays.json" <<'JSON'
{
  "_version": 1,
  "topologies": {
    "desc:Dell U2723QE": {
      "outputs": [
        { "selector": "desc:Dell U2723QE", "connector": "DP-1", "disabled": false, "mode": "2560x1440@144.00", "position": "0x0", "scale": 1.6 }
      ]
    }
  }
}
JSON
out=$(NO_HL_JSON=1 run_case)
[ "$out" = "$default_rule" ] || fail "missing hl.json produced unexpected rules: $out"

# 5. User block runs after saved displays so manual overrides still win.
printf '\nhl.monitor({ output = "DP-1", mode = "2560x1440@144", position = "0x0", scale = 1.25 })\n' \
    >>"$tmp/config/hypr/hyprland.lua"
out=$(run_case)
last=$(printf '%s\n' "$out" | tail -n 1)
[ "$last" = "$(printf 'DP-1\t2560x1440@144\t0x0\t1.25')" ] || fail "user block did not run after displays.json: $out"

# 6. Cold boot BEFORE monitor discovery + post-discovery monitor.added/hyprland.start,
#    stale selector deduplication, greeter undocked safety, and a11y.invert partial deltas + bind.
cat >"$tmp/regressions.lua" <<'LUA'
local helper_dir = assert(os.getenv("TEST_HELPER_DIR"))
local function decode_json(src)
    local tmp_path = helper_dir .. "/decode-reg.json"
    local f = assert(io.open(tmp_path, "w"))
    f:write(src)
    f:close()
    local p = assert(io.popen(string.format("python3 %q %q 2>/dev/null", helper_dir .. "/json2lua.py", tmp_path), "r"))
    local out = p:read("a") or ""
    assert(p:close() and out ~= "", "json decode failed")
    return assert(load("return " .. out))()
end

local monitors = {}
local hooks = {}
local monitor_calls = {}
local config_calls = {}
local binds = {}
local cur_shader = ""

hl = {
    json = { decode = decode_json },
    dsp = {
        exec_cmd = function(s) return { kind = "exec", value = s } end,
        global = function(s) return { kind = "global", value = s } end,
    },
    get_monitors = function() return monitors end,
    get_config = function(k)
        if k == "decoration.screen_shader" then return cur_shader end
        return nil
    end,
    on = function(ev, cb)
        hooks[ev] = hooks[ev] or {}
        hooks[ev][#hooks[ev] + 1] = cb
    end,
    monitor = function(t) monitor_calls[#monitor_calls + 1] = t end,
    config = function(t)
        config_calls[#config_calls + 1] = t
        if t.decoration and t.decoration.screen_shader ~= nil then
            cur_shader = t.decoration.screen_shader
        end
    end,
    bind = function(chord, fn) binds[chord] = fn end,
    unbind = function(chord) binds[chord] = nil end,
    exec_cmd = function() end,
}

local function fire(ev, arg1)
    for _, cb in ipairs(hooks[ev] or {}) do cb(arg1) end
end

local state_file = assert(os.getenv("XDG_STATE_HOME")) .. "/lerp/displays.json"
local f = assert(io.open(state_file, "w"))
f:write([[{
  "_version": 1,
  "topologies": {
    "desc:BOE|desc:Dell U2723QE": {
      "outputs": [
        { "selector": "desc:BOE", "connector": "eDP-1", "disabled": true },
        { "selector": "desc:Dell U2723QE", "connector": "DP-1", "disabled": false, "mode": "2560x1440@144.00", "position": "0x0", "scale": 1.5 }
      ]
    },
    "desc:BOE": {
      "outputs": [
        { "selector": "desc:BOE", "connector": "eDP-1", "disabled": false, "mode": "1920x1080@60.00", "position": "0x0", "scale": 1.0 }
      ]
    },
    "desc:Panel": {
      "outputs": [
        { "selector": "desc:Other", "connector": "eDP-1", "disabled": false, "mode": "1920x1080@60.00", "position": "0x0", "scale": 1.0 },
        { "selector": "desc:Panel", "connector": "eDP-1", "disabled": true }
      ]
    }
  }
}]])
f:close()

-- 6a. Cold boot with empty monitors (real hyprlerp ConfigManager init order).
local LerpApply = dofile(assert(os.getenv("XDG_CONFIG_HOME")) .. "/hypr/lerp-apply.lua")
LerpApply.boot()
assert(#monitor_calls == 0, "expected 0 monitor calls before DRM discovery")
assert(hooks["hyprland.start"] and #hooks["hyprland.start"] == 1, "missing hyprland.start hook")
assert(hooks["monitor.added"] and #hooks["monitor.added"] == 1, "missing monitor.added hook")

-- Hardware appears alongside transient FALLBACK monitor -> FALLBACK must be ignored,
-- docked topology restores cleanly, and hyprland.start does not duplicate.
monitors = {
    { name = "FALLBACK", description = "" },
    { name = "eDP-1", description = "BOE" },
    { name = "DP-1", description = "Dell U2723QE" },
}
fire("monitor.added")
assert(#monitor_calls == 2, "expected 2 monitor calls after discovery, got " .. tostring(#monitor_calls))
assert(monitor_calls[1].output == "desc:BOE" and monitor_calls[1].disabled == true)
assert(monitor_calls[2].output == "desc:Dell U2723QE" and monitor_calls[2].disabled == false
       and monitor_calls[2].mode == "2560x1440@144.00" and monitor_calls[2].transform == 0
       and monitor_calls[2].vrr == -1 and monitor_calls[2].bitdepth == 8 and monitor_calls[2].mirror == "")
fire("hyprland.start")
assert(#monitor_calls == 2, "hyprland.start duplicated already-applied topology")

-- 6a-2. Real hyprlerp Monitor.cpp:257 ordering: monitor.removed fires BEFORE DP-1 is
--       erased from hl.get_monitors()! Must STILL restore desc:BOE with explicit disabled=false!
monitor_calls = {}
fire("monitor.removed", { name = "DP-1", description = "Dell U2723QE" })
assert(#monitor_calls == 1, "monitor.removed pre-erase failed to restore sole panel, got " .. tostring(#monitor_calls))
assert(monitor_calls[1].output == "desc:BOE" and monitor_calls[1].disabled == false,
       "undock did not explicitly clear sticky disabled=true on desc:BOE!")

-- 6b. Stale selector safety: connector match resolves to LIVE selector (desc:Panel),
--     deduplicates per live monitor, and NEVER applies stale desc:Other or disables sole panel.
monitor_calls = {}
monitors = { { name = "eDP-1", description = "Panel" } }
fire("monitor.removed")
assert(#monitor_calls == 1, "expected 1 deduplicated live monitor call, got " .. tostring(#monitor_calls))
assert(monitor_calls[1].output == "desc:Panel" and monitor_calls[1].disabled == false,
       "stale selector leaked or panel disabled: " .. tostring(monitor_calls[1].output))

-- 6b-2. User-block cold-boot precedence: hl.monitor() recorded via track_user_monitors()
--       is NOT overwritten when post-discovery monitor.added runs.
monitor_calls = {}
_G._lerp_last_display_topology = nil
LerpApply.track_user_monitors()
hl.monitor({ output = "desc:BOE", mode = "1920x1080@120", position = "0x0", scale = 1.25 })
assert(#monitor_calls == 1 and monitor_calls[1].mode == "1920x1080@120")
monitors = { { name = "eDP-1", description = "BOE" } }
fire("monitor.added")
assert(#monitor_calls == 1, "post-discovery restore overwrote user-block hl.monitor override!")
_G._lerp_user_monitor_overrides = nil

-- 6c. a11y.invert partial deltas + shortcut callback registration.
local assets_dir = assert(os.getenv("LERP_ASSETS_DIR"))
assert(io.open(assets_dir .. "/a11y-invert.glsl", "w")):close()
assert(io.open(assets_dir .. "/a11y-invert-smart.glsl", "w")):close()
LerpApply.apply_settings({ accessibility = { invert = true, invertMode = "smart" } })
assert(cur_shader:match("a11y%-invert%-smart%.glsl$"), "expected smart shader")
LerpApply.apply_settings({ accessibility = { invertMode = "all" } })
assert(cur_shader:match("a11y%-invert%.glsl$"), "partial invertMode delta failed to update shader")
LerpApply.apply_settings({ accessibility = { invert = false } })
assert(cur_shader == "", "invert=false did not clear shader")
-- invert=false must NEVER clobber wellbeing-grayscale.glsl or custom user shaders.
cur_shader = "/home/example/.local/state/lerp/wellbeing-grayscale.glsl"
LerpApply.apply_settings({ accessibility = { invert = false } })
assert(cur_shader == "/home/example/.local/state/lerp/wellbeing-grayscale.glsl",
       "invert=false clobbered wellbeing-grayscale.glsl!")
cur_shader = "/home/example/custom-shader.glsl"
LerpApply.apply_settings({ accessibility = { invert = false } })
assert(cur_shader == "/home/example/custom-shader.glsl",
       "invert=false clobbered custom user shader!")
assert(type(LerpApply.apply_fixed_workspaces) == "function",
       "M.apply_fixed_workspaces must be exported for hot-reload hooks")
LerpApply.apply_settings({ accessibility = { invert = true } })
assert(cur_shader:match("a11y%-invert%.glsl$"), "re-enabling invert lost stored invertMode='all'")

cur_shader = ""
LerpApply.apply_shortcuts({ overrides = { ["a11y.invert"] = { chord = "SUPER + I", enabled = true } } })
assert(cur_shader == "", "a11y.invert shortcut executed during registration!")
assert(type(binds["SUPER + I"]) == "function", "a11y.invert bound nil instead of callback function")
binds["SUPER + I"]()
assert(cur_shader:match("a11y%-invert%.glsl$"), "invoking a11y.invert callback did not enable shader")

-- 6d. Greeter undocked safety: docked topology in compositor.json must NEVER disable sole laptop panel.
local greeter_etc = assert(os.getenv("LERP_GREETER_ETC"))
local gf = assert(io.open(greeter_etc .. "/compositor.json", "w"))
gf:write([[{
  "schemaVersion": 1,
  "topologies": {
    "desc:BOE|desc:Dell U2723QE": {
      "outputs": [
        { "selector": "desc:BOE", "connector": "eDP-1", "disabled": true },
        { "selector": "desc:Dell U2723QE", "connector": "DP-1", "disabled": false, "mode": "2560x1440@144.00", "position": "0x0", "scale": 1.5 }
      ]
    }
  }
}]])
gf:close()

hooks = {}
monitor_calls = {}
monitors = {}
dofile(assert(os.getenv("GREETER_HYPR_LUA")))
monitors = { { name = "eDP-1", description = "BOE" } }
fire("monitor.added")
fire("hyprland.start")
for _, c in ipairs(monitor_calls) do
    assert(c.disabled ~= true, "greeter disabled sole undocked laptop panel!")
end
LUA

mkdir -p "$tmp/assets" "$tmp/greeter-etc"
HOME="$tmp/home" XDG_CONFIG_HOME="$tmp/config" XDG_STATE_HOME="$tmp/state" \
    XDG_BIN_HOME="$tmp/bin" TEST_HELPER_DIR="$tmp" LERP_ASSETS_DIR="$tmp/assets" \
    LERP_GREETER_ETC="$tmp/greeter-etc" GREETER_HYPR_LUA="$root/greeter/config/hyprland.lua" \
    lua "$tmp/regressions.lua"

echo "hypr-displays-lua: ok"
