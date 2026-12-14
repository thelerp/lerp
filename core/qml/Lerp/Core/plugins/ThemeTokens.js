.pragma library
.import "Placement.js" as Placement

// Theme token validation. normalize() drops unsupported keys; overlay() applies
// the result over the snapshot the host captured from the shell Theme.

var TOKEN_ORDER = [
    "accent", "dark", "fontFamily", "space", "radius", "motion", "type",
    "reduceMotion", "reduceTransparency"
];
var FLAG_TOKENS = ["dark", "reduceMotion", "reduceTransparency"];

// Keys accepted inside each object token. Motion also takes string easings.
var OBJECT_KEYS = {
    space: ["xs", "sm", "md", "lg", "xl", "xxl"],
    radius: ["sm", "md", "lg", "xl", "pill"],
    motion: ["fast", "base", "slow", "easeOut", "easeInOut"],
    type: ["caption", "small", "footnote", "body", "nav", "title", "large"]
};
var MOTION_STRING_KEYS = ["easeOut", "easeInOut"];

var hasOwn = Placement.hasOwn;
var isObject = Placement.isObject;

function isNonNegative(value) {
    return typeof value === "number" && isFinite(value) && value >= 0;
}

function contains(values, value) {
    return values.indexOf(value) >= 0;
}

function isObjectToken(name) {
    return hasOwn(OBJECT_KEYS, name);
}

function normalizeAccent(value) {
    if (typeof value !== "string")
        return null;
    var text = value.trim();
    if (!/^#([0-9a-fA-F]{3}|[0-9a-fA-F]{4}|[0-9a-fA-F]{6}|[0-9a-fA-F]{8})$/.test(text))
        return null;
    var hex = text.substring(1);
    if (hex.length === 4) {
        return "#" + hex.charAt(3) + hex.charAt(3) +
            hex.charAt(0) + hex.charAt(0) +
            hex.charAt(1) + hex.charAt(1) +
            hex.charAt(2) + hex.charAt(2);
    }
    if (hex.length === 8)
        return "#" + hex.substring(6, 8) + hex.substring(0, 6);
    return "#" + hex;
}

function validObjectItem(name, key, item) {
    if (name === "motion" && contains(MOTION_STRING_KEYS, key))
        return typeof item === "string" && item !== "";
    return contains(OBJECT_KEYS[name], key) && isNonNegative(item);
}

function normalizeObjectToken(name, value) {
    if (!isObject(value))
        return null;
    var result = {};
    var keys = Object.keys(value);
    for (var i = 0; i < keys.length; i++) {
        var item = value[keys[i]];
        // -0 is stored as 0.
        if (validObjectItem(name, keys[i], item))
            result[keys[i]] = item === 0 ? 0 : item;
    }
    return Object.keys(result).length > 0 ? result : null;
}

// Returns the cleaned value, or null when the token is not valid.
function normalizeToken(name, value) {
    if (name === "accent")
        return normalizeAccent(value);
    if (contains(FLAG_TOKENS, name))
        return typeof value === "boolean" ? value : null;
    if (name === "fontFamily")
        return typeof value === "string" && value !== "" ? value : null;
    return normalizeObjectToken(name, value);
}

function normalize(tokens) {
    var result = {};
    if (!isObject(tokens))
        return result;
    for (var i = 0; i < TOKEN_ORDER.length; i++) {
        var name = TOKEN_ORDER[i];
        if (!hasOwn(tokens, name))
            continue;
        var value = normalizeToken(name, tokens[name]);
        if (value !== null)
            result[name] = value;
    }
    return result;
}

function names(tokens) {
    var result = [];
    if (!isObject(tokens))
        return result;
    for (var i = 0; i < TOKEN_ORDER.length; i++) {
        if (hasOwn(tokens, TOKEN_ORDER[i]))
            result.push(TOKEN_ORDER[i]);
    }
    return result;
}

function clone(value) {
    if (value === null || typeof value !== "object")
        return value;
    if (Array.isArray(value)) {
        var array = [];
        for (var i = 0; i < value.length; i++)
            array[i] = clone(value[i]);
        return array;
    }
    if (Object.prototype.toString.call(value) !== "[object Object]")
        return value;
    var object = {};
    var keys = Object.keys(value);
    for (var k = 0; k < keys.length; k++)
        object[keys[k]] = clone(value[keys[k]]);
    return object;
}

// Adds the source keys to an object token in target. target[name] is already a copy.
function mergeObjectToken(target, name, source) {
    var merged = isObject(target[name]) ? target[name] : {};
    var keys = Object.keys(source);
    for (var i = 0; i < keys.length; i++)
        merged[keys[i]] = clone(source[keys[i]]);
    target[name] = merged;
}

function overlay(base, tokens) {
    var result = isObject(base) ? clone(base) : {};
    if (!isObject(tokens))
        return result;
    var keys = Object.keys(tokens);
    for (var i = 0; i < keys.length; i++) {
        var name = keys[i];
        var value = tokens[name];
        if (isObjectToken(name) && isObject(value))
            mergeObjectToken(result, name, value);
        else
            result[name] = clone(value);
    }
    return result;
}
