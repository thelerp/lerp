//@ pragma DropExpensiveFonts
// Minimal fallback greeter UI bundled with the backend so `greeter` can still
// boot and authenticate even if no themed frontend (e.g. mac) is installed.
import QtQuick
import Quickshell
import Quickshell.Wayland
import Lerp.Greeter

ShellRoot {
    id: root

    GreeterBackend { id: backend }

    Component.onCompleted: {
        if ("watchFiles" in Quickshell) Quickshell.watchFiles = false;
    }

    Variants {
        model: Quickshell.screens
        PanelWindow {
            required property var modelData
            screen: modelData
            anchors { top: true; bottom: true; left: true; right: true }
            exclusionMode: ExclusionMode.Ignore
            color: "#111216"
            WlrLayershell.layer: WlrLayer.Overlay
            WlrLayershell.namespace: "lerp-greeter"
            WlrLayershell.keyboardFocus: WlrKeyboardFocus.Exclusive

            FocusScope {
                id: scope
                anchors.fill: parent
                focus: true
                Accessible.role: Accessible.Dialog
                Accessible.name: backend.activeDisplayName || "Sign In"

                Component.onCompleted: {
                    if (backend.customUserMode && !backend.customUsername)
                        userInput.forceActiveFocus();
                    else
                        secretInput.forceActiveFocus();
                }

                Connections {
                    target: backend

                    function onCustomUserModeChanged() {
                        if (backend.customUserMode)
                            userInput.forceActiveFocus();
                        else
                            secretInput.forceActiveFocus();
                    }
                }

                Column {
                    anchors.centerIn: parent
                    spacing: 12
                    width: 280

                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: backend.activeDisplayName || "Sign In"
                        color: "white"
                        font.pixelSize: 18
                        font.weight: Font.DemiBold
                        Accessible.role: Accessible.Heading
                        Accessible.name: text
                    }

                    Rectangle {
                        visible: backend.customUserMode
                        width: parent.width
                        height: 36
                        radius: 8
                        color: "#1e2028"
                        border.width: 1
                        border.color: userInput.activeFocus ? "#6c7ef4" : "#3a3d4a"

                        TextInput {
                            id: userInput
                            anchors.fill: parent
                            anchors.margins: 8
                            verticalAlignment: Text.AlignVCenter
                            color: "white"
                            enabled: !backend.busy
                            activeFocusOnTab: true
                            text: backend.customUsername
                            onTextEdited: backend.setCustomUsername(text)
                            onAccepted: secretInput.forceActiveFocus()
                            Accessible.role: Accessible.EditableText
                            Accessible.name: "Username"
                            KeyNavigation.tab: secretInput
                            Keys.onEscapePressed: if (backend.preview) backend.exitPreview(); else backend.cancelAuth()
                        }

                        Text {
                            anchors.fill: parent
                            anchors.margins: 8
                            verticalAlignment: Text.AlignVCenter
                            text: "Username"
                            color: "#6b7080"
                            visible: !userInput.text
                        }
                    }

                    Rectangle {
                        width: parent.width
                        height: 36
                        radius: 8
                        color: "#1e2028"
                        border.width: 1
                        border.color: secretInput.activeFocus ? "#6c7ef4" : "#3a3d4a"

                        TextInput {
                            id: secretInput
                            anchors.fill: parent
                            anchors.margins: 8
                            verticalAlignment: Text.AlignVCenter
                            color: "white"
                            enabled: !backend.busy
                            activeFocusOnTab: true
                            echoMode: backend.echoInput ? TextInput.Normal : TextInput.Password
                            focus: true
                            text: backend.input
                            onTextEdited: backend.input = text
                            onAccepted: backend.submit()
                            Accessible.role: Accessible.EditableText
                            Accessible.passwordEdit: !backend.echoInput
                            Accessible.name: backend.promptMessage || "Password"
                            KeyNavigation.tab: nextUserBtn.visible ? nextUserBtn
                                : (otherUserBtn.visible ? otherUserBtn
                                : (sessionBtn.visible ? sessionBtn
                                : (backend.customUserMode ? userInput : secretInput)))
                            KeyNavigation.backtab: backend.customUserMode ? userInput : secretInput
                            Keys.onEscapePressed: if (backend.preview) backend.exitPreview(); else backend.cancelAuth()
                        }

                        Text {
                            anchors.fill: parent
                            anchors.margins: 8
                            verticalAlignment: Text.AlignVCenter
                            text: backend.promptMessage || "Password"
                            color: "#6b7080"
                            visible: !secretInput.text
                        }
                    }

                    Row {
                        anchors.horizontalCenter: parent.horizontalCenter
                        spacing: 8

                        Rectangle {
                            id: nextUserBtn
                            visible: backend.users.length > 1 || (backend.customUserMode && backend.users.length > 0)
                            height: 28
                            width: nextUserLabel.implicitWidth + 16
                            radius: 6
                            color: "#1e2028"
                            border.width: 1
                            border.color: activeFocus ? "#6c7ef4" : "#3a3d4a"
                            activeFocusOnTab: visible && !backend.busy
                            Accessible.role: Accessible.Button
                            Accessible.name: nextUserLabel.text
                            KeyNavigation.tab: otherUserBtn.visible ? otherUserBtn
                                : (sessionBtn.visible ? sessionBtn
                                : (backend.customUserMode ? userInput : secretInput))
                            KeyNavigation.backtab: secretInput

                            function trigger() {
                                if (backend.busy) return;
                                var nextIdx = backend.customUserMode
                                    ? Math.max(0, backend.userIndex)
                                    : (backend.userIndex + 1) % backend.users.length;
                                backend.selectUserByIndex(nextIdx);
                            }

                            Keys.onReturnPressed: trigger()
                            Keys.onEnterPressed: trigger()
                            Keys.onSpacePressed: trigger()

                            Text {
                                id: nextUserLabel
                                anchors.centerIn: parent
                                text: backend.customUserMode ? "Users" : "Next User"
                                color: "#d0d4e0"
                                font.pixelSize: 12
                            }

                            MouseArea {
                                anchors.fill: parent
                                enabled: !backend.busy
                                onClicked: nextUserBtn.trigger()
                            }
                        }

                        Rectangle {
                            id: otherUserBtn
                            visible: backend.users.length > 0 && !backend.customUserMode
                            height: 28
                            width: otherUserLabel.implicitWidth + 16
                            radius: 6
                            color: "#1e2028"
                            border.width: 1
                            border.color: activeFocus ? "#6c7ef4" : "#3a3d4a"
                            activeFocusOnTab: visible && !backend.busy
                            Accessible.role: Accessible.Button
                            Accessible.name: otherUserLabel.text
                            KeyNavigation.tab: sessionBtn.visible ? sessionBtn
                                : (backend.customUserMode ? userInput : secretInput)
                            KeyNavigation.backtab: nextUserBtn.visible ? nextUserBtn : secretInput

                            function trigger() {
                                if (!backend.busy) backend.enterCustomUserMode();
                            }

                            Keys.onReturnPressed: trigger()
                            Keys.onEnterPressed: trigger()
                            Keys.onSpacePressed: trigger()

                            Text {
                                id: otherUserLabel
                                anchors.centerIn: parent
                                text: "Other User"
                                color: "#d0d4e0"
                                font.pixelSize: 12
                            }

                            MouseArea {
                                anchors.fill: parent
                                enabled: !backend.busy
                                onClicked: otherUserBtn.trigger()
                            }
                        }

                        Rectangle {
                            id: sessionBtn
                            visible: backend.sessions.length > 0
                            height: 28
                            width: sessionLabel.implicitWidth + 16
                            radius: 6
                            color: "#1e2028"
                            border.width: 1
                            border.color: activeFocus ? "#6c7ef4" : "#3a3d4a"
                            activeFocusOnTab: visible && !backend.busy && backend.sessions.length > 1
                            Accessible.role: Accessible.Button
                            Accessible.name: "Session: " + sessionLabel.text
                            KeyNavigation.tab: backend.customUserMode ? userInput : secretInput
                            KeyNavigation.backtab: otherUserBtn.visible ? otherUserBtn
                                : (nextUserBtn.visible ? nextUserBtn : secretInput)

                            function trigger() {
                                if (!backend.busy && backend.sessions.length > 1)
                                    backend.selectSession((backend.sessionIndex + 1) % backend.sessions.length);
                            }

                            Keys.onReturnPressed: trigger()
                            Keys.onEnterPressed: trigger()
                            Keys.onSpacePressed: trigger()

                            Text {
                                id: sessionLabel
                                anchors.centerIn: parent
                                text: backend.activeSession ? backend.activeSession.name : ""
                                color: "#d0d4e0"
                                font.pixelSize: 12
                            }

                            MouseArea {
                                anchors.fill: parent
                                enabled: !backend.busy && backend.sessions.length > 1
                                onClicked: sessionBtn.trigger()
                            }
                        }
                    }

                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: parent.width
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                        text: backend.errorMessage || backend.infoMessage || (backend.activeSession ? backend.activeSession.name : "")
                        color: backend.errorMessage ? "#ff6961" : "#9ea2b0"
                        font.pixelSize: 12
                        Accessible.role: backend.errorMessage ? Accessible.AlertMessage : Accessible.StaticText
                        Accessible.name: text
                    }
                }
            }
        }
    }
}
