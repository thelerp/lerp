#!/bin/sh
# Behavioural test for displays.json loading in config/hypr/hyprland.lua.
set -eu

root=$(CDPATH='' cd -- "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/lerp-hypr-displays.XXXXXX")
trap 'rm -rf "$tmp"' EXIT INT TERM
command -v lua >/dev/null 2>&1 || { echo "hypr-displays-lua: skipped (no lua)"; exit 0; }
command -v python3 >/dev/null 2>&1 || { echo "hypr-displays-lua: skipped (no python3)"; exit 0; }

mkdir -p "$tmp/config/hypr/conf.d" "$tmp/config/lerp" "$tmp/state/lerp" "$tmp/bin" "$tmp/home"
cp "$root/config/hypr/hyprland.lua" "$tmp/config/hypr/hyprland.lua"
cp "$root/config/hypr/lerp-paths.lua" "$tmp/config/hypr/lerp-paths.lua"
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
        local dir = mod:gsub("/%*%.lua$", "")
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

hl = {
    dsp = {
        exec_cmd = function(s) return { kind = "exec", value = s } end,
        global = function(s) return { kind = "global", value = s } end,
    },
    version = function() return "0.57.0" end,
    get_loaded_plugins = function() return {} end,
    get_config = function() return nil end,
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
    print(string.format("%s\t%s\t%s\t%s",
        tostring(c.output or ""), tostring(c.mode or ""),
        tostring(c.position or ""), tostring(c.scale or "")))
end
LUA

run_case() {
    HOME="$tmp/home" XDG_CONFIG_HOME="$tmp/config" XDG_STATE_HOME="$tmp/state" \
        XDG_BIN_HOME="$tmp/bin" TEST_HELPER_DIR="$tmp" \
        lua "$tmp/harness.lua" "$tmp/config/hypr/hyprland.lua"
}

fail() { printf 'hypr-displays-lua: FAIL: %s\n' "$1" >&2; exit 1; }

# 1. Missing displays.json leaves only the wildcard 00-monitors.lua rule
#    (preferred/1 on VMs such as CI runners, highres/auto on bare metal).
if lua -e "local p = dofile('$tmp/config/hypr/lerp-paths.lua'); os.exit(p.is_vm and 0 or 1)"; then
    default_rule=$(printf '\tpreferred\tauto\t1')
else
    default_rule=$(printf '\thighres\tauto\tauto')
fi
out=$(run_case)
[ "$out" = "$default_rule" ] || fail "missing displays.json produced unexpected rules: $out"

# 2. Valid displays.json in XDG_STATE_HOME applies saved outputs (fractional scale, keywords, fallbacks) and rejects invalid/current modes.
cat >"$tmp/state/lerp/displays.json" <<'JSON'
{
  "primary": "DP-1",
  "modes": {
    "DP-1": "2560x1440@143.9Hz",
    "DP-2": " preferred ",
    "DP-3": "current",
    "DP-4": "1920x1080@60",
    "DP-5": "not-a-mode",
    "DP-6": "1920x1080@60.00"
  },
  "geometry": {
    "DP-1": { "pos": "1920x0", "scale": 1.6 },
    "DP-4": { "pos": "bad-pos", "scale": 0 },
    "DP-6": { "pos": "-1920x-100", "scale": 1.25 }
  }
}
JSON

out=$(run_case)
expected=$(printf '%s\nDP-1\t2560x1440@143.90\t1920x0\t1.6\nDP-2\tpreferred\tauto\t1\nDP-4\t1920x1080@60.00\tauto\t1\nDP-6\t1920x1080@60.00\t-1920x-100\t1.25' "$default_rule")
[ "$out" = "$expected" ] || fail "valid state displays.json mismatch:
expected:
$expected
got:
$out"

# 2b. XDG_CONFIG_HOME/lerp/displays.json is ignored (only XDG_STATE_HOME is read).
cat >"$tmp/config/lerp/displays.json" <<'JSON'
{
  "modes": { "HDMI-A-1": "1280x720@60" },
  "geometry": { "HDMI-A-1": { "pos": "0x0", "scale": 1 } }
}
JSON
out=$(run_case)
[ "$out" = "$expected" ] || fail "state displays.json was affected by config displays.json: $out"

rm -f "$tmp/state/lerp/displays.json"
out=$(run_case)
[ "$out" = "$default_rule" ] || fail "config displays.json was unexpectedly loaded: $out"
rm -f "$tmp/config/lerp/displays.json"

# 3. Corrupt JSON or non-object JSON must never break hyprland.lua.
for bad_json in '{ broken' '[]' 'null' '42' ''; do
    printf '%s' "$bad_json" >"$tmp/state/lerp/displays.json"
    out=$(run_case)
    [ "$out" = "$default_rule" ] || fail "bad JSON ($bad_json) produced unexpected rules: $out"
done

# 4. Absent hl.json degrades cleanly without error.
cat >"$tmp/state/lerp/displays.json" <<'JSON'
{
  "modes": { "DP-1": "2560x1440@144.00" },
  "geometry": { "DP-1": { "pos": "0x0", "scale": 1.6 } }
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

echo "hypr-displays-lua: ok"
