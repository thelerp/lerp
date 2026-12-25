pragma Singleton

import QtQuick
import Quickshell
import Quickshell.Io
import Lerp.System

Scope {
    id: root

    property real brightness: 0.5
    // "bl" = laptop backlight, "ddc" = external monitor (ddcutil), "none"
    property string brightMode: "bl"
    property real brightPending: -1
    property bool brightKnown: false
    property bool kbdBusy: false
    property var quietOsd: null

    readonly property string brightScript: Paths.asset("brightness.sh")

    signal osdRequested(string kind, real value)

    function osdQuiet(kind, ms) {
        if (typeof root.quietOsd === "function") root.quietOsd(kind, ms);
    }

    function applyNativeBrightness() {
        if (!Brightness.available) return false;
        brightMode = "bl";
        brightKnown = true;
        brightness = Brightness.value;
        return true;
    }

    function refreshBrightness() {
        if (applyNativeBrightness()) {
            Brightness.refresh();
            return;
        }
        // DDC reads take ~1s and contend with writes, so read once and skip while writing.
        if (brightMode === "ddc" && brightKnown) return;
        if (brightProc.running || brightSet.running || brightApply.running || brightPending >= 0) return;
        if (!brightKnown) brightProc.running = true;
    }

    function setBrightness(v) {
        osdQuiet("brightness", 1800);
        brightness = Math.max(0.01, Math.min(1, v));
        brightApply.restart();
    }

    function hwBrightness(d) {
        var next = Math.max(0.01, Math.min(1, Math.round((brightness + d) * 100) / 100));
        var changed = next !== brightness;
        brightness = next;
        brightApply.restart();
        if (!changed) osdRequested("brightness", brightness);
    }

    function applyBrightnessViaScript(v) {
        if (brightSet.running) root.brightPending = v / 100;
        else {
            brightSet.pct = v;
            brightSet.running = true;
        }
    }

    function hwKeyboard(d) {
        if (kbdBusy) return;
        var st = Brightness.kbdBacklightStatus();
        if (!st || !st.available) return;
        var cur = Number(st.percent) || 0;
        var next = Math.max(0, Math.min(100, cur + (d > 0 ? 10 : -10)));
        kbdBusy = true;
        Brightness.setKbdBacklight(next);
    }

    onBrightnessChanged: osdRequested("brightness", brightness)

    Connections {
        target: Brightness
        function onChanged() { root.applyNativeBrightness(); }
        function onSetBrightnessFailed(percent, error) { root.applyBrightnessViaScript(percent); }
        function onKbdBacklightChanged() {
            root.kbdBusy = false;
            var after = Brightness.kbdBacklightStatus();
            root.osdRequested("keyboard", Math.max(0, Math.min(1, (Number(after.percent) || 0) / 100)));
        }
        function onKbdBacklightFailed(percent, error) {
            root.kbdBusy = false;
        }
    }

    Process {
        id: brightProc
        command: ["sh", root.brightScript, "get"]
        stdout: StdioCollector {
            onStreamFinished: {
                var f = text.trim().split(" ");
                if (f.length < 2) return;
                root.brightMode = f[0];
                root.brightKnown = true;
                var p = parseInt(f[1]);
                if (!isNaN(p) && f[0] !== "none") root.brightness = p / 100;
            }
        }
    }

    Process {
        id: brightSet
        property int pct: 50
        command: ["sh", root.brightScript, "set", String(pct)]
        onRunningChanged: {
            if (running || root.brightPending < 0) return;
            pct = Math.round(root.brightPending * 100);
            root.brightPending = -1;
            running = true;
        }
        onExited: if (root.brightMode === "bl") Brightness.refresh()
    }

    Timer {
        id: brightApply
        interval: 40
        onTriggered: {
            var v = Math.max(1, Math.round(root.brightness * 100));
            if (root.brightMode === "bl" && Brightness.available) {
                Brightness.setBrightness(v);
                return;
            }
            root.applyBrightnessViaScript(v);
        }
    }

    Component.onCompleted: {
        if (!applyNativeBrightness()) brightProc.running = true;
    }
}
