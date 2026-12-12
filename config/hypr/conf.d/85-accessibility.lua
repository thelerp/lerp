-- Applies persisted accessibility state written by Lerp Settings (lerp/a11y.env).

local home = os.getenv("HOME") or ""
local config_home = os.getenv("XDG_CONFIG_HOME") or (home .. "/.config")
local hypr_dir = os.getenv("LERP_HYPR_CONFIG_DIR") or (config_home .. "/hypr")
local Paths = dofile(hypr_dir .. "/lerp-paths.lua")

local state = {}
local f = io.open(Paths.state("lerp/a11y.env"), "r")
if f then
    for line in f:lines() do
        local k, v = line:match("^([A-Za-z0-9_]+)=(.*)$")
        if k then state[k] = v end
    end
    f:close()
end

local assets_dir = Paths.assets_dir()
-- The invert hotkey (shortcuts.lua) looks the directory up again on every press.
_G.lerp_assets_dir = Paths.assets_dir

if state.invert == "1" then
    local shader = assets_dir .. (state.invert_mode == "classic" and "/a11y-invert.glsl" or "/a11y-invert-smart.glsl")
    local sf = io.open(shader, "r")
    if sf then
        sf:close()
        hl.config({ decoration = { screen_shader = shader } })
    end
end

if state.show_borders == "1" then
    hl.config({
        general = {
            border_size = 2,
            ["col.active_border"] = "rgba(ffffffcc)",
            ["col.inactive_border"] = "rgba(ffffff55)",
        }
    })
end

if state.zoom_rigid == "1" then
    hl.config({ cursor = { zoom_rigid = true } })
end

local function zoom_toggle()
    local cur = tonumber(hl.get_config("cursor.zoom_factor")) or 1.0
    hl.config({ cursor = { zoom_factor = cur > 1.05 and 1.0 or 2.0 } })
end

local function zoom_step(delta)
    local cur = tonumber(hl.get_config("cursor.zoom_factor")) or 1.0
    local next_zoom = math.max(1.0, math.min(8.0, cur + delta))
    hl.config({ cursor = { zoom_factor = next_zoom } })
end

if state.zoom_kbd == "1" then
    hl.bind("ALT + SUPER + 8", zoom_toggle)
    hl.bind("ALT + SUPER + equal", function() zoom_step(0.5) end)
    hl.bind("ALT + SUPER + minus", function() zoom_step(-0.5) end)
end

if state.zoom_scroll == "1" then
    local mod = state.zoom_mod
    if mod ~= "CTRL" and mod ~= "ALT" and mod ~= "SUPER" then mod = "CTRL" end
    hl.bind(mod .. " + mouse_up", function() zoom_step(0.25) end)
    hl.bind(mod .. " + mouse_down", function() zoom_step(-0.25) end)
end
