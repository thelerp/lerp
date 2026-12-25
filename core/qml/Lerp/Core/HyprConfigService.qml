pragma Singleton

// Compositor capability helper. Input, gestures, and window placement are owned
// by lerp-settingsd + hyprlerp (`lerp-apply.lua`).
import QtQuick
import Quickshell

QtObject {
    // general:floating_placement exists only in the hyprlerp fork.
    readonly property bool windowPlacementSupported: Quickshell.env("LERP_COMPOSITOR") === "hyprlerp"
}
