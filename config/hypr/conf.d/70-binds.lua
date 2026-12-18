-- Applications, windows, focus and workspaces. Shell bindings are in lerp.lua.

local home = os.getenv("HOME") or ""
local config_home = os.getenv("XDG_CONFIG_HOME") or (home .. "/.config")
local hypr_dir = os.getenv("LERP_HYPR_CONFIG_DIR") or (config_home .. "/hypr")
local Paths = dofile(hypr_dir .. "/lerp-paths.lua")

-- Wraps a POSIX sh script for exec. The scripts below contain no single quotes.
local function sh(script)
    return "sh -c '" .. script .. "'"
end

-- First installed terminal wins; $LERP_TERMINAL is tried first.
local terminal = [[for t in ${LERP_TERMINAL:-} ghostty kgx kitty foot alacritty wezterm konsole; do
    [ -n "$t" ] && command -v "$t" >/dev/null 2>&1 && exec "$t"
done]]

local browser = [[for b in zen-browser zen firefox chromium google-chrome-stable brave; do
    command -v "$b" >/dev/null 2>&1 && exec "$b"
done]]

hl.bind("SUPER + W", hl.dsp.window.close())
hl.bind("SUPER + Q", hl.dsp.window.close())
hl.bind("SUPER + Return", hl.dsp.exec_cmd(sh(terminal)))

hl.bind("SUPER + T", hl.dsp.exec_cmd("hyprctl eval 'hl.lerp.decor.toggle_workspace_mode()'"))
hl.bind("SUPER + CTRL + T", hl.dsp.window.float({ action = "toggle" }))

hl.bind("SUPER + E", hl.dsp.exec_cmd(sh('xdg-open "$HOME"')))
hl.bind("SUPER + J", hl.dsp.layout("togglesplit"))
hl.bind("SUPER + H", hl.dsp.exec_cmd("bash -lc '" .. Paths.bin("nvim-help"):gsub("'", "'\\''") .. "'"))
hl.bind("SUPER + B", hl.dsp.exec_cmd(sh(browser)))

-- Floating: Up maximizes, Left/Right split halves, Down restores then minimizes.
-- Tiling: SUPER + arrows move focus, SUPER + SHIFT + arrows move window placement.
for _, dir in ipairs({ "left", "right", "up", "down" }) do
    if hl.dsp.window.snap then
        hl.bind("SUPER + " .. dir, hl.dsp.window.snap({ edge = dir }))
        hl.bind("SUPER + ALT + " .. dir, hl.dsp.focus({ direction = dir }))
    else
        hl.bind("SUPER + " .. dir, hl.dsp.focus({ direction = dir }))
    end
    hl.bind("SUPER + SHIFT + " .. dir, hl.dsp.window.move({ direction = dir }))
end

for i = 1, 10 do
    hl.bind("SUPER + " .. tostring(i % 10), hl.dsp.focus({ workspace = i }))
end

for i = 1, 10 do
    hl.bind("SUPER + SHIFT + " .. tostring(i % 10), hl.dsp.window.move({ workspace = i }))
end

hl.bind("SUPER + S", hl.dsp.workspace.toggle_special("magic"))
hl.bind("SUPER + SHIFT + S", hl.dsp.window.move({ workspace = "special:magic" }))

-- Wheel steps to the next or previous existing workspace on this monitor.
hl.bind("SUPER + mouse_down", hl.dsp.focus({ workspace = "e+1" }))
hl.bind("SUPER + mouse_up", hl.dsp.focus({ workspace = "e-1" }))

hl.bind("SUPER + mouse:272", hl.dsp.window.drag(), { mouse = true })
hl.bind("SUPER + mouse:273", hl.dsp.window.resize(), { mouse = true })
