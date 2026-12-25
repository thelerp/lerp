pragma Singleton

// Read-only compositor monitor observer for the shell (`Bar`, `PluginMenu`, `PluginPanel`, `LiveStateIpc`).
// Display configuration, preview, rollback, and persistence (`displays.json`) are owned directly by `hyprlerp`.
import QtQml
import QtQuick
import Quickshell
import Quickshell.Hyprland
import Quickshell.Io
import Lerp.Files
import Lerp.System

Scope {
    id: service

    property var displays: ({})
    property var monList: []
    property string monitorPrimary: (Settings.dock && Settings.dock.monitor) ? String(Settings.dock.monitor) : ""
    property int _refreshReqId: 0
    property int _initRefreshAttempts: 0

    readonly property string statePath: Paths.state("lerp/displays.json")

    FileView {
        id: stateFile
        path: service.statePath
        printErrors: false
        watchChanges: true
        onLoaded: service.readState(stateFile.text())
        onLoadFailed: service.refresh()
    }

    Timer {
        id: refreshSoon
        interval: 250
        onTriggered: service.refresh()
    }

    Connections {
        target: Hyprland
        ignoreUnknownSignals: true
        function onRawEvent(event) {
            var name = event && event.name ? String(event.name) : "";
            if (name === "configreloaded" || name === "monitoradded" || name === "monitoraddedv2"
                    || name === "monitorremoved" || name === "monitorremovedv2")
                refreshSoon.restart();
        }
    }

    Connections {
        target: HyprlandRequest
        function onFinished(requestId, reply, ok) {
            if (requestId !== service._refreshReqId)
                return;
            service._refreshReqId = 0;
            if (!ok) {
                if (service.monList.length === 0 && service._initRefreshAttempts < 6) {
                    service._initRefreshAttempts++;
                    refreshSoon.restart();
                }
                return;
            }
            service._initRefreshAttempts = 0;
            try {
                var parsed = JSON.parse(reply);
                if (Array.isArray(parsed))
                    service.monList = parsed;
            } catch (failure) {
                // Keep the previous snapshot.
            }
        }
    }

    function readState(text) {
        try {
            var parsed = JSON.parse(text);
            if (parsed && typeof parsed === "object" && !Array.isArray(parsed)) {
                displays = parsed;
                if (typeof parsed.primary === "string" && parsed.primary !== "")
                    monitorPrimary = parsed.primary;
            }
        } catch (failure) {
            // Keep existing snapshot; hyprlerp owns displays.json.
        }
        refresh();
    }

    function refresh() {
        if (service._refreshReqId > 0)
            HyprlandRequest.cancel(service._refreshReqId);
        service._refreshReqId = HyprlandRequest.requestAsync(Hyprland.requestSocketPath, "j/monitors all");
    }

    function primaryScreen() {
        var screens = Quickshell.screens;
        if (!screens || screens.length === 0)
            return null;
        if (monitorPrimary) {
            for (var i = 0; i < screens.length; i++) {
                if (screens[i].name === monitorPrimary)
                    return screens[i];
            }
        }
        return screens[0];
    }

    function setPrimary(name) {
        monitorPrimary = String(name || "");
        Settings.patch("dock", { monitor: monitorPrimary });
    }
}
