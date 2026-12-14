// QML consumer fixture for the per-monitor settings overlays.
//
// Loaded by tst_overlay_qml.cpp through the real services/Settings.qml facade
// and the built SettingsCore module. It exercises a consumer's view of
// forScreen()/setForScreen() rather than calling the C++ store directly.
import QtQml
import Probe

QtObject {
    id: probe
    property bool done: false
    property string failure: ""
    property int dpBefore: -1
    property int dpAfter: -1
    property int hdmiAfter: -1
    property bool dpOverlay: false
    property bool hdmiOverlay: false
    property string dpScreen: ""
    property bool accentIsGlobal: false
    property string accentAfter: ""
    property bool resetCleared: false

    function expect(condition, message) {
        if (!condition && failure === "")
            failure = message;
    }

    Component.onCompleted: {
        var dp = Settings.forScreen("bar", "DP-1");
        dpBefore = dp.barHeight;
        expect(dp.barHeight === 28, "the global barHeight is not the fallback");
        expect(dp._screen === "DP-1", "forScreen lost the screen metadata");
        expect(dp._overlay === false, "a clean screen reports an overlay");
        expect(dp._globalOnly.indexOf("accent") >= 0,
               "the global-only accent key is not advertised");

        var hdmi = Settings.forScreen("bar", "HDMI-A-1");
        expect(hdmi.barHeight === 28, "the second screen starts with the global value");

        Settings.setForScreen("bar", "DP-1", "barHeight", 36);
        dp = Settings.forScreen("bar", "DP-1");
        hdmi = Settings.forScreen("bar", "HDMI-A-1");
        dpAfter = dp.barHeight;
        hdmiAfter = hdmi.barHeight;
        dpOverlay = dp._overlay;
        hdmiOverlay = hdmi._overlay;
        dpScreen = dp._screen;
        expect(dpAfter === 36, "setForScreen did not override the screen");
        expect(hdmiAfter === 28, "the overlay leaked to another screen");
        expect(dpOverlay === true, "the overlay flag stayed false");
        expect(hdmiOverlay === false, "the untouched screen claims an overlay");
        expect(dpScreen === "DP-1", "the screen metadata changed");

        // A global-only key must not create a monitor overlay; it forwards to
        // the one global store and is visible through every screen.
        Settings.setForScreen("bar", "DP-1", "accent", "#FF0000");
        accentIsGlobal = Settings.get("bar", "accent") === "#FF0000";
        accentAfter = Settings.forScreen("bar", "DP-1").accent;
        expect(accentIsGlobal, "a global-only key did not reach the global store");
        expect(accentAfter === "#FF0000",
               "the global-only key is not visible per screen");

        Settings.reset("bar");
        resetCleared = Settings.forScreen("bar", "DP-1").barHeight === 28;
        expect(resetCleared, "reset did not remove the overlay");

        done = true;
    }
}
