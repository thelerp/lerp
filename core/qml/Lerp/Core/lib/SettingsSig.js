.pragma library
// JSON-based change signatures for debounced settings writes (preserves objects and boundaries).

function value(v) {
    return v === undefined ? "undefined" : JSON.stringify(v);
}

function sig(keys, get) {
    var out = [];
    for (var i = 0; i < keys.length; i++) out.push(value(get(keys[i])));
    return out.join("|");
}

// Per-key baseline so local edits patch only keys that changed.
function snapshot(keys, get) {
    var out = {};
    for (var i = 0; i < keys.length; i++) out[keys[i]] = value(get(keys[i]));
    return out;
}

function changed(keys, get, baseline) {
    var out = {};
    for (var i = 0; i < keys.length; i++) {
        var k = keys[i], v = get(k);
        if (value(v) !== baseline[k]) out[k] = v;
    }
    return out;
}
