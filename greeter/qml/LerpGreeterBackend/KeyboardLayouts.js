.pragma library

var COMMON_LAYOUTS = [
    { code: "us", variant: "", label: "English (US)", shortCode: "U.S." },
    { code: "gb", variant: "", label: "English (UK)", shortCode: "U.K." },
    { code: "fr", variant: "", label: "French", shortCode: "FR" },
    { code: "de", variant: "", label: "German", shortCode: "DE" },
    { code: "es", variant: "", label: "Spanish", shortCode: "ES" },
    { code: "it", variant: "", label: "Italian", shortCode: "IT" },
    { code: "pt", variant: "", label: "Portuguese", shortCode: "PT" },
    { code: "br", variant: "", label: "Portuguese (Brazil)", shortCode: "BR" },
    { code: "ar", variant: "", label: "Arabic", shortCode: "AR" },
    { code: "ru", variant: "", label: "Russian", shortCode: "RU" },
    { code: "ua", variant: "", label: "Ukrainian", shortCode: "UK" },
    { code: "pl", variant: "", label: "Polish", shortCode: "PL" },
    { code: "tr", variant: "", label: "Turkish", shortCode: "TR" },
    { code: "nl", variant: "", label: "Dutch", shortCode: "NL" },
    { code: "se", variant: "", label: "Swedish", shortCode: "SV" },
    { code: "no", variant: "", label: "Norwegian", shortCode: "NO" },
    { code: "dk", variant: "", label: "Danish", shortCode: "DA" },
    { code: "fi", variant: "", label: "Finnish", shortCode: "FI" },
    { code: "ch", variant: "", label: "Swiss", shortCode: "CH" },
    { code: "ca", variant: "", label: "Canadian", shortCode: "CA" },
    { code: "latam", variant: "", label: "Spanish (LatAm)", shortCode: "LA" },
    { code: "jp", variant: "", label: "Japanese", shortCode: "JA" },
    { code: "kr", variant: "", label: "Korean", shortCode: "KO" },
    { code: "il", variant: "", label: "Hebrew", shortCode: "HE" },
    { code: "gr", variant: "", label: "Greek", shortCode: "EL" },
    { code: "cz", variant: "", label: "Czech", shortCode: "CS" },
    { code: "hu", variant: "", label: "Hungarian", shortCode: "HU" },
    { code: "ro", variant: "", label: "Romanian", shortCode: "RO" },
    { code: "in", variant: "", label: "Indian", shortCode: "IN" }
];

function lookupByCode(code) {
    var k = String(code || "").trim().toLowerCase();
    for (var i = 0; i < COMMON_LAYOUTS.length; i++) {
        if (COMMON_LAYOUTS[i].code === k) return COMMON_LAYOUTS[i];
    }
    return null;
}

function lookupByName(name) {
    var raw = String(name || "").trim().toLowerCase();
    if (!raw) return null;
    if (raw.indexOf("british") >= 0 || raw.indexOf("english (uk)") === 0) return lookupByCode("gb");
    if (raw.indexOf("spanish (latin") === 0) return lookupByCode("latam");
    if (raw.indexOf("portuguese (brazil") === 0) return lookupByCode("br");

    for (var i = 0; i < COMMON_LAYOUTS.length; i++) {
        var entry = COMMON_LAYOUTS[i];
        var lbl = entry.label.toLowerCase();
        var base = lbl.split(" ")[0];
        if (raw === lbl || raw === entry.code || raw.indexOf(base) === 0)
            return entry;
    }
    return null;
}

function shortCodeFor(nameOrCode) {
    var raw = String(nameOrCode || "").trim();
    if (!raw) return "";
    var byCode = lookupByCode(raw);
    if (byCode) return byCode.shortCode;
    var byName = lookupByName(raw);
    if (byName) return byName.shortCode;
    var clean = raw.replace(/[^a-zA-Z0-9]/g, "");
    return (clean.slice(0, 2) || raw.slice(0, 2)).toUpperCase();
}

function sanitizeCode(code) {
    return String(code || "").trim().toLowerCase().replace(/[^a-z0-9_]/g, "");
}

function sanitizeVariant(variant) {
    return String(variant || "").trim().replace(/[^a-zA-Z0-9_-]/g, "");
}

function parseLayoutSpec(layoutCsv, variantCsv) {
    var rawCodes = String(layoutCsv || "").split(",");
    var rawVars = String(variantCsv || "").split(",");
    var result = [];
    var seen = {};
    for (var i = 0; i < rawCodes.length; i++) {
        var code = sanitizeCode(rawCodes[i]);
        if (!code) continue;
        var variant = i < rawVars.length ? sanitizeVariant(rawVars[i]) : "";
        var key = code + ":" + variant;
        if (seen[key]) continue;
        seen[key] = true;
        var known = lookupByCode(code);
        var label = known ? known.label : code.toUpperCase();
        if (variant) label += " (" + variant + ")";
        result.push({
            code: code,
            variant: variant,
            label: label,
            shortCode: known ? known.shortCode : shortCodeFor(code),
            configured: true
        });
    }
    return result;
}

function buildCatalog(configuredList) {
    var out = [];
    var seen = {};
    var cfg = Array.isArray(configuredList) ? configuredList : [];
    for (var i = 0; i < cfg.length; i++) {
        var item = cfg[i];
        if (!item || !item.code) continue;
        var key = item.code + ":" + (item.variant || "");
        if (seen[key]) continue;
        seen[key] = true;
        out.push({
            code: item.code,
            variant: item.variant || "",
            label: item.label || item.code.toUpperCase(),
            shortCode: item.shortCode || shortCodeFor(item.code),
            configured: true
        });
    }
    for (var j = 0; j < COMMON_LAYOUTS.length; j++) {
        var c = COMMON_LAYOUTS[j];
        var ckey = c.code + ":" + c.variant;
        if (seen[ckey]) continue;
        seen[ckey] = true;
        out.push({
            code: c.code,
            variant: c.variant,
            label: c.label,
            shortCode: c.shortCode,
            configured: false
        });
    }
    return out;
}

// Merge an arbitrary layout code into the configured list, returning { list, index, layoutCsv, variantCsv }.
function ensureLayoutInList(configuredList, code, variant) {
    var c = sanitizeCode(code);
    var v = sanitizeVariant(variant);
    var list = [];
    var cfg = Array.isArray(configuredList) ? configuredList : [];
    for (var i = 0; i < cfg.length; i++) {
        if (!cfg[i] || !cfg[i].code) continue;
        list.push({
            code: cfg[i].code,
            variant: cfg[i].variant || "",
            label: cfg[i].label || cfg[i].code.toUpperCase(),
            shortCode: cfg[i].shortCode || shortCodeFor(cfg[i].code),
            configured: true
        });
    }
    var idx = -1;
    for (var j = 0; j < list.length; j++) {
        if (list[j].code === c && list[j].variant === v) {
            idx = j;
            break;
        }
    }
    if (idx < 0 && c) {
        var known = lookupByCode(c);
        var label = known ? known.label : c.toUpperCase();
        if (v) label += " (" + v + ")";
        idx = list.length;
        list.push({
            code: c,
            variant: v,
            label: label,
            shortCode: known ? known.shortCode : shortCodeFor(c),
            configured: true
        });
    }
    return {
        list: list,
        index: idx,
        layoutCsv: list.map(function (x) { return x.code; }).join(","),
        variantCsv: list.map(function (x) { return x.variant; }).join(",")
    };
}
