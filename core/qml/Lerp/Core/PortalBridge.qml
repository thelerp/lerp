pragma Singleton
pragma ComponentBehavior: Bound

import QtQuick
import Quickshell
import Quickshell.Io
import Quickshell.Hyprland

Scope {
    id: root

    readonly property string socketPath: Paths.runtime("lerp-globalshortcuts.sock")
    property bool _dirReady: Paths.xdgRuntimeDir !== ""
    property var activeBindings: []
    property var portalSocket: null
    property var requestSockets: Object.create(null)

    signal promptRequested(var payload)
    signal remotePromptRequested(var payload)
    signal screenShareRequested(var payload)
    signal appChooserRequested(var payload)
    signal screenshotRequested(var payload)
    signal pickColorRequested(var payload)
    signal dialogPromptRequested(var payload)
    signal promptClosed(string requestId)

    function sendJson(obj, targetSock) {
        var sock = targetSock || portalSocket;
        if (!sock || !sock.connected) return false;
        try {
            sock.write(JSON.stringify(obj) + "\n");
            sock.flush();
            return true;
        } catch (e) {
            return false;
        }
    }

    function cloneSocketMap(src) {
        var copy = Object.create(null);
        if (src) Object.assign(copy, src);
        return copy;
    }

    function recordRequestSocket(reqId, sourceSock) {
        if (reqId === "" || !sourceSock) return;
        var next = cloneSocketMap(requestSockets);
        next[reqId] = sourceSock;
        requestSockets = next;
    }

    function removeRequestSocket(reqId) {
        if (reqId === "" || !requestSockets[reqId]) return;
        var next = cloneSocketMap(requestSockets);
        delete next[reqId];
        requestSockets = next;
    }

    function takeRequestSocket(reqId, allowPortalFallback) {
        var hasEntry = reqId !== "" && !!requestSockets[reqId];
        var sock = hasEntry ? requestSockets[reqId]
                            : (allowPortalFallback === false ? null : portalSocket);
        if (hasEntry)
            removeRequestSocket(reqId);
        return sock;
    }

    function sendEvent(appId, shortcutId, pressed) {
        sendJson({ type: "event", appId: appId, shortcutId: shortcutId, pressed: pressed, timestamp: Date.now() });
    }

    function sendShortcutsResult(requestId, accepted, triggers) {
        var reqId = String(requestId || "");
        var sock = takeRequestSocket(reqId);
        return sendJson({ type: "prompt_result", requestId: reqId, accepted: accepted, triggers: triggers || ({}) }, sock);
    }

    function sendRemoteResult(requestId, accepted, remember) {
        var reqId = String(requestId || "");
        var sock = takeRequestSocket(reqId);
        return sendJson({ type: "remote_result", requestId: reqId, accepted: accepted, remember: !!remember }, sock);
    }

    function sendScreenShareResult(requestId, accepted, selection, remember) {
        var reqId = String(requestId || "");
        var sock = takeRequestSocket(reqId);
        return sendJson({
            type: "screencast_result",
            requestId: reqId,
            accepted: !!accepted,
            selection: String(selection || ""),
            remember: !!remember
        }, sock);
    }

    function sendAppChooserResult(requestId, accepted, appId, remember) {
        var reqId = String(requestId || "");
        var sock = takeRequestSocket(reqId);
        return sendJson({
            type: "appchooser_result",
            requestId: reqId,
            accepted: !!accepted,
            appId: String(appId || ""),
            remember: !!remember
        }, sock);
    }

    function sendScreenshotResult(requestId, accepted, uri) {
        var reqId = String(requestId || "");
        var sock = takeRequestSocket(reqId);
        return sendJson({
            type: "screenshot_result",
            requestId: reqId,
            accepted: !!accepted,
            uri: String(uri || "")
        }, sock);
    }

    function sendPickColorResult(requestId, accepted, r, g, b) {
        var reqId = String(requestId || "");
        var sock = takeRequestSocket(reqId);
        return sendJson({
            type: "pickcolor_result",
            requestId: reqId,
            accepted: !!accepted,
            r: Number(r || 0),
            g: Number(g || 0),
            b: Number(b || 0)
        }, sock);
    }

    function sendDialogResult(requestId, button) {
        var reqId = String(requestId || "");
        var sock = takeRequestSocket(reqId, false);
        if (!sock) return false;
        return sendJson({
            type: "dialog_result",
            requestId: reqId,
            button: String(button || "")
        }, sock);
    }

    function handleMessage(line, sourceSock) {
        var text = String(line || "").trim();
        if (text === "") return;
        var msg = null;
        try { msg = JSON.parse(text); } catch (e) { return; }
        if (!msg || typeof msg !== "object") return;

        var reqId = msg.requestId ? String(msg.requestId) : "";

        if (msg.type === "sync" && Array.isArray(msg.bindings)) {
            if (sourceSock) portalSocket = sourceSock;
            activeBindings = msg.bindings;
        } else if (msg.type === "prompt") {
            recordRequestSocket(reqId, sourceSock);
            promptRequested(msg);
        } else if (msg.type === "remote_prompt") {
            recordRequestSocket(reqId, sourceSock);
            remotePromptRequested(msg);
        } else if (msg.type === "screencast_prompt") {
            recordRequestSocket(reqId, sourceSock);
            screenShareRequested(msg);
        } else if (msg.type === "appchooser_prompt") {
            recordRequestSocket(reqId, sourceSock);
            appChooserRequested(msg);
        } else if (msg.type === "screenshot_prompt") {
            recordRequestSocket(reqId, sourceSock);
            screenshotRequested(msg);
        } else if (msg.type === "pickcolor_prompt") {
            recordRequestSocket(reqId, sourceSock);
            pickColorRequested(msg);
        } else if (msg.type === "dialog_prompt") {
            recordRequestSocket(reqId, sourceSock);
            dialogPromptRequested(msg);
        } else if (msg.type === "close_prompt") {
            removeRequestSocket(reqId);
            promptClosed(reqId);
        }
    }

    Process {
        id: fallbackDirProc
        running: Paths.xdgRuntimeDir === ""
        command: ["sh", "-c", 'mkdir -p "$1" && chmod 700 "$1"', "sh", Paths.runtimeHome]
        onExited: (code, status) => {
            if (code === 0) root._dirReady = true;
        }
    }

    SocketServer {
        id: portalServer
        active: root._dirReady
        path: root.socketPath
        handler: Socket {
            id: sock
            onConnectedChanged: {
                if (connected) {
                    sock.write(JSON.stringify({ type: "hello" }) + "\n");
                    sock.flush();
                } else {
                    if (root.portalSocket === sock)
                        root.portalSocket = null;
                    var cleaned = Object.create(null);
                    var orphaned = [];
                    var keys = Object.keys(root.requestSockets);
                    for (var i = 0; i < keys.length; i++) {
                        var k = keys[i];
                        if (root.requestSockets[k] === sock)
                            orphaned.push(k);
                        else
                            cleaned[k] = root.requestSockets[k];
                    }
                    root.requestSockets = cleaned;
                    for (var j = 0; j < orphaned.length; j++)
                        root.promptClosed(orphaned[j]);
                }
            }
            parser: SplitParser {
                onRead: line => root.handleMessage(line, sock)
            }
        }
    }

    Instantiator {
        model: root.activeBindings
        delegate: GlobalShortcut {
            required property var modelData
            appid: "lerp-gs"
            name: modelData.key
            description: modelData.description
            onPressed: root.sendEvent(modelData.appId, modelData.shortcutId, true)
            onReleased: root.sendEvent(modelData.appId, modelData.shortcutId, false)
        }
    }
}
