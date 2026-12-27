-- Unified Cold-Boot (t = 0) & Live Delta-Only Compositor Applier for Lerp.
-- Zero D-Bus dependencies: reads canonical JSON directly via built-in glaze
-- (`hl.json.decode`) on Frame 0, and receives inline delta-only JSON payloads
-- from `lerp-settingsd` over Socket1 `eval _G.lerp_apply.patch(domain, [=[...]=])`.

local home = os.getenv("HOME") or ""
local config_home = os.getenv("XDG_CONFIG_HOME") or (home .. "/.config")
local hypr_dir = os.getenv("LERP_HYPR_CONFIG_DIR") or (config_home .. "/hypr")
local Paths = dofile(hypr_dir .. "/lerp-paths.lua")

local M = {}
_G.lerp_apply = M
_G._lerp_glass_state = _G._lerp_glass_state or {}
_G._lerp_gesture_state = _G._lerp_gesture_state or {}
_G._lerp_a11y_zoom_binds = _G._lerp_a11y_zoom_binds or {}
_G._lerp_active_shortcuts = _G._lerp_active_shortcuts or {}
_G._lerp_system_ws_state = _G._lerp_system_ws_state or {
    fixedWorkspaces = false,
    workspaceCount = 4,
    workspacesPrimaryOnly = false,
}
_G._lerp_fixed_ws_rules = _G._lerp_fixed_ws_rules or {}

local function read_file(path)
    local f = io.open(path, "r")
    if not f then return nil end
    local text = f:read("a")
    f:close()
    return text
end

local function read_json(path)
    if not (hl.json and hl.json.decode) then return nil end
    local text = read_file(path)
    if not text or text == "" then return nil end
    local ok, data = pcall(hl.json.decode, text)
    if ok and type(data) == "table" then return data end
    return nil
end

local function is_hyprlerp()
    return hl.get_config and hl.get_config("decoration.lerp_liquid.enabled") ~= nil
end

local function titlebars_recovery_disabled()
    return os.getenv("LERP_TITLEBARS_DISABLE") == "1"
        or read_file(Paths.state("lerp-titlebars-disabled")) ~= nil
        or read_file(Paths.state("lerp/titlebars-disabled")) ~= nil
end

-- Appearance, glass, and titlebars

local function hex_to_hypr_rgba(raw)
    if type(raw) ~= "string" then return nil end
    local s = raw:match("^%s*(.-)%s*$"):gsub("^#", "")
    if #s == 6 and s:match("^%x+$") then
        return "rgba(" .. s:lower() .. "ff)"
    end
    if #s == 8 and s:match("^%x+$") then
        return "rgba(" .. s:lower() .. ")"
    end
    return nil
end

local function apply_glass(glass, dark_mode)
    if type(glass) ~= "table" then return end
    if Paths.is_vm then return end

    local st = _G._lerp_glass_state
    for k, v in pairs(glass) do
        st[k] = v
    end
    if dark_mode ~= nil then
        st.darkMode = (dark_mode == true)
    end

    local blur_cfg = {}
    local liquid_cfg = {}
    local has_blur = false
    local has_liquid = false

    if glass.blurEnabled ~= nil or glass.enabled ~= nil then
        blur_cfg.enabled = (st.enabled ~= false) and (st.blurEnabled ~= false)
        has_blur = true
    end
    if type(glass.blur) == "number" then
        local sz = math.max(1, math.min(20, math.floor(glass.blur + 0.5)))
        blur_cfg.size = sz
        blur_cfg.passes = math.max(1, math.min(4, math.floor(sz / 2) + 1))
        has_blur = true
    end

    if is_hyprlerp() then
        if glass.enabled ~= nil or glass.blurEnabled ~= nil or glass.style ~= nil or glass.reduceTransparency ~= nil then
            local mat_on = (st.enabled ~= false) and (st.blurEnabled ~= false)
            local is_liquid = mat_on and (st.reduceTransparency ~= true) and (st.style ~= "frost")
            liquid_cfg.enabled = mat_on
            liquid_cfg.strength = is_liquid and 1.0 or 0.0
            has_liquid = true
        end
        if type(glass.liquid) == "number" then
            liquid_cfg.thickness = math.max(0.0, math.min(64.0, 24.0 * 1.6 * glass.liquid))
            has_liquid = true
        end
        if type(glass.opacity) == "number" then
            liquid_cfg.tint = math.max(0.0, math.min(1.0, glass.opacity))
            has_liquid = true
        end
        if type(glass.rim) == "number" then
            liquid_cfg.rim = math.max(0.0, math.min(2.0, glass.rim))
            has_liquid = true
        end
        if type(glass.blur) == "number" then
            liquid_cfg.blur = math.max(0.0, math.min(100.0, glass.blur))
            has_liquid = true
        end
        if type(glass.grain) == "number" then
            liquid_cfg.grain = math.max(0.0, math.min(0.5, 0.2 * glass.grain))
            has_liquid = true
        end
        if dark_mode ~= nil then
            liquid_cfg.dark = (dark_mode == true)
            has_liquid = true
        end
        if dark_mode ~= nil or glass.tintColor ~= nil or glass.opacity ~= nil then
            local dark = (st.darkMode ~= false)
            local custom = (type(st.tintColor) == "string" and st.tintColor ~= "" and st.tintColor ~= "auto")
                and hex_to_hypr_rgba(st.tintColor) or nil
            liquid_cfg.tint_color = custom or (dark and "rgba(1b1d21ff)" or "rgba(f7f8faff)")
            has_liquid = true
        end
    end

    local deco = {}
    if has_blur then deco.blur = blur_cfg end
    if has_liquid then deco.lerp_liquid = liquid_cfg end
    if has_blur or has_liquid then
        pcall(hl.config, { decoration = deco })
    end
end

local function apply_titlebars(app, tb)
    if titlebars_recovery_disabled() then return end

    local tb_cfg = {}
    local has_tb = false

    if type(app) == "table" then
        if type(app.fontFamily) == "string" and app.fontFamily ~= "" then
            tb_cfg.font_family = app.fontFamily
            has_tb = true
        end
        if app.darkMode ~= nil then
            local dark = (app.darkMode == true)
            tb_cfg.bar_color = dark and "rgba(1c1c1cff)" or "rgba(f5f5f5ff)"
            has_tb = true
        end
        if type(app.trafficLights) == "string" then
            if hl.get_config and hl.get_config("decoration.lerp_titlebars.buttons_style") ~= nil then
                tb_cfg.buttons_style = (app.trafficLights == "flat") and 1 or 0
                has_tb = true
            end
        end
    end

    if has_tb then
        pcall(hl.config, { decoration = { lerp_titlebars = tb_cfg } })
    end

    if type(tb) == "table" and hl.lerp and hl.lerp.decor then
        local function join_csv(val)
            if type(val) == "string" then return val end
            if type(val) ~= "table" then return nil end
            local parts = {}
            for _, item in ipairs(val) do
                if type(item) == "string" and item ~= "" then
                    parts[#parts + 1] = item
                end
            end
            return table.concat(parts, ",")
        end
        local hidden_csv = join_csv(tb.hidden)
        if hidden_csv ~= nil and type(hl.lerp.decor.hidden_for) == "function" then
            pcall(hl.lerp.decor.hidden_for, hidden_csv)
        end
        local forced_csv = join_csv(tb.forced)
        if forced_csv ~= nil and type(hl.lerp.decor.forced_for) == "function" then
            pcall(hl.lerp.decor.forced_for, forced_csv)
        end
    end
end

function M.apply_appearance(delta)
    if type(delta) ~= "table" then return end
    local app = delta.appearance
    local glass = delta.glass
    local tb = delta.titlebars
    local dark = nil
    if type(app) == "table" then
        dark = app.darkMode
    end

    if type(glass) == "table" or dark ~= nil then
        apply_glass(glass or {}, dark)
    end
    if type(app) == "table" or type(tb) == "table" then
        apply_titlebars(app, tb)
    end
end

-- Input, window placement, and accessibility

local function apply_input(inp)
    if type(inp) ~= "table" then return end

    local cfg = {}
    local tp = {}
    local gest = {}
    local has_cfg, has_tp, has_gest = false, false, false

    if type(inp.kbLayout) == "string" and inp.kbLayout ~= "" then cfg.kb_layout = inp.kbLayout; has_cfg = true end
    if type(inp.kbOptions) == "string" then cfg.kb_options = inp.kbOptions; has_cfg = true end
    if type(inp.kbRepeatRate) == "number" then cfg.repeat_rate = math.floor(inp.kbRepeatRate + 0.5); has_cfg = true end
    if type(inp.kbRepeatDelay) == "number" then cfg.repeat_delay = math.floor(inp.kbRepeatDelay + 0.5); has_cfg = true end
    if type(inp.mouseSens) == "number" then cfg.sensitivity = inp.mouseSens; has_cfg = true end
    if inp.mouseNatural ~= nil then cfg.natural_scroll = (inp.mouseNatural == true); has_cfg = true end
    if inp.mouseLeftHanded ~= nil then cfg.left_handed = (inp.mouseLeftHanded == true); has_cfg = true end
    if type(inp.mouseAccelProfile) == "string" then cfg.accel_profile = (inp.mouseAccelProfile == "adaptive") and "adaptive" or "flat"; has_cfg = true end
    if inp.followMouse ~= nil then cfg.follow_mouse = (inp.followMouse == true) and 1 or 2; has_cfg = true end

    if inp.tpNatural ~= nil then tp.natural_scroll = (inp.tpNatural == true); has_tp = true end
    if inp.tpTap ~= nil then tp.tap_to_click = (inp.tpTap == true); has_tp = true end
    if inp.tpDwt ~= nil then tp.disable_while_typing = (inp.tpDwt == true); has_tp = true end
    if type(inp.tpScroll) == "number" then tp.scroll_factor = inp.tpScroll; has_tp = true end
    if inp.tpClickfinger ~= nil then tp.clickfinger_behavior = (inp.tpClickfinger == true); has_tp = true end
    if inp.tpTapAndDrag ~= nil then tp.tap_and_drag = (inp.tpTapAndDrag == true); has_tp = true end
    if type(inp.tpDragLock) == "number" then tp.drag_lock = math.floor(inp.tpDragLock + 0.5); has_tp = true end
    if inp.tpThreeFingerDrag ~= nil then tp.drag_3fg = (inp.tpThreeFingerDrag == true) and 1 or 0; has_tp = true end
    if inp.tpDisableOnMouse ~= nil and hl.get_config
       and hl.get_config("input.touchpad.disable_on_external_mouse") ~= nil then
        tp.disable_on_external_mouse = (inp.tpDisableOnMouse == true)
        has_tp = true
    end

    if type(inp.tpSwipeDistance) == "number" then gest.workspace_swipe_distance = math.floor(inp.tpSwipeDistance + 0.5); has_gest = true end
    if inp.tpSwipeInvert ~= nil then gest.workspace_swipe_invert = (inp.tpSwipeInvert == true); has_gest = true end

    local root = {}
    if has_tp then cfg.touchpad = tp; has_cfg = true end
    if has_cfg then root.input = cfg end
    if has_gest then root.gestures = gest end
    if has_cfg or has_gest then
        pcall(hl.config, root)
    end

    -- Merge gesture toggles into shadow table so single-key deltas preserve sibling toggles.
    local gmap = {
        tpThreeFingerDrag = "three_finger_drag",
        tpGestureSpaces = "spaces",
        tpGestureMissionControl = "mission_control",
        tpGestureAppExpose = "app_expose",
        tpGestureSwitcher = "switcher",
        tpGestureVolume = "volume",
        tpGestureAppsGrid = "apps_grid",
        tpGestureShowDesktop = "show_desktop",
        tpGestureNotifications = "notifications",
    }
    local gest_changed = false
    for k, target in pairs(gmap) do
        if inp[k] ~= nil then
            _G._lerp_gesture_state[target] = (inp[k] == true)
            gest_changed = true
        end
    end
    if type(inp.tpThreeFingerTap) == "string" then
        local mode = (inp.tpThreeFingerTap == "spotlight" or inp.tpThreeFingerTap == "off")
            and inp.tpThreeFingerTap or "middle"
        _G._lerp_gesture_state.three_finger_tap = mode
        gest_changed = true
    end
    if gest_changed and type(_G.lerp_apply_gestures) == "function" then
        pcall(_G.lerp_apply_gestures, _G._lerp_gesture_state)
    end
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

local function apply_accessibility(a11y)
    if type(a11y) ~= "table" then return end
    local assets_dir = Paths.assets_dir()
    _G.lerp_assets_dir = Paths.assets_dir

    _G._lerp_a11y_state = _G._lerp_a11y_state or {
        invert = false,
        invertMode = "smart",
        zoomKbd = false,
        zoomScroll = false,
        zoomMod = "CTRL",
    }

    if a11y.invert ~= nil or a11y.invertMode ~= nil then
        if a11y.invert ~= nil then
            _G._lerp_a11y_state.invert = (a11y.invert == true)
        end
        if type(a11y.invertMode) == "string" and a11y.invertMode ~= "" then
            _G._lerp_a11y_state.invertMode = a11y.invertMode
        end

        if _G._lerp_a11y_state.invert == true then
            local mode = _G._lerp_a11y_state.invertMode
            local shader = assets_dir .. ((mode == "all" or mode == "classic")
                and "/a11y-invert.glsl" or "/a11y-invert-smart.glsl")
            local sf = io.open(shader, "r")
            if sf then
                sf:close()
                pcall(hl.config, { decoration = { screen_shader = shader } })
            end
        elseif a11y.invert == false then
            local cur = (type(hl.get_config) == "function")
                and tostring(hl.get_config("decoration.screen_shader") or "")
                or ""
            if cur:match("a11y%-invert%-smart%.glsl$") or cur:match("a11y%-invert%.glsl$") then
                pcall(hl.config, { decoration = { screen_shader = "" } })
            end
        end
    end

    if a11y.showBorders ~= nil then
        if a11y.showBorders == true then
            pcall(hl.config, {
                general = {
                    border_size = 2,
                    ["col.active_border"] = "rgba(ffffffcc)",
                    ["col.inactive_border"] = "rgba(ffffff55)",
                },
            })
        else
            pcall(hl.config, {
                general = {
                    border_size = 1,
                    ["col.active_border"] = "rgba(ffffff2a)",
                    ["col.inactive_border"] = "rgba(ffffff1c)",
                },
            })
        end
    end

    if a11y.zoomRigid ~= nil then
        pcall(hl.config, { cursor = { zoom_rigid = (a11y.zoomRigid == true) } })
    end

    if a11y.zoomKbd ~= nil or a11y.zoomScroll ~= nil or a11y.zoomMod ~= nil then
        -- Merge into persistent shadow state so single-key deltas (e.g. zoomMod only)
        -- never wipe sibling zoom keybindings.
        if a11y.zoomKbd ~= nil then _G._lerp_a11y_state.zoomKbd = (a11y.zoomKbd == true) end
        if a11y.zoomScroll ~= nil then _G._lerp_a11y_state.zoomScroll = (a11y.zoomScroll == true) end
        if type(a11y.zoomMod) == "string" and a11y.zoomMod ~= "" then
            _G._lerp_a11y_state.zoomMod = a11y.zoomMod
        end

        for _, chord in ipairs(_G._lerp_a11y_zoom_binds) do
            pcall(hl.unbind, chord)
        end
        _G._lerp_a11y_zoom_binds = {}

        if _G._lerp_a11y_state.zoomKbd == true then
            local chords = {
                { "ALT + SUPER + 8", zoom_toggle },
                { "ALT + SUPER + equal", function() zoom_step(0.5) end },
                { "ALT + SUPER + minus", function() zoom_step(-0.5) end },
            }
            for _, row in ipairs(chords) do
                pcall(hl.bind, row[1], row[2])
                _G._lerp_a11y_zoom_binds[#_G._lerp_a11y_zoom_binds + 1] = row[1]
            end
        end

        if _G._lerp_a11y_state.zoomScroll == true then
            local mod = _G._lerp_a11y_state.zoomMod
            if mod ~= "CTRL" and mod ~= "ALT" and mod ~= "SUPER" and mod ~= "SHIFT" then
                mod = "CTRL"
            end
            local up = mod .. " + mouse_up"
            local dn = mod .. " + mouse_down"
            pcall(hl.bind, up, function() zoom_step(0.25) end)
            pcall(hl.bind, dn, function() zoom_step(-0.25) end)
            _G._lerp_a11y_zoom_binds[#_G._lerp_a11y_zoom_binds + 1] = up
            _G._lerp_a11y_zoom_binds[#_G._lerp_a11y_zoom_binds + 1] = dn
        end
    end
end

local function resolve_primary_monitor_name()
    local query_fn = (type(hl.get_monitors) == "function" and hl.get_monitors)
                  or (type(hl.monitors) == "function" and hl.monitors)
                  or nil
    if not query_fn then return nil end
    local ok_m, mons = pcall(query_fn)
    if not ok_m or type(mons) ~= "table" or #mons == 0 then
        return nil
    end

    local fallback = nil
    for _, m in ipairs(mons) do
        if type(m) == "table" or type(m) == "userdata" then
            local ok_n, name = pcall(function() return m.name end)
            local ok_e, enabled = pcall(function() return m.enabled end)
            local ok_x, mx = pcall(function() return m.x end)
            local ok_y, my = pcall(function() return m.y end)
            if ok_n and type(name) == "string" and name ~= "" and name ~= "FALLBACK"
               and (not ok_e or enabled ~= false) then
                if not fallback then fallback = name end
                if ok_x and ok_y and mx == 0 and my == 0 then
                    return name
                end
            end
        end
    end
    return fallback
end

local function apply_fixed_workspaces()
    local st = _G._lerp_system_ws_state
    local fixed = (st.fixedWorkspaces == true)

    if hl.get_config == nil or hl.get_config("gestures.workspace_swipe_create_new") ~= nil then
        pcall(hl.config, {
            gestures = {
                workspace_swipe_create_new = not fixed,
            },
        })
    end

    for _, rule in ipairs(_G._lerp_fixed_ws_rules) do
        if rule ~= nil then
            pcall(function()
                if type(rule.set_enabled) == "function" then
                    rule:set_enabled(false)
                end
            end)
        end
    end
    _G._lerp_fixed_ws_rules = {}

    if not fixed or type(hl.workspace_rule) ~= "function" then
        return
    end

    local count = math.max(1, math.min(10, math.floor((tonumber(st.workspaceCount) or 4) + 0.5)))
    local primary_mon = (st.workspacesPrimaryOnly == true) and resolve_primary_monitor_name() or nil
    for i = 1, count do
        local spec = {
            workspace = tostring(i),
            persistent = true,
        }
        if primary_mon then
            spec.monitor = primary_mon
        end
        local ok_r, rule = pcall(hl.workspace_rule, spec)
        if ok_r and rule ~= nil then
            _G._lerp_fixed_ws_rules[#_G._lerp_fixed_ws_rules + 1] = rule
        end
    end
end

M.apply_fixed_workspaces = apply_fixed_workspaces

local function apply_system(sys)
    if type(sys) ~= "table" then return end

    local gen = {}
    local has_gen = false

    if sys.centerNewWindows ~= nil then
        if hl.get_config and hl.get_config("general.floating_placement") ~= nil then
            gen.floating_placement = sys.centerNewWindows and "center" or "smart"
            has_gen = true
        end
    end

    if sys.edgeTiling ~= nil then
        if hl.get_config == nil or hl.get_config("general.floating_edge_tiling") ~= nil then
            gen.floating_edge_tiling = (sys.edgeTiling == true)
            has_gen = true
        end
    end

    if has_gen then
        pcall(hl.config, { general = gen })
    end

    local ws_changed = false
    if sys.fixedWorkspaces ~= nil then
        _G._lerp_system_ws_state.fixedWorkspaces = (sys.fixedWorkspaces == true)
        ws_changed = true
    end
    if type(sys.workspaceCount) == "number" then
        _G._lerp_system_ws_state.workspaceCount = math.max(1, math.min(10, math.floor(sys.workspaceCount + 0.5)))
        ws_changed = true
    end
    if sys.workspacesPrimaryOnly ~= nil then
        _G._lerp_system_ws_state.workspacesPrimaryOnly = (sys.workspacesPrimaryOnly == true)
        ws_changed = true
    end
    if ws_changed then
        apply_fixed_workspaces()
    end
end

function M.apply_settings(delta)
    if type(delta) ~= "table" then return end
    if type(delta.input) == "table" then
        apply_input(delta.input)
    end
    if type(delta.accessibility) == "table" then
        apply_accessibility(delta.accessibility)
    end
    if type(delta.system) == "table" then
        apply_system(delta.system)
    end
end

-- Shortcuts (builtin registry)

local function sh_wrap(script)
    return "sh -c '" .. script .. "'"
end

local TERMINAL_CMD = sh_wrap([[for t in ${LERP_TERMINAL:-} ghostty kgx kitty foot alacritty wezterm konsole; do
    [ -n "$t" ] && command -v "$t" >/dev/null 2>&1 && exec "$t"
done]])

local BROWSER_CMD = sh_wrap([[for b in zen-browser zen firefox chromium google-chrome-stable brave; do
    command -v "$b" >/dev/null 2>&1 && exec "$b"
done]])

local BUILTIN_ACTIONS = {
    -- Canonical ShortcutsBridge dotted IDs
    ["win.menubar"]        = { default = "SUPER + SHIFT + B",      dsp = function() return hl.dsp.global("lerp:bar-toggle") end },
    ["win.titlebars"]      = { default = "SUPER + SHIFT + W",      dsp = function() return hl.dsp.exec_cmd(sh_wrap('sh "${XDG_BIN_HOME:-$HOME/.local/bin}/hypr-titlebars"')) end },
    ["shell.wallpapers"]   = { default = "CTRL + ALT + W",         dsp = function() return hl.dsp.global("lerp:wallpapers") end },
    ["disp.bright_down"]   = { default = "XF86MonBrightnessDown",  dsp = function() return hl.dsp.global("lerp:hardware-brightness-down") end },
    ["disp.bright_up"]     = { default = "XF86MonBrightnessUp",    dsp = function() return hl.dsp.global("lerp:hardware-brightness-up") end },
    ["shell.switcher_next"]= { default = "ALT + TAB",              dsp = function() return hl.dsp.global("lerp:switcher-next") end },
    ["shell.switcher_prev"]= { default = "ALT + SHIFT + TAB",      dsp = function() return hl.dsp.global("lerp:switcher-prev") end },
    ["ws.1"]               = { default = "SUPER + 1",              dsp = function() return hl.dsp.focus({ workspace = 1 }) end },
    ["ws.2"]               = { default = "SUPER + 2",              dsp = function() return hl.dsp.focus({ workspace = 2 }) end },
    ["ws.3"]               = { default = "SUPER + 3",              dsp = function() return hl.dsp.focus({ workspace = 3 }) end },
    ["ws.4"]               = { default = "SUPER + 4",              dsp = function() return hl.dsp.focus({ workspace = 4 }) end },
    ["ws.5"]               = { default = "SUPER + 5",              dsp = function() return hl.dsp.focus({ workspace = 5 }) end },
    ["ws.special"]         = { default = "SUPER + S",              dsp = function() return hl.dsp.workspace.toggle_special("magic") end },
    ["ws.move_special"]    = { default = "SUPER + SHIFT + S",      dsp = function() return hl.dsp.window.move({ workspace = "special:magic" }) end },
    ["win.close"]          = { default = "SUPER + W",              dsp = function() return hl.dsp.window.close() end },
    ["win.close_alt"]      = { default = "SUPER + Q",              dsp = function() return hl.dsp.window.close() end },
    ["win.float"]          = { default = "SUPER + CTRL + T",       dsp = function() return hl.dsp.window.float({ action = "toggle" }) end },
    ["win.workspace_mode"] = { default = "SUPER + T",              dsp = function() return hl.dsp.workspace.layout({ toggle = "dwindle" }) end },
    ["win.split"]          = { default = "SUPER + J",              dsp = function() return hl.dsp.layout("togglesplit") end },
    ["app.terminal"]       = { default = "SUPER + Return",         dsp = function() return hl.dsp.exec_cmd(TERMINAL_CMD) end },
    ["app.files"]          = { default = "SUPER + E",              dsp = function() return hl.dsp.exec_cmd(sh_wrap('xdg-open "$HOME"')) end },
    ["app.browser"]        = { default = "SUPER + B",              dsp = function() return hl.dsp.exec_cmd(BROWSER_CMD) end },
    ["app.settings"]       = { default = "SUPER + comma",          dsp = function() return hl.dsp.global("lerp:settings") end },
    ["shell.lock"]         = { default = "SUPER + L",              dsp = function() return hl.dsp.lock_session() end },
    ["shot.region"]        = { default = "PRINT",                  dsp = function() return hl.dsp.global("lerp:screenshot-region") end },
    ["shot.screen"]        = { default = "SHIFT + PRINT",          default_enabled = false, dsp = function() return hl.dsp.exec_cmd(sh_wrap('grim "${XDG_PICTURES_DIR:-$HOME/Pictures}/Screenshot-$(date +%Y%m%d-%H%M%S).png"')) end },
    ["shell.spotlight"]    = { default = "SUPER + Space",          dsp = function() return hl.dsp.global("lerp:spotlight") end },
    ["shell.clipboard"]    = { default = "SUPER + V",              dsp = function() return hl.dsp.global("lerp:clipboard") end },
    ["shell.emoji"]        = { default = "SUPER + period",         dsp = function() return hl.dsp.global("lerp:emoji") end },
    ["a11y.invert"]        = { default = "CTRL + ALT + SUPER + 8", default_enabled = false, dsp = function()
        return function()
            local cur = hl.get_config and hl.get_config("decoration.screen_shader") or ""
            local mode = (_G._lerp_a11y_state and _G._lerp_a11y_state.invertMode) or "smart"
            local inv = Paths.assets_dir() .. ((mode == "all" or mode == "classic")
                and "/a11y-invert.glsl" or "/a11y-invert-smart.glsl")
            local next_shader = (cur ~= "" and cur == inv) and "" or inv
            pcall(hl.config, { decoration = { screen_shader = next_shader } })
        end
    end },
    ["a11y.zoom_toggle"]   = { default = "ALT + SUPER + 8",        default_enabled = false, dsp = function() return zoom_toggle end },
    ["a11y.zoom_in"]       = { default = "ALT + SUPER + equal",    default_enabled = false, dsp = function() return function() zoom_step(0.5) end end },
    ["a11y.zoom_out"]      = { default = "ALT + SUPER + minus",    default_enabled = false, dsp = function() return function() zoom_step(-0.5) end end },
    -- Short legacy aliases
    close_window      = { default = "SUPER + W",           dsp = function() return hl.dsp.window.close() end },
    terminal          = { default = "SUPER + Return",      dsp = function() return hl.dsp.exec_cmd(TERMINAL_CMD) end },
    browser           = { default = "SUPER + B",           dsp = function() return hl.dsp.exec_cmd(BROWSER_CMD) end },
    files             = { default = "SUPER + E",           dsp = function() return hl.dsp.exec_cmd(sh_wrap('xdg-open "$HOME"')) end },
    toggle_float      = { default = "SUPER + CTRL + T",    dsp = function() return hl.dsp.window.float({ action = "toggle" }) end },
    toggle_layout     = { default = "SUPER + T",           dsp = function() return hl.dsp.workspace.layout({ toggle = "dwindle" }) end },
    spotlight         = { default = "SUPER + Space",       dsp = function() return hl.dsp.global("lerp:spotlight") end },
    settings          = { default = "SUPER + Z",           dsp = function() return hl.dsp.global("lerp:settings") end },
    clipboard         = { default = "SUPER + V",           dsp = function() return hl.dsp.global("lerp:clipboard") end },
    emoji             = { default = "SUPER + period",      dsp = function() return hl.dsp.global("lerp:emoji") end },
    wallpapers        = { default = "CTRL + ALT + W",      dsp = function() return hl.dsp.global("lerp:wallpapers") end },
    screenshot_region = { default = "PRINT",               dsp = function() return hl.dsp.global("lerp:screenshot-region") end },
    force_quit        = { default = "SUPER + ALT + Escape", dsp = function() return hl.dsp.global("lerp:force-quit") end },
    lock_screen       = { default = "SUPER + L",           dsp = function() return hl.dsp.lock_session() end },
}

function M.apply_shortcuts(doc)
    if type(doc) ~= "table" then return end

    -- Clear previously applied custom/rebound chords from shortcuts.json.
    for _, chord in ipairs(_G._lerp_active_shortcuts) do
        pcall(hl.unbind, chord)
    end
    _G._lerp_active_shortcuts = {}

    -- Restore any previously unbound builtin defaults that are no longer overridden.
    _G._lerp_unbound_defaults = _G._lerp_unbound_defaults or {}
    local overrides = type(doc.overrides) == "table" and doc.overrides or {}
    for id, _ in pairs(_G._lerp_unbound_defaults) do
        if overrides[id] == nil then
            local spec = BUILTIN_ACTIONS[id]
            if spec and spec.default_enabled ~= false then
                pcall(hl.bind, spec.default, spec.dsp())
            end
            _G._lerp_unbound_defaults[id] = nil
        end
    end

    for id, raw_entry in pairs(overrides) do
        local spec = BUILTIN_ACTIONS[id]
        if spec then
            -- Accept both string chords ("SUPER + Q") and ShortcutsBridge object format
            -- ({ chord = "SUPER + Q", enabled = true }).
            local enabled = true
            local chord = nil
            if type(raw_entry) == "string" then
                chord = raw_entry
            elseif type(raw_entry) == "table" then
                enabled = (raw_entry.enabled ~= false)
                if type(raw_entry.chord) == "string" then
                    chord = raw_entry.chord
                end
            end
            pcall(hl.unbind, spec.default)
            _G._lerp_unbound_defaults[id] = true
            if enabled and type(chord) == "string" and chord ~= "" then
                pcall(hl.bind, chord, spec.dsp())
                _G._lerp_active_shortcuts[#_G._lerp_active_shortcuts + 1] = chord
            end
        end
    end

    local custom = type(doc.custom) == "table" and doc.custom or {}
    for _, item in ipairs(custom) do
        if type(item) == "table" and item.enabled ~= false
           and type(item.chord) == "string" and item.chord ~= ""
           and type(item.command) == "string" and item.command ~= "" then
            pcall(hl.bind, item.chord, hl.dsp.exec_cmd(item.command))
            _G._lerp_active_shortcuts[#_G._lerp_active_shortcuts + 1] = item.chord
        end
    end
end

-- Displays ($XDG_STATE_HOME/lerp/displays.json)

local function normalize_display_mode(raw)
    if type(raw) ~= "string" then return nil end
    local trimmed = raw:match("^%s*(.-)%s*$")
    local lower = trimmed:lower()
    if lower == "preferred" or lower == "highres" or lower == "highrr" or lower == "auto" then
        return trimmed
    end
    local stripped = trimmed:gsub("[Hh][Zz]$", "")
    local w, h, rr = stripped:match("^(%d+)x(%d+)@(%d+%.%d+)$")
    if not w then w, h, rr = stripped:match("^(%d+)x(%d+)@(%d+)$") end
    if not w then return nil end
    local rate = tonumber(rr)
    if not rate or rate <= 0 then return nil end
    return string.format("%sx%s@%.2f", w, h, rate)
end

local function query_live_monitors(exclude_name)
    local query_fn = (type(hl.get_monitors) == "function" and hl.get_monitors)
                  or (type(hl.monitors) == "function" and hl.monitors)
                  or nil
    if not query_fn then return nil end
    local ok_m, mons = pcall(query_fn, { all = true })
    if (not ok_m or type(mons) ~= "table") then
        ok_m, mons = pcall(query_fn)
    end
    if not ok_m or type(mons) ~= "table" or #mons == 0 then
        return nil
    end

    -- Match OutputPreviewManager's duplicate-description fallback and ignore
    -- the transient headless FALLBACK monitor (and any monitor currently disconnecting).
    local desc_counts = {}
    local parsed_mons = {}
    for _, m in ipairs(mons) do
        if type(m) == "table" or type(m) == "userdata" then
            local ok_d, raw_desc = pcall(function() return m.description end)
            local ok_n, raw_name = pcall(function() return m.name end)
            local desc = (ok_d and type(raw_desc) == "string") and raw_desc:match("^%s*(.-)%s*$") or ""
            local name = (ok_n and type(raw_name) == "string") and raw_name or ""
            if name ~= "FALLBACK" and (not exclude_name or name ~= exclude_name) then
                if desc ~= "" then desc_counts[desc] = (desc_counts[desc] or 0) + 1 end
                parsed_mons[#parsed_mons + 1] = { desc = desc, name = name }
            end
        end
    end

    local ids = {}
    local sel_to_live = {}
    local name_to_live = {}
    for _, pm in ipairs(parsed_mons) do
        local sel = (pm.desc ~= "" and desc_counts[pm.desc] == 1) and ("desc:" .. pm.desc) or pm.name
        pm.sel = sel
        if sel ~= "" then
            ids[#ids + 1] = sel
            sel_to_live[sel] = pm
        end
        if pm.name ~= "" then
            name_to_live[pm.name] = pm
        end
    end
    if #ids == 0 then return nil end
    table.sort(ids)
    return {
        key = table.concat(ids, "|"),
        sel_to_live = sel_to_live,
        name_to_live = name_to_live,
    }
end

function M.apply_displays(data, opts)
    if type(data) ~= "table" then return false end
    local skip_if_same = type(opts) == "table" and opts.skip_if_same == true
    local exclude_name = type(opts) == "table" and opts.exclude_name or nil
    local respect_user = type(opts) == "table" and opts.respect_user_overrides == true

    -- Match the live connected hardware topology in data.topologies.
    -- Never fall back to data.active for an unmatched topology (e.g. undocked laptop
    -- after docked profile where the laptop panel was disabled).
    local live = query_live_monitors(exclude_name)
    if not live then
        return false
    end

    if skip_if_same and _G._lerp_last_display_topology == live.key then
        return false
    end

    local active = (type(data.topologies) == "table" and type(data.topologies[live.key]) == "table")
        and data.topologies[live.key] or nil
    if not (active and type(active.outputs) == "table" and #active.outputs > 0) then
        _G._lerp_last_display_topology = live.key
        return false
    end

    -- Safety invariant: resolve every saved entry to a currently connected monitor,
    -- apply the live monitor's canonical selector (never a stale selector from another panel),
    -- deduplicate per live monitor, and refuse to apply unless >= 1 connected monitor stays enabled.
    local resolved_by_live = {}
    local matched_outputs = {}
    local connected_enabled = 0
    for _, out in ipairs(active.outputs) do
        if type(out) == "table" then
            local raw_sel = (type(out.selector) == "string" and out.selector ~= "") and out.selector or nil
            local raw_conn = (type(out.connector) == "string" and out.connector ~= "") and out.connector or nil
            local mon = (raw_sel and live.sel_to_live[raw_sel])
                     or (raw_conn and live.name_to_live[raw_conn])
                     or nil
            if mon and mon.sel ~= "" and not resolved_by_live[mon.sel] then
                resolved_by_live[mon.sel] = true
                matched_outputs[#matched_outputs + 1] = { out = out, sel = mon.sel, name = mon.name }
                if out.disabled ~= true then
                    connected_enabled = connected_enabled + 1
                end
            end
        end
    end
    if connected_enabled == 0 then
        _G._lerp_last_display_topology = live.key
        return false
    end

    _G._lerp_last_display_topology = live.key
    local user_ov = respect_user and _G._lerp_user_monitor_overrides or nil
    local applying_fn = _G._lerp_orig_hl_monitor or hl.monitor
    for _, entry in ipairs(matched_outputs) do
        local out = entry.out
        local sel = entry.sel
        if not (user_ov and (user_ov[sel] or (entry.name ~= "" and user_ov[entry.name]))) then
            if out.disabled == true then
                pcall(applying_fn, { output = sel, disabled = true })
            else
                -- Explicitly reset sticky rule-merge fields (`disabled`, `transform`, `vrr`,
                -- `bitdepth`, `mirror`) because hyprlerp hl.monitor merges into any existing rule.
                local spec = {
                    output = sel,
                    disabled = false,
                    mode = normalize_display_mode(out.mode) or "preferred",
                    position = (type(out.position) == "string" and out.position ~= "") and out.position or "auto",
                    scale = (type(out.scale) == "number" and out.scale > 0) and out.scale or "auto",
                    transform = (type(out.transform) == "number" and out.transform >= 0 and out.transform <= 7)
                        and math.floor(out.transform) or 0,
                    vrr = (type(out.vrr) == "number" and out.vrr >= 0 and out.vrr <= 3)
                        and math.floor(out.vrr) or -1,
                    bitdepth = (out.bitdepth == 8 or out.bitdepth == 10) and out.bitdepth or 8,
                    mirror = (type(out.mirror) == "string") and out.mirror or "",
                }
                pcall(applying_fn, spec)
            end
        end
    end
    return true
end

function M.restore_saved_displays(skip_if_same, exclude_name, respect_user)
    local disp_doc = read_json(Paths.state("lerp/displays.json"))
    if disp_doc then
        return M.apply_displays(disp_doc, {
            skip_if_same = skip_if_same == true,
            exclude_name = exclude_name,
            respect_user_overrides = respect_user == true,
        })
    end
    return false
end

function M.track_user_monitors()
    _G._lerp_user_monitor_overrides = {}
    if type(hl.monitor) ~= "function" then return end
    if not _G._lerp_orig_hl_monitor then
        _G._lerp_orig_hl_monitor = hl.monitor
    end
    local orig = _G._lerp_orig_hl_monitor
    hl.monitor = function(tbl)
        if _G._lerp_tracking_user_monitors and type(tbl) == "table"
           and type(tbl.output) == "string" and tbl.output ~= "" then
            _G._lerp_user_monitor_overrides[tbl.output] = true
        end
        return orig(tbl)
    end
    _G._lerp_tracking_user_monitors = true
end

-- Entry points (cold boot and live Socket1 delta patch)

function M.patch(domain, json_str)
    if type(json_str) ~= "string" or json_str == "" then return "empty" end
    if not (hl.json and hl.json.decode) then return "no_json" end
    local ok, payload = pcall(hl.json.decode, json_str)
    if not ok or type(payload) ~= "table" then return "bad_json" end

    if domain == "config" then
        M.apply_appearance(payload)
        M.apply_settings(payload)
    elseif domain == "appearance" then
        M.apply_appearance(payload)
    elseif domain == "settings" then
        M.apply_settings(payload)
    elseif domain == "shortcuts" then
        M.apply_shortcuts(payload)
    elseif domain == "displays" then
        M.apply_displays(payload)
    else
        return "unknown_domain"
    end
    return "ok"
end

function M.boot()
    local cfg = read_json(Paths.config("lerp/config.json"))
    if cfg then
        M.apply_appearance(cfg)
        M.apply_settings(cfg)
    end

    local sc_doc = read_json(Paths.config("lerp/shortcuts.json"))
    if sc_doc then
        M.apply_shortcuts(sc_doc)
    end

    -- Attempt immediate display restoration (works on config reload when monitors exist).
    M.restore_saved_displays(false)

    -- Cold boot runs hyprland.lua during ConfigManager init before DRM backend discovery,
    -- so register post-discovery hooks once to restore displays as hardware appears/changes.
    if not _G._lerp_display_hooks_registered and type(hl.on) == "function" then
        _G._lerp_display_hooks_registered = true
        local finish_tracking = function()
            _G._lerp_tracking_user_monitors = false
        end
        local function refresh_primary_ws_rules()
            local st = _G._lerp_system_ws_state
            if st and st.fixedWorkspaces == true and st.workspacesPrimaryOnly == true then
                local apply_fn = _G.lerp_apply and _G.lerp_apply.apply_fixed_workspaces
                if type(apply_fn) == "function" then
                    pcall(apply_fn)
                end
            end
        end
        pcall(hl.on, "hyprland.start", function()
            finish_tracking()
            pcall(M.restore_saved_displays, true, nil, true)
            refresh_primary_ws_rules()
        end)
        pcall(hl.on, "monitor.added", function()
            finish_tracking()
            pcall(M.restore_saved_displays, true, nil, true)
            refresh_primary_ws_rules()
        end)
        pcall(hl.on, "monitor.removed", function(removed_mon)
            finish_tracking()
            local removed_name = nil
            if type(removed_mon) == "table" or type(removed_mon) == "userdata" then
                local ok_n, n = pcall(function() return removed_mon.name end)
                if ok_n and type(n) == "string" and n ~= "" then
                    removed_name = n
                end
            end
            -- hyprlerp emits monitor.removed before State::monitorState()->remove(),
            -- so defer to the next event-loop tick when hl.timer is available (and also
            -- exclude removed_name immediately when running without hl.timer).
            if type(hl.timer) == "function" then
                pcall(hl.timer, function()
                    pcall(M.restore_saved_displays, true, nil, true)
                    refresh_primary_ws_rules()
                end, { timeout = 10, type = "oneshot" })
            else
                pcall(M.restore_saved_displays, true, removed_name, true)
                refresh_primary_ws_rules()
            end
        end)
    end
end

return M
