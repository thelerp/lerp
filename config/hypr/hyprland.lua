-- Hyprland entry point:
--   1. conf.d/[0-8]*.lua (engine defaults; 99-local.lua explicitly excluded)
--   2. look.lua (active Look overrides, after 50-look-and-feel.lua)
--   3. lerp.lua (session binds, glass layer rules, watchdog)
--   4. lerp-apply.lua (canonical GUI JSON state on Frame 0, zero D-Bus)
--   5. conf.d/99-local.lua + preserved user block ALWAYS LAST (single execution)

local home = os.getenv("HOME") or ""
local config_home = os.getenv("XDG_CONFIG_HOME") or (home .. "/.config")
local hypr_dir = os.getenv("LERP_HYPR_CONFIG_DIR") or (config_home .. "/hypr")
local Paths = dofile(hypr_dir .. "/lerp-paths.lua")

require(hypr_dir .. "/conf.d/[0-8]*.lua")
pcall(require, hypr_dir .. "/look.lua")

local function read_file(path)
    local file = io.open(path, "r")
    if not file then return nil end
    local text = file:read("a") or ""
    file:close()
    return text
end

-- Recovery switch: LERP_TITLEBARS_DISABLE=1 or flag file turns window titlebars off.
local windows_disabled = os.getenv("LERP_TITLEBARS_DISABLE") == "1"
    or read_file(Paths.state("lerp-titlebars-disabled")) ~= nil

if not windows_disabled then
    hl.config({
        decoration = {
            lerp_titlebars = {
                enabled = true,
                always = true,
                height = 28,
                font_family = "Inter",
                font_size = 13,
                font_weight = 600,
                dark_text = "rgba(ffffffff)",
                light_text = "rgba(000000ff)",
            },
        },
    })
end

require(hypr_dir .. "/lerp.lua")

hl.bind("SUPER + SHIFT + W", hl.dsp.exec_cmd("sh '" .. Paths.bin("hypr-titlebars"):gsub("'", "'\\''") .. "'"))
hl.bind("SUPER + SHIFT + B", hl.dsp.global("lerp:bar-toggle"))

pcall(hl.unbind, "XF86PowerOff")
hl.bind("XF86PowerOff", function()
    local query = hl.global_shortcut_registered
    if query and query("lerp", "hardware-power-button") then
        hl.dispatch(hl.dsp.global("lerp:hardware-power-button"))
    else
        hl.dispatch(hl.dsp.exec_cmd("lerp-shell-ctl power-button"))
    end
end, { locked = true })

hl.config({
    xwayland = {
        force_zero_scaling = true,
    },
    cursor = {
        no_warps = true,
        no_hardware_cursors = Paths.is_vm and true or 2, -- software cursor in VMs; auto on bare metal
    },
    misc = {
        focus_on_activate = true,
        disable_hyprland_logo = true,
        disable_splash_rendering = true,
        force_default_wallpaper = 0,
        disable_hyprland_guiutils_check = true,
        enable_anr_dialog = false,
    },
})

-- Only hyprlerp exposes this key; keep lock recovery enabled in VMs too, and skip Liquid Glass in VMs.
local is_hyprlerp = hl.get_config("decoration.lerp_liquid.enabled") ~= nil
if is_hyprlerp then
    -- Safe on hyprlerp: dead-locker recovery only (live locks cannot be hijacked).
    hl.config({
        misc = { allow_session_lock_restore = true },
    })
end

local liquid = (not Paths.is_vm) and is_hyprlerp
if liquid then
    local liquid_cfg = {
        bezel_width = 36,
        dispersion = 0,
    }
    if hl.get_config("decoration.lerp_liquid.splay") ~= nil then
        liquid_cfg.splay = 0.55
    end
    hl.config({
        decoration = { lerp_liquid = liquid_cfg },
    })
end

local function glassLayerRule(rule)
    if liquid then rule.liquid = true end
    local ok = pcall(hl.layer_rule, rule)
    if not ok and rule.blur_input_region then
        rule.blur_input_region = nil
        hl.layer_rule(rule)
    end
end

glassLayerRule({ name = "lerp-dock", match = { namespace = "lerp-dock" }, blur = true, blur_variant = "liquid_clear", ignore_alpha = 0.21, blur_input_region = true, no_anim = true })
glassLayerRule({ name = "lerp-dock-tooltip", match = { namespace = "lerp-dock-tooltip" }, blur = true, ignore_alpha = 0.06, blur_input_region = true, no_anim = true })
glassLayerRule({ name = "lerp-spotlight", match = { namespace = "lerp-spotlight" }, blur = true, ignore_alpha = 0.09, blur_input_region = true, no_anim = true })
glassLayerRule({ name = "lerp-bar", match = { namespace = "lerp-bar" }, blur = true, ignore_alpha = 0.06, blur_input_region = true, no_anim = true })
glassLayerRule({ name = "lerp-desktop-menu", match = { namespace = "lerp-desktop-menu" }, blur = true, ignore_alpha = 0.06, blur_input_region = true, no_anim = true })
glassLayerRule({ name = "lerp-dock-menu", match = { namespace = "lerp-dock-menu" }, blur = true, ignore_alpha = 0.06, blur_input_region = true, no_anim = true })
glassLayerRule({ name = "lerp-osd", match = { namespace = "lerp-osd" }, blur = true, ignore_alpha = 0.05, no_anim = true })
glassLayerRule({ name = "lerp-switcher", match = { namespace = "lerp-switcher" }, blur = true, ignore_alpha = 0.12, blur_input_region = true, no_anim = true })
hl.layer_rule({ name = "lerp-overview", match = { namespace = "lerp-overview" }, no_anim = true })
glassLayerRule({ name = "lerp-wallpaper", match = { namespace = "lerp-wallpaper" }, blur = true, ignore_alpha = 0.10, blur_input_region = true, no_anim = true })
glassLayerRule({ name = "lerp-plugins", match = { namespace = "^lerp-plugin-(menu|overlay)-" }, blur = true, ignore_alpha = 0.06, blur_input_region = true, no_anim = true })

for _, name in ipairs({
    "lerp-desktop", "lerp-polkit", "lerp-globalshortcuts",
    "lerp-bar-bg", "lerp-bar-strip", "lerp-bar-dismiss",
    "lerp-desktop-dismiss", "lerp-dock-dismiss",
    "lerp-spotlight-dismiss", "lerp-switcher-dismiss", "lerp-wallpaper-dismiss",
    "lerp-plugin-dismiss",
    "lerp-screenshot", "lerp-screenshot-status", "lerp-dock-drag",
    "lerp-dialog", "lerp-visual-alert", "lerp-recovery", "selection", "hyprpicker",
}) do
    hl.layer_rule({ name = name, match = { namespace = name }, no_anim = true })
end

if not (liquid and pcall(hl.layer_rule, { name = "lerp-notif-bg", match = { namespace = "lerp-notif-bg" }, blur = true, blur_mask = 0.22, no_anim = true })) then
    hl.layer_rule({ name = "lerp-notif-bg", match = { namespace = "lerp-notif-bg" }, no_anim = true })
end

hl.bind("SUPER + comma", hl.dsp.global("lerp:settings"))

-- Emergency compositor-owned shell restart (works even if Quickshell is dead).
hl.bind("SUPER + CTRL + SHIFT + R", hl.dsp.exec_cmd(
    "sh '" .. Paths.bin("lerp-start"):gsub("'", "'\\''") .. "' --restart"
))

-- Compositor-side shell watchdog: if no shell layer or shortcut is present for
-- two consecutive 6-second ticks, nudge lerp-start / lerp-shell.service back up.
if type(hl.timer) == "function" then
    local missing_ticks = 0
    local shell_namespaces = {
        ["lerp-bar"] = true,
        ["lerp-bar-bg"] = true,
        ["lerp-bar-strip"] = true,
        ["lerp-dock"] = true,
        ["lerp-recovery"] = true,
        ["lerp-restart-cover"] = true,
        ["lerp-lock"] = true,
    }
    local function shell_alive()
        if type(hl.global_shortcut_registered) == "function" then
            local ok, reg = pcall(hl.global_shortcut_registered, "lerp", "spotlight")
            if ok and reg then return true end
        end
        if type(hl.get_layers) == "function" then
            local ok, layers = pcall(hl.get_layers)
            if ok and type(layers) == "table" then
                for _, l in ipairs(layers) do
                    local ns = l and l.namespace
                    if ns and shell_namespaces[ns] then return true end
                end
            end
        end
        return false
    end
    hl.timer(function()
        if shell_alive() then
            missing_ticks = 0
            return
        end
        missing_ticks = missing_ticks + 1
        if missing_ticks >= 2 then
            missing_ticks = 0
            hl.exec_cmd("sh '" .. Paths.bin("lerp-start"):gsub("'", "'\\''") .. "'")
        end
    end, { timeout = 6000, type = "repeat" })
end

-- Canonical GUI settings, shortcuts, and displays applied synchronously on Frame 0
-- via built-in glaze JSON (`hl.json.decode`), before user overrides so 99-local.lua wins.
local LerpApply = dofile(hypr_dir .. "/lerp-apply.lua")
if type(LerpApply) == "table" and type(LerpApply.boot) == "function" then
    pcall(LerpApply.boot)
end
if type(LerpApply) == "table" and type(LerpApply.track_user_monitors) == "function" then
    pcall(LerpApply.track_user_monitors)
end

-- Power-user overrides ALWAYS LAST (single execution, never edited by GUI).
pcall(require, hypr_dir .. "/conf.d/99-local.lua")

-- >>> Lerp user block >>>
-- Runs last and survives installer updates. Keep machine overrides here or in conf.d/99-local.lua.
-- hl.monitor({ output = "desc:Vendor Model Serial", mode = "2560x1440@144", position = "0x0", scale = 1 })
-- hl.bind("SUPER + F12", hl.dsp.exec_cmd("kitty"))
-- <<< Lerp user block <<<
