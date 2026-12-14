pragma Singleton
// Pre-rendered PNG cache via LerpFiles.IconCache with Quickshell fallback on miss.
import QtQuick
import Quickshell
import Quickshell.Hyprland
import Lerp.Files

QtObject {
    id: icons

    readonly property real maxScale: {
        var m = 1;
        var monitors = Hyprland.monitors ? Hyprland.monitors.values : [];
        for (var i = 0; i < monitors.length; i++) {
            var s = monitors[i] ? Number(monitors[i].scale) : 0;
            if (s > m) m = s;
        }
        return m;
    }

    // 1.25 headroom keeps icons crisp at fractional scales without per-monitor textures.
    function pixelSize(logicalPx) {
        var px = Number(logicalPx);
        if (!(px > 0)) px = 16;
        return Math.max(1, Math.ceil(px * maxScale * 1.25));
    }

    // Cache-only lookup ("" on miss) for callers that check pack icon existence.
    function cached(name, logicalPx) {
        var n = String(name || "");
        if (n === "") return "";
        void IconCache.revision;
        return IconCache.url(n, pixelSize(logicalPx));
    }

    // Paths.fromFileUrl throws on a malformed escape; keep the raw text then.
    function localPath(fileUrl) {
        try { return Paths.fromFileUrl(fileUrl); } catch (e) { return fileUrl.replace(/^file:\/\//, ""); }
    }

    function src(name, logicalPx) {
        var n = String(name || "");
        if (n === "") return "";

        var isUrl = n.indexOf("file:///") === 0;
        if (isUrl || n.charAt(0) === "/") {
            var path = isUrl ? localPath(n) : n;
            var url = isUrl ? n : Paths.fileUrl(n);
            // Bundled icons and the cache's own PNGs are already sized.
            if (path.indexOf("/lerp/icons/") >= 0) return url;
            void IconCache.revision;
            var fileHit = IconCache.url(path, pixelSize(logicalPx));
            return fileHit !== "" ? fileHit : url;
        }
        if (n.indexOf("file:") === 0) return n;

        // Touch revision so Image bindings re-evaluate when the cache worker finishes.
        void IconCache.revision;
        var hit = IconCache.url(n, pixelSize(logicalPx));
        return hit !== "" ? hit : Quickshell.iconPath(n, true);
    }

    // Custom IconThemePath queries and non-icon providers bypass IconCache.
    function resolve(value, logicalPx) {
        var v = String(value || "");
        if (v === "") return "";
        if (v.indexOf("image://icon/") === 0) {
            if (v.indexOf("?") >= 0) return v;
            var n = v.substring("image://icon/".length);
            try { n = decodeURIComponent(n); } catch (e) {}
            var resolved = src(n, logicalPx);
            return resolved !== "" ? resolved : v;
        }
        if (v.indexOf("image://") === 0) return v;
        return src(v, logicalPx);
    }
}
