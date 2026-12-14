.pragma library

var DEFAULT_MAX = 64;

var _queue = [];
var _nextQid = 1;
var _dropped = 0;

function _isFiniteNumber(value) {
    return typeof value === "number" && isFinite(value);
}

function _asString(value) {
    return value === null || value === undefined ? "" : String(value);
}

function _asFiniteNumber(value) {
    return _isFiniteNumber(value) ? value : 0;
}

function _asUrgency(value) {
    if (!_isFiniteNumber(value))
        return 1;
    return Math.max(0, Math.min(2, Math.round(value)));
}

function _asActions(value) {
    var actions = [];
    if (!Array.isArray(value))
        return actions;
    for (var i = 0; i < value.length; i++) {
        var entry = value[i];
        if (entry)
            actions.push({ identifier: _asString(entry.identifier), label: _asString(entry.label) });
    }
    return actions;
}

function _capacity(max) {
    var n = _isFiniteNumber(max) ? Math.round(max) : DEFAULT_MAX;
    return n > 0 ? n : DEFAULT_MAX;
}

function makeRecord(fields) {
    var src = fields && typeof fields === "object" ? fields : {};
    return {
        qid: _nextQid++,
        notifReplay: true,
        app: _asString(src.app),
        summary: _asString(src.summary),
        body: _asString(src.body),
        urgency: _asUrgency(src.urgency),
        image: _asString(src.image),
        appIcon: _asString(src.appIcon),
        expireTimeout: _asFiniteNumber(src.expireTimeout),
        time: _asFiniteNumber(src.time),
        actions: _asActions(src.actions)
    };
}

function enqueue(record, max) {
    if (record) {
        _queue.push(record);
        var overflow = _queue.length - _capacity(max);
        if (overflow > 0) {
            _queue.splice(0, overflow);
            _dropped += overflow;
        }
    }
    return _queue.slice();
}

function snapshot() {
    return _queue.slice();
}

function takeAll() {
    var taken = _queue;
    _queue = [];
    return taken;
}

function clear() {
    var removed = _queue.length;
    _queue = [];
    _dropped += removed;
    return removed;
}

function size() {
    return _queue.length;
}

function dropped() {
    return _dropped;
}

function ownerMayClear(currentOwner, owner) {
    return owner === undefined || currentOwner === undefined || currentOwner === null || currentOwner === owner;
}

function _reset() {
    _queue = [];
    _nextQid = 1;
    _dropped = 0;
}
