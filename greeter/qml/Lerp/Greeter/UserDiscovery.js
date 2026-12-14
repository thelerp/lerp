.pragma library

function initialsFor(name) {
    var s = (name || "").trim();
    if (!s) return "?";
    var parts = s.split(/\s+/);
    if (parts.length >= 2)
        return (parts[0].charAt(0) + parts[parts.length - 1].charAt(0)).toUpperCase();
    return s.slice(0, 2).toUpperCase();
}

function isLoginShell(shell) {
    var s = (shell || "").trim();
    if (!s || s === "/bin/sync" || /\/(nologin|false)$/.test(s)) return false;
    return s.charAt(0) === "/";
}

function parsePasswd(text, options) {
    if (!text || typeof text !== "string") return [];
    var opts = options || {};
    var minUid = typeof opts.minUid === "number" ? opts.minUid : 1000;
    var maxUid = typeof opts.maxUid === "number" ? opts.maxUid : 65533;
    var lastUser = opts.lastUser ? String(opts.lastUser).trim() : "";

    var lines = text.split(/\r?\n/);
    var users = [];
    var seen = {};

    for (var i = 0; i < lines.length; i++) {
        var line = lines[i].trim();
        if (!line || line.charAt(0) === "#") continue;
        var cols = line.split(":");
        if (cols.length < 7) continue;

        var username = cols[0].trim();
        var uid = parseInt(cols[2], 10);
        if (!username || seen[username]) continue;
        if (!(uid >= minUid && uid <= maxUid)) continue;
        if (!isLoginShell(cols[6])) continue;

        seen[username] = true;
        var fullName = (cols[4] || "").split(",")[0].trim();
        var displayName = fullName || username;
        users.push({
            username: username,
            uid: uid,
            displayName: displayName,
            initials: initialsFor(displayName),
            avatar: "",
            wallpaper: "",
            wallpaperVideo: "",
            darkMode: true,
            variant: "default",
            use24h: true,
            uiLanguage: "",
            clockCfg: {}
        });
    }

    users.sort(function (a, b) {
        if (lastUser) {
            if (a.username === lastUser && b.username !== lastUser) return -1;
            if (b.username === lastUser && a.username !== lastUser) return 1;
        }
        return a.username.localeCompare(b.username);
    });
    return users;
}

function isSafePath(path) {
    return typeof path === "string"
        && path.charAt(0) === "/"
        && path.indexOf("..") < 0
        && path.indexOf("\n") < 0;
}

function mergeProfile(user, profile) {
    var out = Object.assign({
        avatar: "",
        wallpaper: "",
        wallpaperVideo: "",
        darkMode: true,
        variant: "default",
        use24h: true,
        uiLanguage: "",
        clockCfg: {}
    }, user);
    out.darkMode = user.darkMode !== false;
    out.use24h = user.use24h !== false;

    if (!profile || typeof profile !== "object") return out;

    if (typeof profile.displayName === "string" && profile.displayName.trim()) {
        out.displayName = profile.displayName.trim();
        out.initials = initialsFor(out.displayName);
    }
    if (isSafePath(profile.avatar)) out.avatar = profile.avatar;
    if (isSafePath(profile.wallpaper)) out.wallpaper = profile.wallpaper;
    if (isSafePath(profile.wallpaperVideo)) out.wallpaperVideo = profile.wallpaperVideo;
    if (typeof profile.darkMode === "boolean") out.darkMode = profile.darkMode;
    if (typeof profile.variant === "string" && /^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$/.test(profile.variant.trim()))
        out.variant = profile.variant.trim();
    if (typeof profile.use24h === "boolean") out.use24h = profile.use24h;
    if (typeof profile.uiLanguage === "string")
        out.uiLanguage = profile.uiLanguage === "auto" ? "" : profile.uiLanguage;
    if (profile.clockCfg && typeof profile.clockCfg === "object" && !Array.isArray(profile.clockCfg))
        out.clockCfg = profile.clockCfg;
    return out;
}
