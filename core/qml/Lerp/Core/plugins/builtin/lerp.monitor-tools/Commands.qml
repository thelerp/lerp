import QtQuick
import Lerp.Core

Item {
    id: entry
    property var ctx: null

    function commands() {
        return [
            { id: "external-only", title: "Use external displays only", subtitle: "Disable the built-in panel while an external output is active", icon: "monitor",
              run: () => AppHelpers.runTool("lerp-monitor", ["external-only"]) },
            { id: "internal-on", title: "Turn built-in display on", subtitle: "Re-enable the laptop panel", icon: "monitor",
              run: () => AppHelpers.runTool("lerp-monitor", ["internal", "on"]) },
            { id: "internal-off", title: "Turn built-in display off", subtitle: "Keep at least one other display enabled", icon: "monitor",
              run: () => AppHelpers.runTool("lerp-monitor", ["internal", "off"]) },
            { id: "internal-toggle", title: "Toggle built-in display", subtitle: "On or off, whichever is the current state", icon: "monitor",
              run: () => AppHelpers.runTool("lerp-monitor", ["internal", "toggle"]) },
            { id: "recover", title: "Recover a blank display", subtitle: "Re-apply preferred mode to an enabled 0x0 output", icon: "return",
              run: () => AppHelpers.runTool("lerp-monitor", ["recover"]) }
        ];
    }
}
