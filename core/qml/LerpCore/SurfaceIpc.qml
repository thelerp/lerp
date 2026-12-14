import QtQuick
import Quickshell.Io

// Fire-and-forget IPC routes into mounted windows. The adapter keeps no state.
// A missing surface drops the call, so a partial mount stays inert.
Item {
    id: surfaceIpc
    visible: false
    implicitWidth: 0
    implicitHeight: 0

    required property var bar
    required property var dock

    // "<target>.<method>" -> [surface slot, action(surface, arguments)]
    readonly property var _routes: ({
        "notifications.open": ["bar", function (s, a) { s.notifPopRequest(true) }],
        "notifications.close": ["bar", function (s, a) { s.notifPopRequest(false) }],
        "notifications.clear": ["bar", function (s, a) { s.notifClearAnimated() }],
        "notifications.dismiss": ["bar", function (s, a) { s.notifDelete(a[0]) }],
        "glass.captures": ["dock", function (s, a) { s.windowCapture = a[0] }]
    })

    function _dispatch(route, args) {
        var entry = _routes[route]
        if (entry === undefined)
            return
        var target = entry[0] === "bar" ? bar : dock
        if (!target)
            return
        entry[1](target, args)
    }

    IpcHandler {
        target: "notifications"
        function open(): void { surfaceIpc._dispatch("notifications.open", []) }
        function close(): void { surfaceIpc._dispatch("notifications.close", []) }
        function clear(): void { surfaceIpc._dispatch("notifications.clear", []) }
        function dismiss(id: int): void { surfaceIpc._dispatch("notifications.dismiss", [id]) }
    }

    IpcHandler {
        target: "gaming"
        function toggle(): void { GamingService.setGamingMode(!GamingService.gaming) }
        function on(): void { GamingService.setGamingMode(true) }
        function off(): void { GamingService.setGamingMode(false); GamingService.gamingAutoActive = false }
    }

    IpcHandler {
        target: "glass"
        function captures(on: bool): void { surfaceIpc._dispatch("glass.captures", [on]) }
    }
}
