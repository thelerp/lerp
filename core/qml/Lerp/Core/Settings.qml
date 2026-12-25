pragma Singleton
// Live, read/write view of the C++ SettingsStore. The store owns the file,
// defaults, validation, saving and per-monitor overlays.
import QtQuick
import Lerp.Settings

QtObject {
    id: root

    readonly property bool ready: SettingsStore.ready
    readonly property bool daemonManaged: SettingsStore.daemonManaged === true
    readonly property int generation: SettingsStore.generation

    // Qt 6 wraps QVariantList inside QVariantMap as a sequence where Array.isArray() is false.
    function toJs(value: var): var {
        if (value === undefined || value === null || typeof value !== "object")
            return value;
        if (Array.isArray(value)
                || (typeof value.length === "number" && typeof value[Symbol.iterator] === "function")) {
            var len = value.length;
            var arr = new Array(len);
            for (var i = 0; i < len; ++i) {
                var item = value[i];
                arr[i] = (item !== null && typeof item === "object") ? toJs(item) : item;
            }
            return arr;
        }
        var out = {};
        var keys = Object.keys(value);
        for (var j = 0; j < keys.length; ++j) {
            var k = keys[j];
            var v = value[k];
            out[k] = (v !== null && typeof v === "object") ? toJs(v) : v;
        }
        return out;
    }

    readonly property var appearance: root.toJs(SettingsStore.appearance)
    readonly property var glass: root.toJs(SettingsStore.glass)
    readonly property var bar: root.toJs(SettingsStore.bar)
    readonly property var dock: root.toJs(SettingsStore.dock)
    readonly property var widgets: root.toJs(SettingsStore.widgets)
    readonly property var tokens: root.toJs(SettingsStore.tokens)
    readonly property var plugins: root.toJs(SettingsStore.plugins)
    readonly property var titlebars: root.toJs(SettingsStore.titlebars)
    readonly property var input: root.toJs(SettingsStore.input)
    readonly property var power: root.toJs(SettingsStore.power)
    readonly property var notifications: root.toJs(SettingsStore.notifications)
    readonly property var spotlight: root.toJs(SettingsStore.spotlight)
    readonly property var system: root.toJs(SettingsStore.system)
    readonly property var accessibility: root.toJs(SettingsStore.accessibility)
    readonly property var locked: root.toJs(SettingsStore.locked)

    readonly property AppearanceSettingsSection appearanceTyped: SettingsStore.appearanceTyped
    readonly property GlassSettingsSection glassTyped: SettingsStore.glassTyped
    readonly property BarSettingsSection barTyped: SettingsStore.barTyped
    readonly property DockSettingsSection dockTyped: SettingsStore.dockTyped
    readonly property WidgetsSettingsSection widgetsTyped: SettingsStore.widgetsTyped
    readonly property TokensSettingsSection tokensTyped: SettingsStore.tokensTyped
    readonly property PluginsSettingsSection pluginsTyped: SettingsStore.pluginsTyped
    readonly property TitlebarsSettingsSection titlebarsTyped: SettingsStore.titlebarsTyped
    readonly property InputSettingsSection inputTyped: SettingsStore.inputTyped
    readonly property PowerSettingsSection powerTyped: SettingsStore.powerTyped
    readonly property NotificationsSettingsSection notificationsTyped: SettingsStore.notificationsTyped
    readonly property SpotlightSettingsSection spotlightTyped: SettingsStore.spotlightTyped
    readonly property SystemSettingsSection systemTyped: SettingsStore.systemTyped
    readonly property AccessibilitySettingsSection accessibilityTyped: SettingsStore.accessibilityTyped

    function resolveGlassMode(g, profile) {
        if (!g || g.enabled === false || g.blurEnabled === false) return "none";
        if (g.reduceTransparency === true || profile === "lite" || g.style === "frost") return "frost";
        return "liquid";
    }

    function glassMode(): string {
        return resolveGlassMode(SettingsStore.glassTyped, SettingsStore.barTyped.profile || "full");
    }

    function glassBlurOn(): bool { return glassMode() !== "none" && SettingsStore.glassTyped.blurEnabled; }

    function get(section: string, key: string): var { return root.toJs(SettingsStore.get(section, key)); }
    function set(section: string, key: string, value: var): bool { return SettingsStore.set(section, key, value); }
    function patch(section: string, obj: var): bool { return SettingsStore.patch(section, obj); }
    function patchBatch(sectionPatches: var): bool { return SettingsStore.patchBatch(sectionPatches); }
    function reset(section: string): bool { return SettingsStore.reset(section); }
    function reload(): bool { return SettingsStore.reload(); }
    function flush(): void { SettingsStore.flush(); }

    function forScreen(section: string, screenName: string): var { return root.toJs(SettingsStore.forScreen(section, screenName)); }
    function setForScreen(section: string, screenName: string, key: string, value: var): bool { return SettingsStore.setForScreen(section, screenName, key, value); }

    function isModified(section: string, key: string): bool { return SettingsStore.isModified(section, key); }
    function modifiedKeys(section: string): var { return root.toJs(SettingsStore.modifiedKeys(section)); }
    function modifiedSummary(): var { return root.toJs(SettingsStore.modifiedSummary()); }

    function isLocked(section: string, key: string): bool { return SettingsStore.isLocked(section, key); }
    function lockedKeys(): var { return root.toJs(SettingsStore.lockedKeys()); }

    function defaults(section: string): var { return root.toJs(SettingsStore.defaults(section)); }
    function defaultsBar(): var { return root.toJs(SettingsStore.defaults("bar")); }
    function defaultsDock(): var { return root.toJs(SettingsStore.defaults("dock")); }
    function defaultGlass(): var { return root.toJs(SettingsStore.defaults("glass")); }
    function defaultsWidgets(): var { return root.toJs(SettingsStore.defaults("widgets")); }
    function defaultsTitlebars(): var { return root.toJs(SettingsStore.defaults("titlebars")); }
    function defaultsPlugins(): var { return root.toJs(SettingsStore.defaults("plugins")); }
    function defaultTokens(): var { return root.toJs(SettingsStore.defaults("tokens")); }
    function defaultsInput(): var { return root.toJs(SettingsStore.defaults("input")); }
    function defaultsPower(): var { return root.toJs(SettingsStore.defaults("power")); }
    function defaultsNotifications(): var { return root.toJs(SettingsStore.defaults("notifications")); }
    function defaultsSpotlight(): var { return root.toJs(SettingsStore.defaults("spotlight")); }
    function defaultsSystem(): var { return root.toJs(SettingsStore.defaults("system")); }
    function defaultsAccessibility(): var { return root.toJs(SettingsStore.defaults("accessibility")); }
}
