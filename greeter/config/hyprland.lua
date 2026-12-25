-- Minimal locked-down Hyprland configuration for LerpGreeter (runs as `greeter`).

local etc_dir = os.getenv("LERP_GREETER_ETC") or "/etc/lerp-greeter"
local function resolve_runner()
    local env_run = os.getenv("LERP_GREETER_RUN")
    if env_run and env_run ~= "" then return env_run end
    for _, cand in ipairs({
        "/usr/libexec/lerp/greeter-run",
        "/usr/libexec/lerp/lerp-greeter-run",
        "/usr/bin/lerp-greeter-run",
        "/usr/local/bin/lerp-greeter-run",
    }) do
        local f = io.open(cand, "r")
        if f then
            f:close()
            return cand
        end
    end
    return "/usr/local/bin/lerp-greeter-run"
end
local runner = resolve_runner()

local function read_file(path)
    local f = io.open(path, "r")
    if not f then return nil end
    local text = f:read("*a")
    f:close()
    return text
end

local function is_vm()
    local env = os.getenv("LERP_VM")
    if env == "1" then return true end
    if env == "0" then return false end
    local dmi = ((read_file("/sys/class/dmi/id/product_name") or "")
        .. " " .. (read_file("/sys/class/dmi/id/sys_vendor") or "")):lower()
    for _, m in ipairs({ "qemu", "kvm", "bochs", "vmware", "virtualbox", "vbox", "parallels", "xen", "hyper-v", "virtual machine", "bhyve", "utm" }) do
        if dmi:find(m, 1, true) then return true end
    end
    local cpu = (read_file("/proc/cpuinfo") or ""):lower()
    return cpu:find("flags%s*:[^\n]*%f[%w]hypervisor%f[%W]") ~= nil
end

hl.monitor({ output = "", mode = "preferred", position = "auto", scale = is_vm() and 1 or "auto" })

hl.config({
    general = {
        gaps_in = 0,
        gaps_out = 0,
        border_size = 0,
    },
    decoration = {
        rounding = 0,
        blur = { enabled = false },
        shadow = { enabled = false },
    },
    animations = {
        enabled = false,
    },
    input = {
        follow_mouse = 1,
        sensitivity = 0,
        accel_profile = "flat",
        touchpad = {
            natural_scroll = true,
            tap_to_click = true,
            disable_while_typing = true,
        },
    },
    cursor = {
        no_warps = true,
        no_hardware_cursors = true,
    },
    misc = {
        disable_hyprland_logo = true,
        disable_splash_rendering = true,
        disable_autoreload = true,
        force_default_wallpaper = 0,
        focus_on_activate = true,
        disable_watchdog_warning = true,
        disable_hyprland_guiutils_check = true,
    },
    -- VFR is enabled by default; Hyprland 0.57 moved it from misc.vfr to debug.vfr.
    debug = {
        vfr = true,
    },
})

-- Auto-detect system XKB layout from X11 keyboard config or vconsole.conf before user overrides.
local kb_layout, kb_variant
local x11_kb = read_file("/etc/X11/xorg.conf.d/00-keyboard.conf")
if x11_kb then
    kb_layout = x11_kb:match('Option%s+"XkbLayout"%s+"([^"]+)"')
    kb_variant = x11_kb:match('Option%s+"XkbVariant"%s+"([^"]+)"')
end
if not kb_layout or kb_layout == "" then
    local vc = read_file("/etc/vconsole.conf")
    if vc then
        kb_layout = vc:match('XKBLAYOUT="?([^"%s]+)"?')
        kb_variant = vc:match('XKBVARIANT="?([^"%s]+)"?')
    end
end
if kb_layout and kb_layout ~= "" then
    hl.config({
        input = {
            kb_layout = kb_layout,
            kb_variant = kb_variant or "",
        },
    })
end

-- Preferred: safe, data-only JSON projection written by Polkit lerp-syshelper
-- (/etc/lerp-greeter/compositor.json) for exact DRM mode/scale parity (zero modeset on 2-VT handover)
-- without executing arbitrary user Lua inside the `greeter` user.
local function read_greeter_json()
    if not (hl.json and hl.json.decode) then return nil end
    local text = read_file(etc_dir .. "/compositor.json")
    if not text or text == "" then return nil end
    local ok, data = pcall(hl.json.decode, text)
    if not ok or type(data) ~= "table" then return nil end
    return data
end

local function query_live_monitors(exclude_name)
    local query_fn = (type(hl.get_monitors) == "function" and hl.get_monitors)
                  or (type(hl.monitors) == "function" and hl.monitors)
                  or nil
    if not query_fn then return nil end
    local ok_m, mons = pcall(query_fn, { all = true })
    if not ok_m or type(mons) ~= "table" then
        ok_m, mons = pcall(query_fn)
    end
    if not ok_m or type(mons) ~= "table" or #mons == 0 then
        return nil
    end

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

local last_greeter_topology = nil

local function apply_greeter_displays(data, exclude_name)
    if type(data) ~= "table" or type(data.topologies) ~= "table" then return false end
    local live = query_live_monitors(exclude_name)
    if not live or live.key == last_greeter_topology then return false end

    local topo = data.topologies[live.key]
    if type(topo) ~= "table" or type(topo.outputs) ~= "table" or #topo.outputs == 0 then
        last_greeter_topology = live.key
        return false
    end

    local resolved_by_live = {}
    local matched = {}
    local connected_enabled = 0
    for _, m in ipairs(topo.outputs) do
        if type(m) == "table" then
            local raw_sel = (type(m.selector) == "string" and m.selector ~= "") and m.selector or nil
            local raw_conn = (type(m.connector) == "string" and m.connector ~= "") and m.connector or nil
            local mon = (raw_sel and live.sel_to_live[raw_sel])
                     or (raw_conn and live.name_to_live[raw_conn])
                     or nil
            if mon and mon.sel ~= "" and not resolved_by_live[mon.sel] then
                resolved_by_live[mon.sel] = true
                matched[#matched + 1] = { out = m, sel = mon.sel }
                if m.disabled ~= true then
                    connected_enabled = connected_enabled + 1
                end
            end
        end
    end
    if connected_enabled == 0 then
        last_greeter_topology = live.key
        return false
    end

    last_greeter_topology = live.key
    for _, entry in ipairs(matched) do
        local m = entry.out
        local sel = entry.sel
        if m.disabled == true then
            pcall(hl.monitor, { output = sel, disabled = true })
        else
            -- Explicitly reset sticky rule-merge fields (`disabled`, `transform`, `vrr`,
            -- `bitdepth`, `mirror`) because hyprlerp hl.monitor merges into any existing rule.
            local spec = {
                output = sel,
                disabled = false,
                mode = normalize_display_mode(m.mode) or "preferred",
                position = (type(m.position) == "string" and m.position ~= "") and m.position or "auto",
                scale = (type(m.scale) == "number" and m.scale > 0) and m.scale or "auto",
                transform = (type(m.transform) == "number" and m.transform >= 0 and m.transform <= 7)
                    and math.floor(m.transform) or 0,
                vrr = (type(m.vrr) == "number" and m.vrr >= 0 and m.vrr <= 3)
                    and math.floor(m.vrr) or -1,
                bitdepth = (m.bitdepth == 8 or m.bitdepth == 10) and m.bitdepth or 8,
                mirror = (type(m.mirror) == "string") and m.mirror or "",
            }
            pcall(hl.monitor, spec)
        end
    end
    return true
end

local function apply_greeter_input(data)
    if type(data) ~= "table" or type(data.input) ~= "table" then return end
    local inp = data.input
    local cfg = {}
    if type(inp.kb_layout) == "string" and inp.kb_layout ~= "" then cfg.kb_layout = inp.kb_layout end
    if type(inp.kb_options) == "string" then cfg.kb_options = inp.kb_options end
    if type(inp.repeat_rate) == "number" then cfg.repeat_rate = math.floor(inp.repeat_rate) end
    if type(inp.repeat_delay) == "number" then cfg.repeat_delay = math.floor(inp.repeat_delay) end
    if type(inp.sensitivity) == "number" then cfg.sensitivity = inp.sensitivity end
    if inp.natural_scroll ~= nil then cfg.natural_scroll = (inp.natural_scroll == true) end
    if type(inp.touchpad) == "table" then
        local tp = {}
        if inp.touchpad.natural_scroll ~= nil then tp.natural_scroll = (inp.touchpad.natural_scroll == true) end
        if inp.touchpad.tap_to_click ~= nil then tp.tap_to_click = (inp.touchpad.tap_to_click == true) end
        if inp.touchpad.disable_while_typing ~= nil then tp.disable_while_typing = (inp.touchpad.disable_while_typing == true) end
        if type(inp.touchpad.scroll_factor) == "number" then tp.scroll_factor = inp.touchpad.scroll_factor end
        cfg.touchpad = tp
    end
    pcall(hl.config, { input = cfg })
end

local greeter_data = read_greeter_json()
if greeter_data then
    apply_greeter_input(greeter_data)
    -- Attempt immediate display match (reload) and also hook post-discovery events (cold boot).
    apply_greeter_displays(greeter_data)
end

hl.on("monitor.added", function()
    if greeter_data then apply_greeter_displays(greeter_data) end
end)

hl.on("monitor.removed", function(removed_mon)
    if not greeter_data then return end
    local removed_name = nil
    if type(removed_mon) == "table" or type(removed_mon) == "userdata" then
        local ok_n, n = pcall(function() return removed_mon.name end)
        if ok_n and type(n) == "string" and n ~= "" then
            removed_name = n
        end
    end
    if type(hl.timer) == "function" then
        pcall(hl.timer, function()
            apply_greeter_displays(greeter_data)
        end, { timeout = 10, type = "oneshot" })
    else
        apply_greeter_displays(greeter_data, removed_name)
    end
end)

hl.on("hyprland.start", function()
    if greeter_data then apply_greeter_displays(greeter_data) end
    hl.exec_cmd("sh '" .. runner:gsub("'", "'\\''") .. "'")
end)
