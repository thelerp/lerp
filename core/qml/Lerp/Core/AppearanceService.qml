pragma Singleton

import QtQuick
import Quickshell
import Lerp.Files

Scope {
    id: root

    readonly property string appearanceMode: (Settings.bar && Settings.bar.appearanceMode) ? String(Settings.bar.appearanceMode) : "dark"
    readonly property bool darkMode: !(Settings.bar && Settings.bar.darkMode === false)
    readonly property string iconStyle: (Settings.appearance && Settings.appearance.iconStyle) ? String(Settings.appearance.iconStyle) : "default"

    property bool _syncedOnce: false
    property bool _lastSyncedDark: true
    property string _lastSyncedIconStyle: ""

    onDarkModeChanged: {
        if (_syncedOnce && darkMode !== _lastSyncedDark)
            syncDesktopTheme(darkMode);
    }

    onIconStyleChanged: {
        if (_syncedOnce && iconStyle !== _lastSyncedIconStyle)
            syncDesktopTheme(darkMode);
    }

    function autoIsDark() {
        var h = new Date().getHours();
        return h < 7 || h >= 19;
    }

    function setAppearance(mode) {
        if (["light", "dark", "auto"].indexOf(mode) < 0) return;
        var dark = mode === "auto" ? autoIsDark() : mode === "dark";
        Settings.patch("bar", { darkMode: dark, appearanceMode: mode });
        syncDesktopTheme(dark);
    }

    function syncDesktopTheme(isDark, skipClearSync) {
        _lastSyncedDark = isDark;
        _lastSyncedIconStyle = iconStyle;
        // lerp-settingsd owns one-way async toolkit projection (lerp-sync-toolkits)
        // and lerp-portal serves XDG Settings v2 directly — only refresh clear icon caches here.
        if (!skipClearSync && (iconStyle === "clear" || iconStyle === "tinted") && typeof IconCache.ensureClearThemes === "function")
            IconCache.ensureClearThemes();
    }

    Connections {
        target: IconCache
        function onClearThemesSynced() {
            root.syncDesktopTheme(root.darkMode, true);
            if (typeof IconCache.refresh === "function")
                IconCache.refresh();
        }
    }

    function syncInitial() {
        if (_syncedOnce || !Settings.ready) return;
        _syncedOnce = true;
        if (appearanceMode === "auto") {
            var autoDark = autoIsDark();
            if (autoDark !== darkMode) {
                setAppearance("auto");
                return;
            }
        }
        syncDesktopTheme(darkMode);
    }

    Timer {
        interval: 60000
        repeat: true
        triggeredOnStart: true
        running: root.appearanceMode === "auto"
        onTriggered: {
            if (!Settings.ready) return;
            var d = root.autoIsDark();
            if (d !== root.darkMode) root.setAppearance("auto");
        }
    }

    Connections {
        target: Settings
        function onReadyChanged() { root.syncInitial(); }
    }

    Component.onCompleted: root.syncInitial()
}
