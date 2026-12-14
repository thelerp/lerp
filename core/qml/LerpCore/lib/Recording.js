.pragma library
// Output path and monitor helpers for screen recording.

function str(v) { return v === undefined || v === null ? "" : String(v); }

function expandDir(dir, videos, home) {
    var d = str(dir).trim();
    var h = str(home).trim();
    var homePrefix = h.replace(/\/+$/, "");
    if (d === "") d = str(videos).trim();
    if (d === "") d = homePrefix + "/Videos";
    if (d === "~") d = h;
    else if (d.indexOf("~/") === 0) d = homePrefix + d.substring(1);
    var trimmed = d.replace(/\/+$/, "");
    return trimmed === "" && d.charAt(0) === "/" ? "/" : trimmed;
}

// Reject relative paths and control chars that cannot be safely passed to the recorder command.
function isUsableDir(dir) {
    var d = str(dir);
    return d.charAt(0) === "/" && d.indexOf("\n") < 0 && d.indexOf("\r") < 0 && d.indexOf("\u0000") < 0;
}

// Single output returns the full .mp4 path; all-outputs returns a prefix for "-<output>.mp4".
function target(dir, stamp, allOutputs) {
    var base = str(dir).replace(/\/+$/, "");
    return base + "/Screen-Recording-" + String(stamp || "") + (allOutputs ? "" : ".mp4");
}

function outputNames(monitors, focused, allOutputs) {
    var out = [];
    if (allOutputs && monitors) {
        for (var i = 0; i < monitors.length; i++) {
            var m = monitors[i];
            var n = m && m.name ? String(m.name) : "";
            if (n !== "" && out.indexOf(n) < 0) out.push(n);
        }
    }
    var f = focused ? String(focused) : "";
    if (out.length === 0 && f !== "") out.push(f);
    return out;
}
