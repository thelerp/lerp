import QtQuick
import Quickshell
import Quickshell.Io
import Lerp.Core

// Display-only cheatsheet backed by `lerp-keybinds --json`.
Item {
    id: entry
    property var ctx: null
    property var rows: []
    property string error: ""
    property double loadedAt: 0
    property bool loading: false

    function refresh() {
        if (proc.running) return;
        entry.loading = true;
        proc.running = true;
    }

    function readBinds(text) {
        var parsed = [];
        try { parsed = JSON.parse(text); } catch (e) { parsed = null; }
        if (!Array.isArray(parsed)) {
            entry.error = "hyprctl did not return a keybinding list";
            entry.loading = false;
            return;
        }
        entry.rows = parsed;
        entry.error = "";
        entry.loading = false;
        entry.loadedAt = Date.now();
    }

    function menu() {
        if (entry.rows.length === 0 && !entry.loading) entry.refresh();
        if (Date.now() - entry.loadedAt > 30000) entry.refresh();

        var out = [];
        if (entry.error !== "") {
            out.push({ id: "error", title: "Keybindings unavailable", subtitle: entry.error, icon: "bell", enabled: false });
        } else if (entry.rows.length === 0) {
            out.push({ id: "loading", title: "Loading keybindings…", subtitle: "Reading hyprctl binds", icon: "keyboard", enabled: false });
        }

        for (var i = 0; i < entry.rows.length; i++) {
            var row = entry.rows[i] || {};
            out.push({
                id: "bind-" + i,
                title: String(row.action || "Binding"),
                subtitle: String(row.chord || ""),
                icon: "keyboard",
                run: function () {}
            });
        }

        if (entry.rows.length > 0) {
            out.push({ id: "sep", separator: true });
            out.push({
                id: "refresh",
                title: "Refresh keybindings",
                subtitle: "Re-read hyprctl binds",
                icon: "return",
                run: function () { entry.refresh(); }
            });
        }
        return out;
    }

    Process {
        id: proc
        command: AppHelpers.toolCommand("lerp-keybinds", ["--json"])
        stdout: StdioCollector {
            onStreamFinished: entry.readBinds(text)
        }
        stderr: StdioCollector {
            onStreamFinished: {
                if (text.trim() !== "" && !proc.running) entry.error = text.trim();
            }
        }
        onExited: (code, status) => {
            entry.loading = false;
            if (code !== 0 && entry.error === "") entry.error = "lerp-keybinds exited with " + code;
        }
    }

    Component.onCompleted: entry.refresh()
}
