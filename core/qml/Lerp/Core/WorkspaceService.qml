pragma Singleton

import QtQuick
import Quickshell
import Quickshell.Hyprland

Scope {
    id: root

    property int wsMin: 0
    property bool _refreshPending: false

    // Integer count changes only when the highest workspace id actually changes,
    // keeping wsIds reference-stable across switches between existing workspaces.
    readonly property int wsHighest: {
        var vals = Hyprland.workspaces.values;
        var highest = root.wsMin;
        for (var j = 0; j < vals.length; j++) {
            if (vals[j].id > highest) highest = vals[j].id;
        }
        var fw = Hyprland.focusedWorkspace;
        if (fw && fw.id > highest) highest = fw.id;
        return highest < 1 ? 1 : highest;
    }

    // Show the full numeric range through the highest workspace, including empty ones.
    readonly property var wsIds: {
        var ids = [];
        for (var id = 1; id <= root.wsHighest; id++) ids.push(id);
        return ids;
    }

    function scheduleRefresh() {
        if (_refreshPending) return;
        _refreshPending = true;
        Qt.callLater(function () {
            root._refreshPending = false;
            Hyprland.refreshWorkspaces();
        });
    }

    function occupied(id) {
        var vals = Hyprland.workspaces.values;
        for (var i = 0; i < vals.length; i++) {
            if (vals[i].id === id)
                return (vals[i].toplevels ? vals[i].toplevels.values.length : 0) > 0;
        }
        return false;
    }

    function focus(sel) {
        var s = (sel === undefined || sel === null) ? "" : String(sel);
        if (s === "" || AppHelpers.hasControlChars(s))
            return;
        Hyprland.dispatch('hl.dsp.focus({ workspace = "' + AppHelpers.luaEscape(s) + '" })');
    }

    Connections {
        target: Hyprland
        function onRawEvent(event) {
            var n = event.name;
            if (n === "moveworkspacev2" || n === "renameworkspace") {
                root.scheduleRefresh();
            }
        }
    }
}
