-- XDG roots and path builders for the Lua config.
-- Unset env vars fall back to defaults; empty strings are preserved.

local home = os.getenv("HOME") or ""

local Paths = {
    home = home,
    config_home = os.getenv("XDG_CONFIG_HOME") or (home .. "/.config"),
    data_home = os.getenv("XDG_DATA_HOME") or (home .. "/.local/share"),
    state_home = os.getenv("XDG_STATE_HOME") or (home .. "/.local/state"),
    cache_home = os.getenv("XDG_CACHE_HOME") or (home .. "/.cache"),
    bin_home = os.getenv("XDG_BIN_HOME") or (home .. "/.local/bin"),
}

for key, field in pairs({
    config = "config_home",
    data = "data_home",
    state = "state_home",
    cache = "cache_home",
}) do
    Paths[key] = function(relative)
        return Paths[field] .. "/" .. relative
    end
end

local bin_cache = {}
local function file_exists(path)
    local f = io.open(path, "r")
    if not f then return false end
    local _, err = f:read(1)
    f:close()
    return err == nil
end

function Paths.bin(name)
    if bin_cache[name] then return bin_cache[name] end
    local primary = Paths.bin_home .. "/" .. name
    if file_exists(primary) then
        bin_cache[name] = primary
        return primary
    end
    local path_env = os.getenv("PATH") or ""
    for entry in path_env:gmatch("[^:]+") do
        local dir = (#entry > 1) and entry:gsub("/+$", "") or entry
        if dir ~= "" then
            local cand = dir .. "/" .. name
            if file_exists(cand) then
                bin_cache[name] = cand
                return cand
            end
        end
    end
    for _, dir in ipairs({ "/usr/bin", "/opt/lerp/current/bin" }) do
        local cand = dir .. "/" .. name
        if file_exists(cand) then
            bin_cache[name] = cand
            return cand
        end
    end
    bin_cache[name] = primary
    return primary
end

local function detect_vm()
    local env = os.getenv("LERP_VM")
    if env == "1" then return true end
    if env == "0" then return false end

    local function read_lower(path)
        local f = io.open(path, "r")
        if not f then return "" end
        local text = (f:read("a") or ""):lower()
        f:close()
        return text
    end

    local dmi = read_lower("/sys/class/dmi/id/product_name")
        .. " " .. read_lower("/sys/class/dmi/id/sys_vendor")
        .. " " .. read_lower("/sys/class/dmi/id/board_vendor")
    for _, marker in ipairs({
        "qemu", "kvm", "bochs", "vmware", "virtualbox", "vbox",
        "parallels", "xen", "hyper-v", "virtual machine", "bhyve",
        "utm", "apple virtualization",
    }) do
        if dmi:find(marker, 1, true) then return true end
    end

    local cpuinfo = read_lower("/proc/cpuinfo")
    if cpuinfo:find("flags%s*:[^\n]*%f[%w]hypervisor%f[%W]") then
        return true
    end
    return false
end

Paths.is_vm = detect_vm()

-- First directory holding the a11y shaders. Same order as A11yBridge's resolveDefaultAssetsDir.
function Paths.assets_dir()
    local rel = "qml/Lerp/Core/assets"
    local candidates = {}
    local function add(dir)
        if dir and dir ~= "" then candidates[#candidates + 1] = dir end
    end
    add(os.getenv("LERP_ASSETS_DIR"))
    local desktop = os.getenv("LERP_DESKTOP_DIR")
    if desktop and desktop ~= "" then add(desktop .. "/share/lerp/" .. rel) end
    local runtime = os.getenv("LERP_RUNTIME_PREFIX")
    if runtime and runtime ~= "" then add(runtime .. "/" .. rel) end
    add(Paths.data("lerp/" .. rel))
    add("/usr/share/lerp/" .. rel)
    add("/usr/lib/lerp/" .. rel)
    add("/opt/lerp/desktop/share/lerp/" .. rel)
    add("/opt/lerp/current/" .. rel)

    for _, dir in ipairs(candidates) do
        local f = io.open(dir .. "/a11y-invert-smart.glsl", "r")
        if f then
            f:close()
            return dir
        end
    end
    return Paths.data("lerp/" .. rel)
end

return Paths
