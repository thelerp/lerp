.pragma library

var FIELD_CODES = {
    "%f": true, "%F": true, "%u": true, "%U": true,
    "%d": true, "%D": true, "%n": true, "%N": true,
    "%i": true, "%c": true, "%k": true, "%v": true, "%m": true
};

// Tokenize a Freedesktop Exec line into argv without shell eval.
function parseExec(line) {
    if (!line || typeof line !== "string") return [];
    var args = [];
    var cur = "";
    var hasToken = false;
    var quote = "";

    for (var i = 0; i < line.length; i++) {
        var ch = line.charAt(i);
        if (quote === '"') {
            if (ch === "\\" && i + 1 < line.length) {
                var nxt = line.charAt(i + 1);
                if (nxt === '"' || nxt === "\\" || nxt === "$" || nxt === "`") {
                    cur += nxt;
                    i += 1;
                    continue;
                }
            }
            if (ch === '"') { quote = ""; continue; }
            cur += ch;
            continue;
        }
        if (quote === "'") {
            if (ch === "'") { quote = ""; continue; }
            cur += ch;
            continue;
        }
        if (ch === " " || ch === "\t") {
            if (hasToken) {
                args.push(cur);
                cur = "";
                hasToken = false;
            }
            continue;
        }
        if (ch === '"' || ch === "'") {
            quote = ch;
            hasToken = true;
            continue;
        }
        if (ch === "\\" && i + 1 < line.length) {
            cur += line.charAt(++i);
            hasToken = true;
            continue;
        }
        cur += ch;
        hasToken = true;
    }
    if (hasToken) args.push(cur);

    return args
        .filter(function (tok) { return !FIELD_CODES[tok]; })
        .map(function (tok) { return tok.replace(/%%/g, "%"); });
}

function sessionIdFromPath(filePath) {
    if (!filePath) return "";
    var s = String(filePath);
    var base = s.slice(s.lastIndexOf("/") + 1);
    return base.replace(/\.desktop$/i, "");
}

function buildEnvironment(sessionType, desktopNames, id) {
    var type = sessionType === "x11" ? "x11" : "wayland";
    var env = [
        "XDG_SESSION_TYPE=" + type,
        "XDG_SESSION_CLASS=user"
    ];
    var names = typeof desktopNames === "string"
        ? desktopNames.split(";").map(function (p) { return p.trim(); }).filter(Boolean)
        : [];

    if (names.length > 0) {
        env.push("XDG_CURRENT_DESKTOP=" + names.join(":"));
        env.push("XDG_SESSION_DESKTOP=" + names[0]);
    } else if (id) {
        env.push("XDG_SESSION_DESKTOP=" + id);
    }
    if (id) env.push("DESKTOP_SESSION=" + id);
    return env;
}

function supportsSeamlessHandover(session, envList) {
    var sessionType = "";
    var currentDesktop = "";
    var list = Array.isArray(envList) ? envList : [];
    for (var i = 0; i < list.length; i++) {
        var entry = String(list[i] || "");
        if (entry.indexOf("XDG_SESSION_TYPE=") === 0)
            sessionType = entry.slice("XDG_SESSION_TYPE=".length);
        else if (entry.indexOf("XDG_CURRENT_DESKTOP=") === 0)
            currentDesktop = entry.slice("XDG_CURRENT_DESKTOP=".length);
    }
    if (sessionType !== "wayland")
        return false;
    var desktops = currentDesktop.toLowerCase().split(":");
    for (var j = 0; j < desktops.length; j++) {
        if (desktops[j] === "hyprland" || desktops[j] === "hyprlerp")
            return true;
    }
    if (session && typeof session.id === "string") {
        var id = session.id.toLowerCase();
        if (id === "lerp" || id === "hyprlerp" || id === "lerp-session" || id === "hyprland" || id === "hyprland-uwsm")
            return true;
    }
    if (session && Array.isArray(session.command) && session.command.length > 0) {
        var bin = String(session.command[0] || "");
        var base = bin.slice(bin.lastIndexOf("/") + 1);
        if (base === "hyprlerp-session" || base === "Hyprland" || base === "start-hyprland")
            return true;
    }
    return false;
}

function resolveLaunchCommand(session, x11Wrapper) {
    if (!session || !Array.isArray(session.command) || session.command.length === 0)
        return ["Hyprland"];
    if (session.sessionType === "x11") {
        var wrap = typeof x11Wrapper === "string" ? x11Wrapper.trim() : "";
        if (wrap) {
            // Mirror upstream GDM (gdm-x-session.c): bind Xorg explicitly to the
            // PAM-assigned VT (XDG_VTNR) with -keeptty so Xorg never hops to
            // another VT and flips systemd-logind Active=no.
            if (wrap === "startx" || wrap.slice(-7) === "/startx") {
                return [
                    "/bin/sh",
                    "-c",
                    "w=\"$1\"; shift; if [ -n \"${XDG_VTNR:-}\" ]; then exec \"$w\" \"$@\" -- \"vt${XDG_VTNR}\" -keeptty; else exec \"$w\" \"$@\"; fi",
                    "--",
                    wrap
                ].concat(session.command);
            }
            return [wrap].concat(session.command);
        }
    }
    return session.command.slice();
}

function parseDesktopEntry(content, filePath, sessionType) {
    if (!content || typeof content !== "string") return null;
    var lines = content.split(/\r?\n/);
    var inMain = false;
    var fields = {};

    for (var i = 0; i < lines.length; i++) {
        var raw = lines[i].trim();
        if (!raw || raw.charAt(0) === "#") continue;
        if (raw.charAt(0) === "[" && raw.charAt(raw.length - 1) === "]") {
            inMain = raw === "[Desktop Entry]";
            continue;
        }
        if (!inMain) continue;
        var eq = raw.indexOf("=");
        if (eq <= 0) continue;
        var key = raw.slice(0, eq).trim();
        if (!Object.prototype.hasOwnProperty.call(fields, key))
            fields[key] = raw.slice(eq + 1).trim();
    }

    if (fields.Hidden === "true" || fields.NoDisplay === "true") return null;
    if (fields.Type && fields.Type !== "Application") return null;
    if (!fields.Name || !fields.Exec) return null;

    var command = parseExec(fields.Exec);
    if (command.length === 0) return null;

    var id = sessionIdFromPath(filePath);
    var type = sessionType === "x11" ? "x11" : "wayland";
    return {
        id: id,
        name: fields.Name,
        comment: fields.Comment || "",
        exec: fields.Exec,
        tryExec: fields.TryExec || "",
        command: command,
        sessionType: type,
        desktopNames: fields.DesktopNames || "",
        environment: buildEnvironment(type, fields.DesktopNames || "", id),
        path: filePath || ""
    };
}

function priorityRank(id) {
    var k = String(id || "").toLowerCase();
    if (k === "lerp" || k === "hyprlerp") return 0;
    if (k === "lerp-session") return 1;
    if (k === "hyprland" || k === "hyprland-uwsm") return 2;
    return 10;
}

function sortSessions(sessions) {
    var seen = {};
    var list = sessions.filter(function (s) {
        if (!s || !s.id || !s.name || !s.command || s.command.length === 0) return false;
        var key = s.id + ":" + s.sessionType;
        if (seen[key]) return false;
        seen[key] = true;
        return true;
    });

    list.sort(function (a, b) {
        var diff = priorityRank(a.id) - priorityRank(b.id);
        if (diff !== 0) return diff;
        if (a.sessionType !== b.sessionType)
            return a.sessionType === "wayland" ? -1 : 1;
        return a.name.toLowerCase().localeCompare(b.name.toLowerCase());
    });
    return list;
}

function resolveDefaultIndex(sessions, preferredId) {
    if (!sessions || sessions.length === 0) return -1;
    if (preferredId) {
        for (var i = 0; i < sessions.length; i++) {
            if (sessions[i].id === preferredId) return i;
        }
    }
    return 0;
}
