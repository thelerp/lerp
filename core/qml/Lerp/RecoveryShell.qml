// Minimal zero-dependency software-safe Recovery Shell.
// Launched automatically by lerp-start / lerp-shell.service if the full Lerp
// shell crashes repeatedly so the user is never stranded at an empty desktop.
pragma ComponentBehavior: Bound

import QtQuick
import Quickshell
import Quickshell.Wayland

ShellRoot {
    id: root

    readonly property string stateHome: Quickshell.env("XDG_STATE_HOME") || ((Quickshell.env("HOME") || "") + "/.local/state")
    readonly property string logPath: stateHome + "/lerp/Lerp.log"

    function runDetached(cmd) {
        Quickshell.execDetached(["sh", "-c", cmd]);
    }

    function restartShell(safeMode) {
        const prefix = safeMode ? "LERP_PLUGINS_SAFE_MODE=1 " : "";
        const script = [
            "rt=${XDG_RUNTIME_DIR:-/run/user/$(id -u)}",
            "rm -f \"$rt/lerp-shell-crash-state\" \"$rt/lerp-shell-recovery\"",
            safeMode ? "touch \"$rt/lerp-shell-safe-mode\"" : "rm -f \"$rt/lerp-shell-safe-mode\"",
            "if command -v systemctl >/dev/null 2>&1 && systemctl --user is-active lerp-shell.service >/dev/null 2>&1; then",
            "  systemctl --user reset-failed lerp-shell.service 2>/dev/null || true",
            "  systemctl --user restart --no-block lerp-shell.service",
            "else",
            "  pkill -f 'RecoveryShell\\.qml' 2>/dev/null || true",
            "  " + prefix + "lerp-start --reset-crashes >/dev/null 2>&1 &",
            "fi"
        ].join("\n");
        runDetached(script);
    }

    function openTerminal(extraCmd) {
        const tailCmd = extraCmd ? extraCmd : "";
        const script = [
            "for term in ghostty kitty foot alacritty konsole gnome-terminal wezterm xterm; do",
            "  if command -v \"$term\" >/dev/null 2>&1; then",
            tailCmd !== ""
                ? "    case \"$term\" in ghostty|kitty|foot|alacritty|xterm) exec \"$term\" -e sh -c " + JSON.stringify(tailCmd) + " ;; *) exec \"$term\" ;; esac"
                : "    exec \"$term\"",
            "  fi",
            "done"
        ].join("\n");
        runDetached(script);
    }

    Variants {
        model: Quickshell.screens

        PanelWindow {
            required property var modelData
            screen: modelData
            anchors { left: true; right: true; top: true }
            implicitHeight: 44
            exclusiveZone: 44
            color: "#ee1c1c1e"
            WlrLayershell.namespace: "lerp-recovery"
            WlrLayershell.layer: WlrLayer.Top
            WlrLayershell.keyboardFocus: WlrKeyboardFocus.None

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: "#33ffffff"
            }

            Row {
                anchors.left: parent.left
                anchors.leftMargin: 14
                anchors.verticalCenter: parent.verticalCenter
                spacing: 10

                Rectangle {
                    width: 10
                    height: 10
                    radius: 5
                    anchors.verticalCenter: parent.verticalCenter
                    color: "#ff9f0a"
                }

                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: "Lerp Shell Recovery Mode: repeated crashes detected (your open apps are safe)"
                    color: "#f5f5f7"
                    font.pixelSize: 13
                    font.weight: Font.Medium
                }
            }

            Row {
                anchors.right: parent.right
                anchors.rightMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8

                Repeater {
                    model: [
                        { label: "Restart Shell", accent: true, action: "restart" },
                        { label: "Safe Mode (No Plugins)", accent: false, action: "safe" },
                        { label: "Terminal", accent: false, action: "term" },
                        { label: "View Log", accent: false, action: "log" },
                        { label: "Log Out", accent: false, action: "logout" }
                    ]

                    Rectangle {
                        id: btnRect
                        required property var modelData
                        width: btnLabel.implicitWidth + 20
                        height: 28
                        radius: 6
                        color: btnRect.modelData.accent
                            ? (btnArea.containsMouse ? "#1a8cff" : "#0a84ff")
                            : (btnArea.containsMouse ? "#40ffffff" : "#24ffffff")

                        Text {
                            id: btnLabel
                            anchors.centerIn: parent
                            text: btnRect.modelData.label
                            color: "#ffffff"
                            font.pixelSize: 12
                            font.weight: Font.Medium
                        }

                        MouseArea {
                            id: btnArea
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                if (btnRect.modelData.action === "restart") {
                                    root.restartShell(false);
                                } else if (btnRect.modelData.action === "safe") {
                                    root.restartShell(true);
                                } else if (btnRect.modelData.action === "term") {
                                    root.openTerminal("");
                                } else if (btnRect.modelData.action === "log") {
                                    root.openTerminal("tail -n 100 -f " + JSON.stringify(root.logPath));
                                } else if (btnRect.modelData.action === "logout") {
                                    root.runDetached("hyprctl dispatch exit");
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
