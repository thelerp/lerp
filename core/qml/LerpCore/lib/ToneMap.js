// Auto-contrast policy and per-screen tone cache: { "<screen>": { tone, value, spread, at, fallback } }.
// tone: 1 (bright backdrop -> dark text), -1 (dark backdrop -> light text), 0 (unmeasured/failed).

var HYSTERESIS = 1.2;          // require 20% contrast margin to flip
var TIE = 0.08;                // equal worst-case contrast keeps system appearance
var SPREAD_MAX = 0.5;
var CACHE_LIMIT = 16;
var MIXED_SPREAD = 0.2;        // strip luminance stddev above this = mixed light/dark backdrop

function clamp(v, lo, hi) {
    v = Number(v);
    return isFinite(v) ? Math.max(lo, Math.min(hi, v)) : lo;
}

function clamp01(v) { return clamp(v, 0, 1); }

function parseReading(text) {
    var p = String(text === undefined || text === null ? "" : text).trim().split(/\s+/);
    if (p.length < 2 || p[0] === "") return null;
    var v = parseFloat(p[0]), sd = parseFloat(p[1]);
    if (!isFinite(v) || !isFinite(sd)) return null;
    return { value: clamp01(v), spread: clamp(sd, 0, SPREAD_MAX) };
}

function srgbToY(s) {
    s = clamp01(s);
    return s <= 0.04045 ? s / 12.92 : Math.pow((s + 0.055) / 1.055, 2.4);
}

var DARK_TXT_Y_POW = Math.pow(0.015, 0.57);

// APCA perceptual contrast (~0.64 sRGB crossover).
function apcaWhite(s) {
    return Math.max(0, (1 - Math.pow(srgbToY(s), 0.65)) * 1.14);
}

function apcaDark(s) {
    return Math.max(0, (Math.pow(srgbToY(s), 0.56) - DARK_TXT_Y_POW) * 1.14);
}

function pickTone(cur, v, sd, darkMode) {
    v = clamp01(v);
    sd = clamp(sd || 0, 0, SPREAD_MAX);
    var hi = Math.min(1, v + 0.45 * sd), lo = Math.max(0, v - 0.65 * sd);
    var cw = apcaWhite(hi);
    var cd = apcaDark(lo);
    if (cur === 1) return cw > cd * HYSTERESIS ? -1 : 1;
    if (cur === -1) return cd > cw * HYSTERESIS ? 1 : -1;
    if (Math.abs(cw - cd) < TIE * Math.max(cw, cd)) return darkMode ? -1 : 1;
    return cd > cw ? 1 : -1;
}

function nameOf(screen) {
    return screen && screen.name !== undefined && screen.name !== null ? String(screen.name) : "";
}

function screenNames(screens) {
    var out = [];
    for (var i = 0; i < (screens || []).length; i++) {
        var n = nameOf(screens[i]);
        if (n !== "" && out.indexOf(n) < 0) out.push(n);
    }
    return out;
}

function sampleRect(screen, barH) {
    return {
        x: Math.round(Number(screen && screen.x) || 0),
        y: Math.round(Number(screen && screen.y) || 0),
        w: Math.max(8, Math.round(Number(screen && screen.width) || 0)),
        h: Math.max(8, Math.round(Number(barH) || 0))
    };
}

function has(map, key) {
    return map && Object.prototype.hasOwnProperty.call(map, key);
}

function copy(map) {
    var out = Object.create(null);
    for (var k in map) if (has(map, k)) out[k] = map[k];
    return out;
}

function entryFor(map, name) {
    return has(map, name) ? map[name] : null;
}

// Empty name selects the first measured screen (default bar palette).
function resolveEntry(map, name) {
    var e = entryFor(map, name);
    if (e || name !== "") return e;
    for (var k in map) if (has(map, k)) return map[k];
    return null;
}

function fallbackEntry(now) {
    return { tone: 0, value: 0, spread: 0, at: Number(now) || 0, fallback: true };
}

function record(map, name, value, spread, now, darkMode) {
    if (!name) return map;
    var prev = entryFor(map, name);
    var out = copy(map);
    var v = clamp01(value), sd = clamp(spread || 0, 0, SPREAD_MAX);
    out[name] = {
        tone: pickTone(prev ? prev.tone : 0, v, sd, darkMode),
        value: v,
        spread: sd,
        at: Number(now) || 0,
        fallback: false
    };
    return out;
}

function markFallback(map, name, now) {
    if (!name) return map;
    var out = copy(map);
    out[name] = fallbackEntry(now);
    return out;
}

function markAll(map, names, now) {
    var out = copy(map);
    for (var i = 0; i < (names || []).length; i++) out[names[i]] = fallbackEntry(now);
    return out;
}

function toneFor(map, name) {
    var e = resolveEntry(map, name);
    return e ? e.tone : 0;
}

function fallbackFor(map, name) {
    var e = resolveEntry(map, name);
    return e ? e.fallback === true : false;
}

function mixedFor(map, name) {
    var e = resolveEntry(map, name);
    return !!e && e.fallback !== true && (Number(e.spread) || 0) >= MIXED_SPREAD;
}

function dueScreens(screens, map, now, maxAgeMs) {
    var out = [], names = screenNames(screens);
    var age = Math.max(0, Number(maxAgeMs) || 0);
    for (var i = 0; i < names.length; i++) {
        var e = entryFor(map, names[i]);
        if (!e || (Number(now) || 0) - (Number(e.at) || 0) >= age) out.push(names[i]);
    }
    return out;
}

// Drop gone screens and cap cache size, keeping the newest readings.
function prune(map, keepNames, limit) {
    var keep = Object.create(null);
    for (var i = 0; i < (keepNames || []).length; i++) keep[keepNames[i]] = true;
    var keys = [];
    for (var k in map) if (has(map, k) && (keepNames === undefined || has(keep, k))) keys.push(k);
    var cap = Math.max(1, Number(limit) || CACHE_LIMIT);
    while (keys.length > cap) {
        var oldest = 0;
        for (var j = 1; j < keys.length; j++)
            if ((Number(map[keys[j]].at) || 0) < (Number(map[keys[oldest]].at) || 0)) oldest = j;
        keys.splice(oldest, 1);
    }
    var out = Object.create(null);
    for (var n = 0; n < keys.length; n++) out[keys[n]] = map[keys[n]];
    return out;
}

function barTextDark(tone, fallback, darkMode, mode) {
    if (mode === "solid" || fallback || (tone !== 1 && tone !== -1)) return !darkMode;
    return tone === 1;
}

if (typeof module !== "undefined") {
    module.exports = {
        HYSTERESIS: HYSTERESIS, TIE: TIE, SPREAD_MAX: SPREAD_MAX,
        CACHE_LIMIT: CACHE_LIMIT, MIXED_SPREAD: MIXED_SPREAD,
        parseReading: parseReading, pickTone: pickTone,
        nameOf: nameOf, screenNames: screenNames, sampleRect: sampleRect,
        record: record, markFallback: markFallback, markAll: markAll,
        toneFor: toneFor, fallbackFor: fallbackFor, mixedFor: mixedFor,
        dueScreens: dueScreens, prune: prune, barTextDark: barTextDark
    };
}
