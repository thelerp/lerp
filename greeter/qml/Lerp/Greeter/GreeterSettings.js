.pragma library

function isPlainObject(v) {
    return v !== null && typeof v === "object" && !Array.isArray(v);
}

function jsonObject(s) {
    try {
        var v = JSON.parse(s);
        return isPlainObject(v) ? v : {};
    } catch (e) {
        return {};
    }
}

function asObject(input) {
    if (typeof input === "string") return jsonObject(input);
    return isPlainObject(input) ? input : {};
}

function wifiLevel(s) {
    var n = parseInt(s, 10);
    if (!(n >= 0)) return -1;
    if (n === 0) return 0;
    if (n <= 33) return 1;
    if (n <= 66) return 2;
    return 3;
}

function sanitizeVariant(v) {
    if (typeof v !== "string") return "default";
    var s = v.trim();
    return /^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$/.test(s) ? s : "default";
}

function parseConfig(text) {
    var raw = asObject(text);
    return {
        defaultWallpaper: typeof raw.defaultWallpaper === "string" ? raw.defaultWallpaper : "",
        defaultWallpaperVideo: typeof raw.defaultWallpaperVideo === "string" ? raw.defaultWallpaperVideo : "",
        variant: sanitizeVariant(raw.variant),
        darkMode: raw.darkMode !== false,
        use24h: raw.use24h !== false,
        uiLanguage: typeof raw.uiLanguage === "string" && raw.uiLanguage !== "auto" ? raw.uiLanguage : "",
        showHostname: raw.showHostname !== false,
        allowPowerActions: raw.allowPowerActions !== false,
        bannerMessage: typeof raw.bannerMessage === "string" ? raw.bannerMessage.trim() : "",
        clockCfg: isPlainObject(raw.clockCfg) ? raw.clockCfg : {}
    };
}

function parseState(text) {
    var raw = asObject(text);
    var sessions = {};
    if (isPlainObject(raw.lastSessions)) {
        var keys = Object.keys(raw.lastSessions);
        for (var i = 0; i < keys.length; i++) {
            var k = keys[i];
            if (typeof raw.lastSessions[k] === "string" && raw.lastSessions[k].trim())
                sessions[k] = raw.lastSessions[k].trim();
        }
    }
    var darkOverride = null;
    if (raw.darkModeOverride === true) darkOverride = true;
    else if (raw.darkModeOverride === false) darkOverride = false;
    return {
        lastUser: typeof raw.lastUser === "string" ? raw.lastUser.trim() : "",
        lastSessions: sessions,
        highContrast: raw.highContrast === true,
        reduceMotion: raw.reduceMotion === true,
        largeText: raw.largeText === true,
        screenReader: raw.screenReader === true,
        darkModeOverride: darkOverride,
        kbLayoutCode: typeof raw.kbLayoutCode === "string" ? raw.kbLayoutCode.trim().toLowerCase() : ""
    };
}

function serializeState(st) {
    return JSON.stringify(parseState(st), null, 2) + "\n";
}

function parseDebugFlags(envGet) {
    var get = typeof envGet === "function" ? envGet : function () { return ""; };
    var debug = get("LERP_GREETER_DEBUG") === "1";
    function flag(name) {
        return debug ? String(get("LERP_GREETER_" + name) || "") : "";
    }
    return {
        debug: debug,
        preview: flag("PREVIEW") === "1",
        mockFail: flag("MOCK_FAIL") === "1",
        mock2fa: flag("MOCK_2FA") === "1",
        clockText: flag("CLOCK")
    };
}
