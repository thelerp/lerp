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

-- Optional system overrides synced from the user's monitor/input configuration.
pcall(dofile, etc_dir .. "/monitors.lua")
pcall(dofile, etc_dir .. "/input.lua")

hl.on("hyprland.start", function()
    hl.exec_cmd("sh '" .. runner:gsub("'", "'\\''") .. "'")
end)
