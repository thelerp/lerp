#include <QtTest>

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QScopedPointer>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <unistd.h>

#include "TestSupport.h"

namespace {

struct ScopedSettingsDaemon {
    QTemporaryDir runtimeDir;
    QTemporaryDir cacheDir;
    QProcess proc;
    bool hadBusEnv = false;
    QByteArray oldBusEnv;

    bool start(const StoreFixture &fixture, const QString &dbusService = QStringLiteral("none"),
               const QString &dbusAddr = {})
    {
        if (!runtimeDir.isValid() || !cacheDir.isValid())
            return false;
        const QString busPath = runtimeDir.path() + QStringLiteral("/lerp-admin/bus");
        hadBusEnv = qEnvironmentVariableIsSet("LERP_SETTINGS_ADMIN_BUS");
        oldBusEnv = qgetenv("LERP_SETTINGS_ADMIN_BUS");
        qputenv("LERP_SETTINGS_ADMIN_BUS", busPath.toLocal8Bit());

        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), fixture.root());
        env.insert(QStringLiteral("XDG_STATE_HOME"), fixture.stateRoot());
        env.insert(QStringLiteral("XDG_CACHE_HOME"), cacheDir.path());
        env.insert(QStringLiteral("XDG_RUNTIME_DIR"), runtimeDir.path());
        env.insert(QStringLiteral("LERP_SETTINGS_ADMIN_BUS"), busPath);
        env.insert(QStringLiteral("LERP_SETTINGS_DBUS_SERVICE"), dbusService);
        if (!dbusAddr.isEmpty())
            env.insert(QStringLiteral("DBUS_SESSION_BUS_ADDRESS"), dbusAddr);
        proc.setProcessEnvironment(env);
        proc.start(QStringLiteral(LERP_SETTINGSD_BIN), {});
        if (!proc.waitForStarted(2000))
            return false;
        QElapsedTimer t;
        t.start();
        while (!QFileInfo::exists(busPath) && t.elapsed() < 2000)
            QTest::qWait(10);
        return QFileInfo::exists(busPath);
    }

    ~ScopedSettingsDaemon()
    {
        if (proc.state() != QProcess::NotRunning) {
            proc.terminate();
            if (!proc.waitForFinished(1500))
                proc.kill();
        }
        if (hadBusEnv)
            qputenv("LERP_SETTINGS_ADMIN_BUS", oldBusEnv);
        else
            qunsetenv("LERP_SETTINGS_ADMIN_BUS");
    }
};

} // namespace

class TestQmlModule : public QObject
{
    Q_OBJECT

private slots:
    void singletonIsImportable();
    void facadeIsImportable();
    void remoteWriteUpdatesQmlBindingsAndGeneration();
};

QString qmlImportPath()
{
    return qEnvironmentVariable("SETTINGSCORE_QML_IMPORT_PATH",
                                QStringLiteral(SETTINGSCORE_QML_DIR));
}

void TestQmlModule::singletonIsImportable()
{
    StoreFixture fixture;
    QVERIFY(fixture.isValid());
    ScopedSettingsDaemon daemon;
    QVERIFY(daemon.start(fixture));

    QQmlEngine engine;
    engine.addImportPath(qmlImportPath());

    QQmlComponent component(&engine);
    component.setData(QByteArrayLiteral(R"QML(
        import QtQml
        import Lerp.Settings

        QtObject {
            property int barHeight: SettingsStore.bar.barHeight
            property int typedBarHeight: SettingsStore.barTyped.barHeight
            property int typedDockIconSize: SettingsStore.dockTyped.iconSize
            property double typedGlassOpacity: SettingsStore.glassTyped.opacity
            property bool typedSpotlightEnabled: SettingsStore.spotlightTyped.spotlightEnabled
            property string typedAppearanceVariant: SettingsStore.appearanceTyped.variant
            property string appearanceVariant: SettingsStore.appearance.variant
            property int kbRepeatRate: SettingsStore.input.kbRepeatRate
            property int idleLockMinutes: SettingsStore.power.idleLockMinutes
            property bool notifDnd: SettingsStore.notifications.notifDnd
            property bool spotlightEnabled: SettingsStore.spotlight.spotlightEnabled
            property bool uiSounds: SettingsStore.system.uiSounds
            property int schemaVersion: SettingsStore.schemaVersion
            property string path: SettingsStore.path
            property string configHome: SettingsStore.configHome
            property bool ready: SettingsStore.ready
            property int defaultHeight: SettingsStore.defaults("bar").barHeight
            property bool stateReady: StateStore.ready

            function writeTray() {
                SettingsStore.set("bar", "showTray", false);
                SettingsStore.flush();
                return SettingsStore.get("bar", "showTray");
            }
            function patchDnd() {
                SettingsStore.patch("notifications", {"notifDnd": true});
                SettingsStore.flush();
                return SettingsStore.get("notifications", "notifDnd");
            }
            function writeAppUsage() {
                StateStore.set("appUsage", {"kitty": 4});
                StateStore.flush();
                return StateStore.appUsage.kitty;
            }
            function resetBar() {
                SettingsStore.reset("bar");
                SettingsStore.flush();
                return SettingsStore.bar.barHeight;
            }
        }
    )QML"),
                      QUrl(QStringLiteral("qrc:/tst_qmlmodule/main.qml")));

    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QScopedPointer<QObject> object(component.create());
    QVERIFY(object);

    QCOMPARE(object->property("barHeight").toInt(), 28);
    QCOMPARE(object->property("typedBarHeight").toInt(), 28);
    QCOMPARE(object->property("typedDockIconSize").toInt(), 52);
    QCOMPARE(object->property("typedGlassOpacity").toDouble(), 0.42);
    QCOMPARE(object->property("typedSpotlightEnabled").toBool(), true);
    QCOMPARE(object->property("typedAppearanceVariant").toString(),
             QStringLiteral("mac"));
    QCOMPARE(object->property("appearanceVariant").toString(),
             QStringLiteral("mac"));
    QCOMPARE(object->property("kbRepeatRate").toInt(), 35);
    QCOMPARE(object->property("idleLockMinutes").toInt(), 10);
    QCOMPARE(object->property("notifDnd").toBool(), false);
    QCOMPARE(object->property("spotlightEnabled").toBool(), true);
    QCOMPARE(object->property("uiSounds").toBool(), true);
    QCOMPARE(object->property("schemaVersion").toInt(), 1);
    QCOMPARE(object->property("path").toString(), fixture.configPath());
    QCOMPARE(object->property("configHome").toString(), fixture.root());
    QCOMPARE(object->property("ready").toBool(), true);
    QCOMPARE(object->property("stateReady").toBool(), true);
    QCOMPARE(object->property("defaultHeight").toInt(), 28);

    QVariant result;
    QVERIFY(QMetaObject::invokeMethod(object.data(), "writeTray",
                                      Q_RETURN_ARG(QVariant, result)));
    QCOMPARE(result.toBool(), false);

    QVERIFY(QMetaObject::invokeMethod(object.data(), "patchDnd",
                                      Q_RETURN_ARG(QVariant, result)));
    QCOMPARE(result.toBool(), true);

    QVERIFY(QMetaObject::invokeMethod(object.data(), "writeAppUsage",
                                      Q_RETURN_ARG(QVariant, result)));
    QCOMPARE(result.toInt(), 4);

    QVERIFY(QMetaObject::invokeMethod(object.data(), "resetBar",
                                      Q_RETURN_ARG(QVariant, result)));
    QCOMPARE(result.toInt(), 28);
}

void TestQmlModule::facadeIsImportable()
{
    if (!QFile::exists(QStringLiteral(SETTINGSCORE_FACADE_FILE)))
        QSKIP("services/Settings.qml is not present in this source tree");

    StoreFixture fixture;
    QVERIFY(fixture.isValid());
    ScopedSettingsDaemon daemon;
    QVERIFY(daemon.start(fixture));

    QTemporaryDir moduleRoot;
    QVERIFY(moduleRoot.isValid());
    QVERIFY(QDir().mkpath(moduleRoot.path() + QStringLiteral("/Probe")));
    QVERIFY(QFile::copy(
        QStringLiteral(SETTINGSCORE_FACADE_FILE),
        moduleRoot.path() + QStringLiteral("/Probe/Settings.qml")));
    QVERIFY(StoreFixture::writeBytes(
        moduleRoot.path() + QStringLiteral("/Probe/qmldir"),
        QByteArrayLiteral("module Probe\nsingleton Settings Settings.qml\n")));

    QQmlEngine engine;
    engine.addImportPath(moduleRoot.path());
    engine.addImportPath(qmlImportPath());

    QQmlComponent component(&engine);
    component.setData(QByteArrayLiteral(R"QML(
        import QtQml
        import Probe

        QtObject {
            property int barHeight: Settings.bar.barHeight
            property int typedBarHeight: Settings.barTyped.barHeight
            property bool typedShowTray: Settings.barTyped.showTray
            property int typedDockIconSize: Settings.dockTyped.iconSize
            property double typedGlassOpacity: Settings.glassTyped.opacity
            property bool typedSpotlightEnabled: Settings.spotlightTyped.spotlightEnabled
            property string typedAppearanceVariant: Settings.appearanceTyped.variant
            property int typedBarHeightNotifies: 0
            property int typedShowTrayNotifies: 0
            property int typedProfileNotifies: 0
            property Connections barTypedTracker: Connections {
                target: Settings.barTyped
                function onBarHeightChanged() { typedBarHeightNotifies += 1; }
                function onShowTrayChanged() { typedShowTrayNotifies += 1; }
                function onProfileChanged() { typedProfileNotifies += 1; }
            }
            property bool ready: Settings.ready
            property string glassMode: Settings.glassMode()
            property bool blurOn: Settings.glassBlurOn()
            property int defaultHeight: Settings.defaultsBar().barHeight
            property int defaultRepeatRate: Settings.defaultsInput().kbRepeatRate
            property int defaultIdleLock: Settings.defaultsPower().idleLockMinutes
            property bool defaultNotifDnd: Settings.defaultsNotifications().notifDnd
            property bool defaultSpotlight: Settings.defaultsSpotlight().spotlightEnabled
            property int defaultNightTemp: Settings.defaultsSystem().nightTemp
            property int dockIconSize: Settings.defaultsDock().iconSize
            property int screenHeight: Settings.forScreen("bar", "DP-1").barHeight
            property bool trayEnabled: Settings.bar.showTray
            property bool widgetsIsArray: Array.isArray(Settings.bar.barWidgets)
            property bool globalOnlyIsArray: Array.isArray(Settings.forScreen("bar", "DP-1")._globalOnly)
            property int dockEvalCount: 0
            property Connections dockTracker: Connections {
                target: Settings
                function onDockChanged() { dockEvalCount += 1; }
            }

            function setHeight(v) {
                Settings.set("bar", "barHeight", v);
                Settings.flush();
                return Settings.bar.barHeight;
            }
            function patchBatchSample() {
                var ok = Settings.patchBatch({
                    "bar": {"barHeight": 33},
                    "dock": {"iconSize": 66}
                });
                Settings.flush();
                return ok && Settings.bar.barHeight === 33 && Settings.dock.iconSize === 66;
            }
            function patchTray(v) {
                Settings.patch("bar", {"showTray": v});
                Settings.flush();
                return Settings.get("bar", "showTray");
            }
            function patchSpotlightEmoji() {
                Settings.patch("spotlight", {"emojiRecent": ["🔥"]});
                Settings.flush();
                return Settings.get("spotlight", "emojiRecent")[0];
            }
            function patchWidgets() {
                Settings.patch("widgets", {"widgets": [{"id": "clock", "w": 2}]});
                Settings.flush();
                return Settings.get("widgets", "widgets").length;
            }
            function patchPlacements() {
                Settings.patch("plugins", {"placements": [{"id": "lerp.clock", "section": "right", "index": 0}]});
                Settings.flush();
                return Settings.get("plugins", "placements")[0].id;
            }
            function resetBar() {
                Settings.reset("bar");
                Settings.flush();
                return Settings.bar.barHeight;
            }
            function setScreen(v) {
                Settings.setForScreen("bar", "DP-1", "barHeight", v);
            }
            function screenHeightNow() {
                return Settings.forScreen("bar", "DP-1").barHeight;
            }
        }
    )QML"),
                      QUrl(QStringLiteral("qrc:/tst_facade/main.qml")));

    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QScopedPointer<QObject> object(component.create());
    QVERIFY(object);

    QCOMPARE(object->property("barHeight").toInt(), 28);
    QCOMPARE(object->property("typedBarHeight").toInt(), 28);
    QCOMPARE(object->property("typedShowTray").toBool(), true);
    QCOMPARE(object->property("typedDockIconSize").toInt(), 52);
    QCOMPARE(object->property("typedGlassOpacity").toDouble(), 0.42);
    QCOMPARE(object->property("typedSpotlightEnabled").toBool(), true);
    QCOMPARE(object->property("typedAppearanceVariant").toString(), QStringLiteral("mac"));
    QCOMPARE(object->property("ready").toBool(), true);
    QCOMPARE(object->property("glassMode").toString(), QStringLiteral("liquid"));
    QCOMPARE(object->property("blurOn").toBool(), true);
    QCOMPARE(object->property("defaultHeight").toInt(), 28);
    QCOMPARE(object->property("defaultRepeatRate").toInt(), 35);
    QCOMPARE(object->property("defaultIdleLock").toInt(), 10);
    QCOMPARE(object->property("defaultNotifDnd").toBool(), false);
    QCOMPARE(object->property("defaultSpotlight").toBool(), true);
    QCOMPARE(object->property("defaultNightTemp").toInt(), 4000);
    QCOMPARE(object->property("dockIconSize").toInt(), 52);
    QCOMPARE(object->property("screenHeight").toInt(), 28);
    QCOMPARE(object->property("widgetsIsArray").toBool(), true);
    QCOMPARE(object->property("globalOnlyIsArray").toBool(), true);
    const int initialDockEvals = object->property("dockEvalCount").toInt();
    const int initTypedHeight = object->property("typedBarHeightNotifies").toInt();
    const int initTypedTray = object->property("typedShowTrayNotifies").toInt();
    const int initTypedProfile = object->property("typedProfileNotifies").toInt();

    QVariant result;
    QVERIFY(QMetaObject::invokeMethod(object.data(), "setHeight",
                                      Q_ARG(QVariant, QVariant(35))));
    QCOMPARE(object->property("barHeight").toInt(), 35);
    QCOMPARE(object->property("typedBarHeight").toInt(), 35);
    // Changing barHeight must notify ONLY barTyped.barHeightChanged (not sibling keys).
    QCOMPARE(object->property("typedBarHeightNotifies").toInt(), initTypedHeight + 1);
    QCOMPARE(object->property("typedShowTrayNotifies").toInt(), initTypedTray);
    QCOMPARE(object->property("typedProfileNotifies").toInt(), initTypedProfile);
    // Changing bar must not re-evaluate Settings.dock.
    QCOMPARE(object->property("dockEvalCount").toInt(), initialDockEvals);

    QVERIFY(QMetaObject::invokeMethod(object.data(), "patchBatchSample",
                                      Q_RETURN_ARG(QVariant, result)));
    QCOMPARE(result.toBool(), true);
    QCOMPARE(object->property("typedBarHeight").toInt(), 33);
    QCOMPARE(object->property("typedDockIconSize").toInt(), 66);
    QCOMPARE(object->property("dockEvalCount").toInt(), initialDockEvals + 1);

    QVERIFY(QMetaObject::invokeMethod(object.data(), "patchTray",
                                      Q_ARG(QVariant, QVariant(false))));
    QCOMPARE(object->property("trayEnabled").toBool(), false);
    QCOMPARE(object->property("typedShowTray").toBool(), false);
    QCOMPARE(object->property("typedShowTrayNotifies").toInt(), initTypedTray + 1);
    QCOMPARE(object->property("typedProfileNotifies").toInt(), initTypedProfile);

    QVERIFY(QMetaObject::invokeMethod(object.data(), "patchSpotlightEmoji",
                                      Q_RETURN_ARG(QVariant, result)));
    QCOMPARE(result.toString(), QStringLiteral("🔥"));

    QVERIFY(QMetaObject::invokeMethod(object.data(), "patchWidgets",
                                      Q_RETURN_ARG(QVariant, result)));
    QCOMPARE(result.toInt(), 1);

    QVERIFY(QMetaObject::invokeMethod(object.data(), "patchPlacements",
                                      Q_RETURN_ARG(QVariant, result)));
    QCOMPARE(result.toString(), QStringLiteral("lerp.clock"));

    QVERIFY(QMetaObject::invokeMethod(object.data(), "resetBar",
                                      Q_RETURN_ARG(QVariant, result)));
    QCOMPARE(result.toInt(), 28);

    QVERIFY(QMetaObject::invokeMethod(object.data(), "setScreen",
                                      Q_ARG(QVariant, QVariant(36))));
    QVERIFY(QMetaObject::invokeMethod(object.data(), "screenHeightNow",
                                      Q_RETURN_ARG(QVariant, result)));
    QCOMPARE(result.toInt(), 36);
}

void TestQmlModule::remoteWriteUpdatesQmlBindingsAndGeneration()
{
    const QString dbusDaemonBin = QStandardPaths::findExecutable(QStringLiteral("dbus-daemon"));
    if (dbusDaemonBin.isEmpty())
        QSKIP("dbus-daemon not available");

    QProcess busProc;
    busProc.start(dbusDaemonBin, {QStringLiteral("--session"), QStringLiteral("--nofork"),
                                  QStringLiteral("--print-address=1")});
    QVERIFY(busProc.waitForStarted(3000));
    QVERIFY(busProc.waitForReadyRead(3000));
    const QString busAddr = QString::fromUtf8(busProc.readAllStandardOutput()).trimmed();
    QVERIFY(!busAddr.isEmpty());

    const QByteArray prevAddr = qgetenv("DBUS_SESSION_BUS_ADDRESS");
    const bool hadAddr = qEnvironmentVariableIsSet("DBUS_SESSION_BUS_ADDRESS");
    qputenv("DBUS_SESSION_BUS_ADDRESS", busAddr.toUtf8());

    StoreFixture fixture;
    QVERIFY(fixture.isValid());
    const QString svcName = QStringLiteral("org.lerp.SettingsQmlTest_%1").arg(::getpid());
    qputenv("LERP_SETTINGS_DBUS_SERVICE", svcName.toUtf8());

    ScopedSettingsDaemon daemon;
    QVERIFY(daemon.start(fixture, svcName, busAddr));

    QQmlEngine engine;
    engine.addImportPath(qmlImportPath());
    QQmlComponent component(&engine);
    component.setData(QByteArrayLiteral(R"QML(
        import QtQml
        import Lerp.Settings

        QtObject {
            property int barHeight: SettingsStore.bar.barHeight
            property int typedBarHeight: SettingsStore.barTyped.barHeight
            property bool appDark: SettingsStore.appearance.darkMode
            property bool barDark: SettingsStore.bar.darkMode
            property string wpRestore: SettingsStore.bar.wpRestorePath
            property string stateWp: String(StateStore.get("wpRestorePath") || "")
            property int barChangeCount: 0
            property int typedHeightChangeCount: 0
            property int typedTrayChangeCount: 0
            property int genChangeCount: 0
            property int stateGen: StateStore.generation
            property Connections tracker: Connections {
                target: SettingsStore
                function onBarChanged() { barChangeCount += 1; }
                function onGenerationChanged() { genChangeCount += 1; }
            }
            property Connections typedTracker: Connections {
                target: SettingsStore.barTyped
                function onBarHeightChanged() { typedHeightChangeCount += 1; }
                function onShowTrayChanged() { typedTrayChangeCount += 1; }
            }
            function writeStateDirect(p) { return StateStore.set("wpRestorePath", p); }
            function readStateWp() { return String(StateStore.get("wpRestorePath") || ""); }
        }
    )QML"),
                      QUrl(QStringLiteral("qrc:/tst_qmlmodule/remote.qml")));

    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    QScopedPointer<QObject> object(component.create());
    QVERIFY(object);
    QTRY_COMPARE_WITH_TIMEOUT(object->property("barHeight").toInt(), 28, 2000);
    const int initBarChanges = object->property("barChangeCount").toInt();
    const int initTypedHeightChanges = object->property("typedHeightChangeCount").toInt();
    const int initTypedTrayChanges = object->property("typedTrayChangeCount").toInt();
    const int initGenChanges = object->property("genChangeCount").toInt();

    // Remote client writes via lerp-config-ctl (separate process -> QDBusServer -> session D-Bus).
    QProcess ctl;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("DBUS_SESSION_BUS_ADDRESS"), busAddr);
    env.insert(QStringLiteral("LERP_SETTINGS_ADMIN_BUS"),
               daemon.runtimeDir.path() + QStringLiteral("/lerp-admin/bus"));
    env.insert(QStringLiteral("LERP_SETTINGS_DBUS_SERVICE"), svcName);
    ctl.setProcessEnvironment(env);
    ctl.start(QStringLiteral(LERP_CONFIG_CTL_BIN),
              {QStringLiteral("set"), QStringLiteral("bar"), QStringLiteral("barHeight"), QStringLiteral("41")});
    QVERIFY(ctl.waitForStarted(2000));
    QVERIFY(ctl.waitForFinished(3000));
    QCOMPARE(ctl.exitCode(), 0);

    // Remote QML bindings must update reactively across processes.
    QTRY_COMPARE_WITH_TIMEOUT(object->property("barHeight").toInt(), 41, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(object->property("typedBarHeight").toInt(), 41, 2000);
    QVERIFY(object->property("barChangeCount").toInt() > initBarChanges);
    QCOMPARE(object->property("typedHeightChangeCount").toInt(), initTypedHeightChanges + 1);
    QCOMPARE(object->property("typedTrayChangeCount").toInt(), initTypedTrayChanges);
    QVERIFY(object->property("genChangeCount").toInt() > initGenChanges);

    // Direct StateStore mutation MUST propagate to SettingsStore.bar.wpRestorePath.
    QVariant writeOk;
    QVERIFY(QMetaObject::invokeMethod(object.data(), "writeStateDirect",
                                      Q_RETURN_ARG(QVariant, writeOk),
                                      Q_ARG(QVariant, QVariant(QStringLiteral("/tmp/direct.png")))));
    QCOMPARE(writeOk.toBool(), true);
    QTRY_COMPARE_WITH_TIMEOUT(object->property("wpRestore").toString(),
                              QStringLiteral("/tmp/direct.png"), 2000);

    // External deletion of state.json MUST clear StateStore AND SettingsStore.bar.wpRestorePath.
    const QString stateFile = fixture.stateRoot() + QStringLiteral("/lerp/state.json");
    QVERIFY(QFile::exists(stateFile));
    QVERIFY(QFile::remove(stateFile));
    QTRY_COMPARE_WITH_TIMEOUT(object->property("wpRestore").toString(), QString(), 3000);
    QVariant stAfterDel;
    QVERIFY(QMetaObject::invokeMethod(object.data(), "readStateWp",
                                      Q_RETURN_ARG(QVariant, stAfterDel)));
    QCOMPARE(stAfterDel.toString(), QString());

    // External edit to config.json changing appearance.darkMode MUST update BOTH appearance and bar aliases.
    const bool prevDark = object->property("appDark").toBool();
    const QString cfgFile = fixture.root() + QStringLiteral("/lerp/config.json");
    QFile cf(cfgFile);
    QVERIFY(cf.open(QIODevice::ReadOnly));
    QJsonObject cfgDoc = QJsonDocument::fromJson(cf.readAll()).object();
    cf.close();
    QJsonObject appObj = cfgDoc.value(QStringLiteral("appearance")).toObject();
    appObj.insert(QStringLiteral("darkMode"), !prevDark);
    cfgDoc.insert(QStringLiteral("appearance"), appObj);
    QVERIFY(cf.open(QIODevice::WriteOnly | QIODevice::Truncate));
    cf.write(QJsonDocument(cfgDoc).toJson(QJsonDocument::Indented));
    cf.close();
    QTRY_COMPARE_WITH_TIMEOUT(object->property("appDark").toBool(), !prevDark, 3000);
    QTRY_COMPARE_WITH_TIMEOUT(object->property("barDark").toBool(), !prevDark, 3000);

    if (hadAddr)
        qputenv("DBUS_SESSION_BUS_ADDRESS", prevAddr);
    else
        qunsetenv("DBUS_SESSION_BUS_ADDRESS");
    busProc.terminate();
    if (!busProc.waitForFinished(1500))
        busProc.kill();
}

QTEST_GUILESS_MAIN(TestQmlModule)

#include "tst_qmlmodule.moc"
