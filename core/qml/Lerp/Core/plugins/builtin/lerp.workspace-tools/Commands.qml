import QtQuick
import Lerp.Core

Item {
    id: entry
    property var ctx: null

    function commands() {
        return [
            { id: "cycle", title: "Cycle workspace layout", subtitle: "dwindle to scrolling, then back", icon: "layers",
              run: () => AppHelpers.runTool("lerp-workspace", ["cycle"]) },
            { id: "cycle-back", title: "Cycle workspace layout back", subtitle: "Reverse direction", icon: "layers",
              run: () => AppHelpers.runTool("lerp-workspace", ["cycle", "back"]) },
            { id: "dwindle", title: "Use dwindle layout", subtitle: "On the active workspace", icon: "layers",
              run: () => AppHelpers.runTool("lerp-workspace", ["set", "dwindle"]) },
            { id: "scrolling", title: "Use scrolling layout", subtitle: "On the active workspace", icon: "layers",
              run: () => AppHelpers.runTool("lerp-workspace", ["set", "scrolling"]) }
        ];
    }
}
