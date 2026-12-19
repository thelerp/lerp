pragma Singleton

import QtQuick
import Quickshell
import Quickshell.Io
import Quickshell.Hyprland
import Quickshell.Wayland
import Lerp.Files
import "lib/I18n.js" as I18n

Scope {
    id: root

    property bool shotOpen: false
    property bool shotBusy: false
    property int shotId: 0
    property string shotMode: "region"
    property string shotError: ""
    property bool shotErrorVisible: false
    property var activeWin: null
    property var frozenFrames: ({})
    property var windowRects: ({})

    readonly property int shotErrorMs: 7000
    readonly property string shotTmp: Paths.runtime("lerp-screenshots")

    property int _pendingOverlayId: 0
    property int _pendingExpected: 0
    property var _pendingFrames: ({})
    property string _portalRequestId: ""
    property string _portalMode: ""
    property var _oneshotJobs: ({})

    readonly property string _finalizeScript: [
        "d=\"$1\"; sv=\"$2\"; cl=\"$3\"; nt=\"$4\"; tmp=\"$5\"; stamp=\"$6\"",
        "[ -s \"$tmp\" ] || exit 1",
        "f=\"$tmp\"",
        "if [ \"$sv\" = 1 ]; then",
        "  { [ -z \"$d\" ] || [ \"$d\" = \"$HOME\" ]; } && d=\"$HOME/Desktop\"",
        "  case \"$d\" in '~') d=\"$HOME\";; '~/'*) d=\"$HOME/${d#'~/'}\";; esac",
        "  mkdir -p \"$d\" || exit 1",
        "  n=\"$d/Screenshot-$stamp.png\"",
        "  idx=2",
        "  while [ -e \"$n\" ]; do n=\"$d/Screenshot-$stamp-$idx.png\"; idx=$((idx + 1)); done",
        "  mv -f \"$tmp\" \"$n\" && f=\"$n\"",
        "fi",
        "if [ \"$cl\" = 1 ] && command -v wl-copy >/dev/null 2>&1; then",
        "  wl-copy --type image/png < \"$f\" >/dev/null 2>&1",
        "fi",
        "if [ \"$nt\" = 1 ] && command -v notify-send >/dev/null 2>&1; then",
        "  if [ \"$f\" = \"$tmp\" ]; then notify-send -a Lerp -- 'Screenshot copied' 'Copied to the clipboard' >/dev/null 2>&1 || true",
        "  else notify-send -a Lerp -- 'Screenshot saved' \"$f\" >/dev/null 2>&1 || true; fi",
        "fi",
        "[ \"$f\" = \"$tmp\" ] && rm -f -- \"$tmp\"",
        "true"
    ].join("\n")

    readonly property string _ocrScript: [
        "tmp=\"$1\"; trap 'rm -f -- \"$tmp\"' EXIT",
        "if ! command -v tesseract >/dev/null 2>&1; then",
        "  command -v notify-send >/dev/null 2>&1 && notify-send -a Lerp -- 'Screen OCR' 'tesseract is not installed' >/dev/null 2>&1 || true",
        "  exit 1",
        "fi",
        "text=$(tesseract \"$tmp\" stdout 2>/dev/null | sed -e 's/[[:space:]]*$//' || true)",
        "trimmed=$(printf '%s' \"$text\" | tr -s '[:space:]' ' ' | sed -e 's/^ //' -e 's/ $//')",
        "if [ -z \"$trimmed\" ]; then",
        "  command -v notify-send >/dev/null 2>&1 && notify-send -a Lerp -- 'Screen OCR' 'No text recognized in selection' >/dev/null 2>&1 || true",
        "  exit 0",
        "fi",
        "command -v wl-copy >/dev/null 2>&1 && printf '%s' \"$text\" | wl-copy >/dev/null 2>&1",
        "preview=$(printf '%.100s' \"$trimmed\")",
        "command -v notify-send >/dev/null 2>&1 && notify-send -a Lerp -- 'Copied text (OCR)' \"$preview\" >/dev/null 2>&1 || true"
    ].join("\n")

    readonly property string _qrScript: [
        "tmp=\"$1\"; trap 'rm -f -- \"$tmp\"' EXIT",
        "if ! command -v zbarimg >/dev/null 2>&1; then",
        "  command -v notify-send >/dev/null 2>&1 && notify-send -a Lerp -- 'QR Scanner' 'zbarimg is not installed' >/dev/null 2>&1 || true",
        "  exit 1",
        "fi",
        "decoded=$(zbarimg --quiet --raw \"$tmp\" 2>/dev/null | sed -e 's/[[:space:]]*$//' || true)",
        "if [ -z \"$decoded\" ]; then",
        "  command -v notify-send >/dev/null 2>&1 && notify-send -a Lerp -- 'QR Scanner' 'No QR code found in selection' >/dev/null 2>&1 || true",
        "  exit 0",
        "fi",
        "command -v wl-copy >/dev/null 2>&1 && printf '%s' \"$decoded\" | wl-copy >/dev/null 2>&1",
        "preview=$(printf '%.100s' \"$decoded\")",
        "command -v notify-send >/dev/null 2>&1 && notify-send -a Lerp -- 'QR Code Copied' \"$preview\" >/dev/null 2>&1 || true"
    ].join("\n")

    function _pad2(n) {
        return n < 10 ? ("0" + n) : String(n);
    }

    function _stampNow() {
        var now = new Date();
        return now.getFullYear() + "-" + _pad2(now.getMonth() + 1) + "-" + _pad2(now.getDate())
            + "_" + _pad2(now.getHours()) + "-" + _pad2(now.getMinutes()) + "-" + _pad2(now.getSeconds());
    }

    function _resolveSaveDir() {
        var sys = Settings.system || ({});
        var dir = sys.screenshotDir ? String(sys.screenshotDir).trim() : "";
        if (dir === "") {
            var desktop = XdgDirs.desktopDir;
            var home = Quickshell.env("HOME") || "";
            dir = (!desktop || desktop === home) ? (home + "/Desktop") : desktop;
        }
        return dir;
    }

    function _focusedScreen() {
        var screens = Quickshell.screens;
        if (!screens || screens.length === 0) return null;
        var wantName = "";
        if (Hyprland.focusedMonitor && Hyprland.focusedMonitor.name) {
            wantName = Hyprland.focusedMonitor.name;
        }
        if (wantName !== "") {
            for (var i = 0; i < screens.length; i++) {
                if (screens[i].name === wantName) return screens[i];
            }
        }
        return screens[0];
    }

    function _snapshotWindows() {
        var byScreen = {};
        try { Hyprland.refreshToplevels(); } catch (e) {}
        try { Hyprland.refreshMonitors(); } catch (e) {}

        var mons = (Hyprland.monitors && Hyprland.monitors.values) ? Hyprland.monitors.values : [];
        var monById = {};
        var monByName = {};
        for (var i = 0; i < mons.length; i++) {
            var m = mons[i];
            if (!m) continue;
            var ipcM = m.lastIpcObject || ({});
            var activeWs = (m.activeWorkspace && m.activeWorkspace.id !== undefined)
                ? m.activeWorkspace.id
                : (ipcM.activeWorkspace ? ipcM.activeWorkspace.id : -1);
            var entry = {
                id: m.id,
                name: m.name,
                x: m.x !== undefined ? m.x : (ipcM.x || 0),
                y: m.y !== undefined ? m.y : (ipcM.y || 0),
                activeWs: activeWs
            };
            monById[m.id] = entry;
            monByName[m.name] = entry;
            byScreen[m.name] = [];
        }

        var tops = (Hyprland.toplevels && Hyprland.toplevels.values) ? Hyprland.toplevels.values : [];
        for (var j = 0; j < tops.length; j++) {
            var ht = tops[j];
            if (!ht) continue;
            var ipc = ht.lastIpcObject || ({});
            if (ipc.mapped === false || ipc.hidden === true || ipc.minimized === true) continue;
            if (!ipc.at || ipc.at.length < 2 || !ipc.size || ipc.size.length < 2) continue;
            if (ipc.size[0] <= 0 || ipc.size[1] <= 0) continue;

            var mon = (ht.monitor && monByName[ht.monitor.name])
                ? monByName[ht.monitor.name]
                : (ipc.monitor !== undefined ? monById[ipc.monitor] : null);
            if (!mon) continue;

            var wsId = (ht.workspace && ht.workspace.id !== undefined)
                ? ht.workspace.id
                : (ipc.workspace ? ipc.workspace.id : -1);
            if (wsId !== mon.activeWs) continue;

            byScreen[mon.name].push({
                toplevel: ht.wayland || null,
                x: ipc.at[0] - mon.x,
                y: ipc.at[1] - mon.y,
                w: ipc.size[0],
                h: ipc.size[1],
                title: String(ht.title || ipc.title || ""),
                appId: String(ipc.class || ipc.initialClass || ""),
                floating: !!ipc.floating,
                focusOrder: ipc.focusHistoryID !== undefined ? ipc.focusHistoryID : j
            });
        }

        var names = Object.keys(byScreen);
        for (var k = 0; k < names.length; k++) {
            byScreen[names[k]].sort(function(a, b) {
                if (a.floating !== b.floating) return a.floating ? -1 : 1;
                return a.focusOrder - b.focusOrder;
            });
        }
        return byScreen;
    }

    function frameFor(screenName) {
        return (frozenFrames && frozenFrames[screenName]) ? frozenFrames[screenName] : null;
    }

    function windowsFor(screenName) {
        return (windowRects && windowRects[screenName]) ? windowRects[screenName] : [];
    }

    function _releaseFrameMap(map, keepFrame) {
        if (!map) return;
        var keys = Object.keys(map);
        for (var i = 0; i < keys.length; i++) {
            var f = map[keys[i]];
            if (f && f !== keepFrame) {
                try { f.release(); } catch (e) {}
                try { f.destroy(); } catch (e) {}
            }
        }
    }

    function _replyPortalCancelled() {
        var reqId = _portalRequestId;
        var pMode = _portalMode;
        _portalRequestId = "";
        _portalMode = "";
        if (reqId === "") return;
        if (pMode === "portal_color") PortalBridge.sendPickColorResult(reqId, false, 0, 0, 0);
        else PortalBridge.sendScreenshotResult(reqId, false, "");
    }

    function _closeOverlay(keepFrame, keepPortal) {
        var oldFrames = frozenFrames;
        shotOpen = false;
        frozenFrames = ({});
        windowRects = ({});
        _releaseFrameMap(oldFrames, keepFrame || null);
        if (!keepPortal) _replyPortalCancelled();
    }

    function _cancelPendingOverlay() {
        if (_pendingOverlayId === 0) return;
        _pendingOverlayId = 0;
        _pendingExpected = 0;
        var stale = _pendingFrames;
        _pendingFrames = ({});
        _releaseFrameMap(stale, null);
        shotBusy = false;
    }

    function _deliverFile(tmpPath, mode, portalReqId) {
        if (mode === "portal") {
            if (portalReqId !== "") {
                PortalBridge.sendScreenshotResult(portalReqId, true, "file://" + tmpPath);
            }
            return;
        }
        if (mode === "ocr") {
            Quickshell.execDetached(["sh", "-c", _ocrScript, "sh", tmpPath]);
            return;
        }
        if (mode === "qr") {
            Quickshell.execDetached(["sh", "-c", _qrScript, "sh", tmpPath]);
            return;
        }
        shotFinish("@", tmpPath);
    }

    function _exportFrame(frame, cropRect, mode, portalReqId) {
        if (!frame || !frame.valid) {
            if (portalReqId !== "") PortalBridge.sendScreenshotResult(portalReqId, false, "");
            shotFailure(I18n.tr("Could not export captured frame."));
            return;
        }

        if (mode !== "ocr" && mode !== "qr" && mode !== "color" && mode !== "portal_color") {
            AppHelpers.playSound("shutter", 0.8);
        }

        var outPath = (mode === "portal")
            ? (shotTmp + "/lerp-portal-shot-" + Date.now() + "-" + shotId + ".png")
            : (shotTmp + "/lerp-screenshot-out-" + Date.now() + "-" + shotId + ".png");

        var onSaved = function(path, ok, error) {
            try { frame.saved.disconnect(onSaved); } catch (e) {}
            try { frame.destroy(); } catch (e) {}
            if (!ok) {
                if (portalReqId !== "") PortalBridge.sendScreenshotResult(portalReqId, false, "");
                shotFailure(I18n.tr("Screenshot failed: ") + (error || I18n.tr("PNG export failed.")));
                return;
            }
            _deliverFile(path, mode, portalReqId);
        };

        frame.saved.connect(onSaved);
        frame.saveToFile(outPath, cropRect || Qt.rect(0, 0, 0, 0), 1);
        // saveToFile() already captured a shared_ptr to the WlBuffer synchronously; drop the QML ref immediately.
        frame.release();
    }

    function shotFinish(geom, tmpPath) {
        var tmp = tmpPath || "";
        if (tmp === "") {
            shotScreen("");
            return;
        }
        var sys = Settings.system || ({});
        var dir = _resolveSaveDir();
        var clip = sys.screenshotClipboard !== false;
        var save = sys.screenshotSave !== false || !clip;
        var notify = sys.screenshotNotify !== false;
        shotError = "";
        shotErrorVisible = false;
        Quickshell.execDetached([
            "sh", "-c", _finalizeScript, "sh",
            dir, save ? "1" : "0", clip ? "1" : "0", notify ? "1" : "0",
            tmp, _stampNow()
        ]);
    }

    function shotFailure(message) {
        var text = String(message || "");
        _cancelPendingOverlay();
        _closeOverlay(null, false);
        shotError = text;
        shotErrorVisible = text !== "";
        if (text === "") return;
        console.warn("[screenshot] " + text);
        shotErrorTimer.restart();
        NotificationService.post("Screenshot failed", text);
    }

    function shotStart(mode, portalReqId) {
        var wantMode = mode ? String(mode) : "region";
        var reqId = portalReqId ? String(portalReqId) : "";

        // Re-pressing PrintScreen while open cleanly cancels.
        if (shotOpen && reqId === "") {
            shotClose();
            return;
        }
        // Recover immediately if a previous capture was still pending.
        if (shotBusy) {
            capturer.cancel();
            _cancelPendingOverlay();
            _replyPortalCancelled();
        }
        if (shotOpen) {
            _closeOverlay(null, false);
        }

        var screens = Quickshell.screens;
        if (!screens || screens.length === 0) {
            if (reqId !== "") {
                if (wantMode === "portal_color") PortalBridge.sendPickColorResult(reqId, false, 0, 0, 0);
                else PortalBridge.sendScreenshotResult(reqId, false, "");
            }
            return;
        }

        shotError = "";
        shotErrorVisible = false;
        shotMode = wantMode;
        _portalRequestId = reqId;
        _portalMode = reqId !== "" ? wantMode : "";
        windowRects = _snapshotWindows();

        shotId++;
        shotBusy = true;
        _pendingOverlayId = shotId;
        _pendingExpected = screens.length;
        _pendingFrames = ({});

        for (var i = 0; i < screens.length; i++) {
            capturer.capture(screens[i], false, "overlay:" + shotId + ":" + screens[i].name);
        }
    }

    function shotScreen(portalReqId) {
        var screen = _focusedScreen();
        var reqId = portalReqId ? String(portalReqId) : "";
        if (!screen) {
            if (reqId !== "") PortalBridge.sendScreenshotResult(reqId, false, "");
            shotFailure(I18n.tr("No active monitor found."));
            return;
        }
        shotError = "";
        shotErrorVisible = false;
        shotId++;
        var tag = "oneshot:" + shotId;
        var next = Object.assign({}, _oneshotJobs);
        next[tag] = { mode: reqId !== "" ? "portal" : "screen", portalReqId: reqId, cropRect: Qt.rect(0, 0, 0, 0) };
        _oneshotJobs = next;
        capturer.capture(screen, false, tag);
    }

    function shot(region) {
        if (region === "sel") shotStart("region", "");
        else if (region === "ocr") shotStart("ocr", "");
        else if (region === "qr") shotStart("qr", "");
        else if (region === "color") shotStart("color", "");
        else shotScreen("");
    }

    function shotWindow(aw) {
        var tl = ToplevelManager.activeToplevel;
        if (tl) {
            shotError = "";
            shotErrorVisible = false;
            shotId++;
            var tag = "oneshot:" + shotId;
            var next = Object.assign({}, _oneshotJobs);
            next[tag] = { mode: "window", portalReqId: "", cropRect: Qt.rect(0, 0, 0, 0) };
            _oneshotJobs = next;
            capturer.capture(tl, false, tag);
            return;
        }
        // Fallback when no Wayland foreign toplevel handle is active: capture the active screen.
        shotScreen("");
    }

    function commitRegion(screenName, cropRect) {
        var frame = frameFor(screenName);
        var mode = shotMode;
        var reqId = _portalRequestId;
        _portalRequestId = "";
        _portalMode = "";
        _closeOverlay(frame, true);
        _exportFrame(frame, cropRect, mode, reqId);
    }

    function commitWindow(toplevel, fallbackScreenName, fallbackCropRect) {
        var mode = shotMode;
        var reqId = _portalRequestId;
        _portalRequestId = "";
        _portalMode = "";

        if (toplevel && mode !== "ocr" && mode !== "qr") {
            _closeOverlay(null, true);
            shotId++;
            var tag = "oneshot:" + shotId;
            var next = Object.assign({}, _oneshotJobs);
            next[tag] = {
                mode: mode === "portal" ? "portal" : "window",
                portalReqId: reqId,
                cropRect: Qt.rect(0, 0, 0, 0)
            };
            _oneshotJobs = next;
            capturer.capture(toplevel, false, tag);
            return;
        }

        // Clean crop fallback for OCR/QR or windows without a toplevel export handle.
        var frame = frameFor(fallbackScreenName);
        _closeOverlay(frame, true);
        _exportFrame(frame, fallbackCropRect, mode, reqId);
    }

    function commitColor(screenName, pxX, pxY) {
        var frame = frameFor(screenName);
        var mode = shotMode;
        var reqId = _portalRequestId;
        _portalRequestId = "";
        _portalMode = "";
        _closeOverlay(frame, true);

        if (!frame || !frame.valid) {
            if (reqId !== "") PortalBridge.sendPickColorResult(reqId, false, 0, 0, 0);
            return;
        }

        var targetX = Math.round(pxX);
        var targetY = Math.round(pxY);
        var onSampled = function(x, y, color, ok) {
            if (x !== targetX || y !== targetY) return;
            try { frame.pixelSampled.disconnect(onSampled); } catch (e) {}
            try { frame.destroy(); } catch (e) {}
            if (!ok) {
                if (reqId !== "") PortalBridge.sendPickColorResult(reqId, false, 0, 0, 0);
                shotFailure(I18n.tr("Could not sample screen pixel."));
                return;
            }
            if (mode === "portal_color" && reqId !== "") {
                PortalBridge.sendPickColorResult(reqId, true, color.r, color.g, color.b);
                return;
            }
            var r = Math.round(color.r * 255);
            var g = Math.round(color.g * 255);
            var b = Math.round(color.b * 255);
            var hex = "#" + ((1 << 24) + (r << 16) + (g << 8) + b).toString(16).slice(1).toUpperCase();
            Quickshell.execDetached([
                "sh", "-c",
                "command -v wl-copy >/dev/null 2>&1 && printf '%s' \"$1\" | wl-copy >/dev/null 2>&1",
                "sh", hex
            ]);
            NotificationService.post("Color Picked", hex + "  (rgb(" + r + ", " + g + ", " + b + "))");
        };

        frame.pixelSampled.connect(onSampled);
        frame.samplePixel(targetX, targetY);
        frame.release();
    }

    function shotClose() {
        _cancelPendingOverlay();
        _closeOverlay(null, false);
    }

    IpcHandler {
        target: "screenshot"
        function region(): void { root.shotStart("region", ""); }
        function screen(): void { root.shotScreen(""); }
        function window(): void { root.shotWindow(root.activeWin); }
        function ocr(): void { root.shotStart("ocr", ""); }
        function qr(): void { root.shotStart("qr", ""); }
        function color(): void { root.shotStart("color", ""); }
    }

    Connections {
        target: PortalBridge
        function onScreenshotRequested(payload) {
            var reqId = payload && payload.requestId ? String(payload.requestId) : "";
            var interactive = !!(payload && payload.interactive);
            if (interactive) root.shotStart("portal", reqId);
            else root.shotScreen(reqId);
        }
        function onPickColorRequested(payload) {
            var reqId = payload && payload.requestId ? String(payload.requestId) : "";
            root.shotStart("portal_color", reqId);
        }
        function onPromptClosed(requestId) {
            if (root._portalRequestId !== "" && root._portalRequestId === String(requestId || "")) {
                root._portalRequestId = "";
                root._portalMode = "";
                root.shotClose();
            }
        }
    }

    Timer {
        id: shotErrorTimer
        interval: root.shotErrorMs
        onTriggered: root.shotErrorVisible = false
    }

    ScreencopyCapture {
        id: capturer
        timeoutMs: 4000

        onCaptured: (frame, tag) => {
            if (tag.indexOf("overlay:") === 0) {
                var rest = tag.slice(8);
                var sep = rest.indexOf(":");
                var id = parseInt(rest.slice(0, sep), 10);
                var screenName = rest.slice(sep + 1);
                if (id !== root._pendingOverlayId) {
                    try { frame.release(); frame.destroy(); } catch (e) {}
                    return;
                }
                var map = Object.assign({}, root._pendingFrames);
                map[screenName] = frame;
                root._pendingFrames = map;

                if (Object.keys(map).length >= root._pendingExpected) {
                    root._pendingOverlayId = 0;
                    root._pendingExpected = 0;
                    root._pendingFrames = ({});
                    root.frozenFrames = map;
                    root.shotBusy = false;
                    root.shotOpen = true;
                }
                return;
            }

            if (root._oneshotJobs[tag]) {
                var job = root._oneshotJobs[tag];
                var copy = Object.assign({}, root._oneshotJobs);
                delete copy[tag];
                root._oneshotJobs = copy;
                root._exportFrame(frame, job.cropRect, job.mode, job.portalReqId);
                return;
            }

            try { frame.release(); frame.destroy(); } catch (e) {}
        }

        onFailed: (error, tag) => {
            if (tag.indexOf("overlay:") === 0) {
                var rest = tag.slice(8);
                var sep = rest.indexOf(":");
                var id = parseInt(rest.slice(0, sep), 10);
                if (id !== root._pendingOverlayId) return;
                capturer.cancel();
                root.shotFailure(I18n.tr("Region capture failed: ") + (error || I18n.tr("could not snapshot the screen.")));
                return;
            }

            if (root._oneshotJobs[tag]) {
                var job = root._oneshotJobs[tag];
                var copy = Object.assign({}, root._oneshotJobs);
                delete copy[tag];
                root._oneshotJobs = copy;
                if (job.portalReqId !== "") {
                    PortalBridge.sendScreenshotResult(job.portalReqId, false, "");
                }
                root.shotFailure(I18n.tr("Screenshot failed: ") + (error || I18n.tr("could not capture the screen.")));
            }
        }
    }
}
