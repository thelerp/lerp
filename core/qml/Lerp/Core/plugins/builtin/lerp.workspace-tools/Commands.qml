import QtQuick
import Lerp.Core

Item {
    id: entry
    property var ctx: null

    function commands() {
        return [
            { id: "cycle", title: "Cycle workspace layout", subtitle: "floating, dwindle, scrolling", icon: "layers",
              run: () => AppHelpers.runTool("lerp-workspace", ["cycle"]) },
            { id: "cycle-back", title: "Cycle workspace layout back", subtitle: "Reverse direction", icon: "layers",
              run: () => AppHelpers.runTool("lerp-workspace", ["cycle", "back"]) },
            { id: "floating", title: "Use floating layout", subtitle: "On the active workspace", icon: "layers",
              run: () => AppHelpers.runTool("lerp-workspace", ["set", "floating"]) },
            { id: "dwindle", title: "Use dwindle layout", subtitle: "On the active workspace", icon: "layers",
              run: () => AppHelpers.runTool("lerp-workspace", ["set", "dwindle"]) },
            { id: "scrolling", title: "Use scrolling layout", subtitle: "On the active workspace", icon: "layers",
              run: () => AppHelpers.runTool("lerp-workspace", ["set", "scrolling"]) }
        ];
    }
}
