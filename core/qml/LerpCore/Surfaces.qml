pragma Singleton
// Signals are handled by shell.qml.
import QtQuick

QtObject {
    signal aboutRequested()
    signal settingsRequested(string pane)
    signal settingsToggleRequested()
    signal filesRequested(string path)

    function openAbout() { aboutRequested(); }
    function openSettings(pane) { settingsRequested(pane ? String(pane) : ""); }
    function toggleSettings() { settingsToggleRequested(); }
    function openFiles(path) { filesRequested(path ? String(path) : ""); }
}
