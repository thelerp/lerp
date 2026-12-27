#include <QtTest>

#include "ConfigStore.h"
#include "HyprSocketBridge.h"
#include "SettingsClient.h"
#include "SettingsDaemon.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>

#include <sys/stat.h>
#include <unistd.h>

using namespace SettingsCore;

class SectionSignalReceiver : public QObject
{
    Q_OBJECT
public:
    int count = 0;
    QString lastSection;
    int lastRepeatRate = -1;
    QStringList signalOrder;

public slots:
    void onSectionChanged(const QString &section, const QString &json)
    {
        signalOrder.append(QStringLiteral("SectionChanged"));
        ++count;
        lastSection = section;
        const QJsonObject obj = QJsonDocument::fromJson(json.toUtf8()).object();
        if (obj.contains(QStringLiteral("kbRepeatRate")))
            lastRepeatRate = obj.value(QStringLiteral("kbRepeatRate")).toInt(-1);
    }

    void onChanged(const QString &)
    {
        signalOrder.append(QStringLiteral("Changed"));
    }
};

class TestConfigStore : public QObject
{
    Q_OBJECT

private slots:
    void singleConfigAtomicWriteCanonicalAliasesAndThemeCache();
    void parseErrorRecoveryFutureVersionAndExternalDeletion();
    void preWriteFreshnessUnknownSectionsAndSymlinkRefusal();
    void patchBatchIsAtomicAndHonestOnStateWriteFailure();
    void patchBatchAliasCanonicalizationAndEphemeralValidation();
    void monitorOverridesStayScopedAndVersionGuarded();
    void daemonPeerAuthTokenShutdownAndCliRoundtrip();
    void twoClientIsolatedSessionBusReactiveUpdate();
    void luaLongBracketQuotingIsCollisionFree();
};

void TestConfigStore::singleConfigAtomicWriteCanonicalAliasesAndThemeCache()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString cfg = dir.path() + QStringLiteral("/cfg");
    const QString st = dir.path() + QStringLiteral("/state");
    const QString cache = dir.path() + QStringLiteral("/cache");

    ConfigStore store(cfg, st, cache);
    store.initialize();
    QVERIFY(!store.writeBlocked());
    QVERIFY(QFileInfo::exists(store.themeCachePath()));

    QString err;
    QJsonObject applied;
    QVERIFY2(store.set(QStringLiteral("appearance"), QStringLiteral("darkMode"), false, &err, &applied),
             qPrintable(err));
    QCOMPARE(applied.value(QStringLiteral("appearance")).toObject().value(QStringLiteral("darkMode")).toBool(), false);
    QCOMPARE(store.get(QStringLiteral("appearance"), QStringLiteral("darkMode")).toBool(), false);
    QCOMPARE(store.get(QStringLiteral("bar"), QStringLiteral("darkMode")).toBool(), false);

    // Single on-disk representation: config.json persists darkMode ONLY under `appearance`, not `bar`.
    QFile cf(store.configPath());
    QVERIFY(cf.open(QIODevice::ReadOnly));
    const QJsonObject root = QJsonDocument::fromJson(cf.readAll()).object();
    QCOMPARE(root.value(QStringLiteral("_version")).toInt(), 1);
    QCOMPARE(root.value(QStringLiteral("appearance")).toObject().value(QStringLiteral("darkMode")).toBool(), false);
    QVERIFY(!root.value(QStringLiteral("bar")).toObject().contains(QStringLiteral("darkMode")));

    // Theme cache updated atomically.
    QFile tf(store.themeCachePath());
    QVERIFY(tf.open(QIODevice::ReadOnly));
    const QJsonObject theme = QJsonDocument::fromJson(tf.readAll()).object();
    QCOMPARE(theme.value(QStringLiteral("dark")).toBool(), false);

    // Hydration precedence: if a hand-edited file has conflicting appearance.darkMode vs bar.darkMode,
    // canonical `appearance` wins.
    QJsonObject conflict = root;
    QJsonObject barObj = conflict.value(QStringLiteral("bar")).toObject();
    barObj.insert(QStringLiteral("darkMode"), true);
    conflict.insert(QStringLiteral("bar"), barObj);
    QFile cfOut(store.configPath());
    QVERIFY(cfOut.open(QIODevice::WriteOnly | QIODevice::Truncate));
    cfOut.write(QJsonDocument(conflict).toJson(QJsonDocument::Indented));
    cfOut.close();

    ConfigStore reloaded(cfg, st, cache);
    reloaded.initialize();
    QCOMPARE(reloaded.get(QStringLiteral("appearance"), QStringLiteral("darkMode")).toBool(), false);
    QCOMPARE(reloaded.get(QStringLiteral("bar"), QStringLiteral("darkMode")).toBool(), false);

    // State writes create state.json with atomic 0600 permissions and derive ephemeral keys from state.
    QVERIFY2(reloaded.patchState({{QStringLiteral("wpRestorePath"), QStringLiteral("/tmp/w.png")}}, &err),
             qPrintable(err));
    struct stat stBuf{};
    QCOMPARE(::stat(QFile::encodeName(reloaded.statePath()).constData(), &stBuf), 0);
    QCOMPARE(stBuf.st_mode & 0777, mode_t(0600));
    QCOMPARE(reloaded.get(QStringLiteral("bar"), QStringLiteral("wpRestorePath")).toString(),
             QStringLiteral("/tmp/w.png"));
}

void TestConfigStore::parseErrorRecoveryFutureVersionAndExternalDeletion()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString cfg = dir.path() + QStringLiteral("/cfg");
    const QString st = dir.path() + QStringLiteral("/state");
    const QString cache = dir.path() + QStringLiteral("/cache");

    ConfigStore store(cfg, st, cache);
    store.initialize();

    QString err;
    QVERIFY(store.set(QStringLiteral("input"), QStringLiteral("kbRepeatRate"), 34, &err));
    QFile origFile(store.configPath());
    QVERIFY(origFile.open(QIODevice::ReadOnly));
    const QByteArray lastValidBytes = origFile.readAll();
    origFile.close();

    // Corrupt config.json -> writes must block.
    QFile bad(store.configPath());
    QVERIFY(bad.open(QIODevice::WriteOnly | QIODevice::Truncate));
    bad.write("{broken");
    bad.close();

    QVERIFY(!store.set(QStringLiteral("input"), QStringLiteral("kbRepeatRate"), 36, &err));
    QVERIFY(store.writeBlocked());

    // Restore the EXACT previous valid bytes -> FileState::Invalid must force reload and unblock writes!
    QFile restored(store.configPath());
    QVERIFY(restored.open(QIODevice::WriteOnly | QIODevice::Truncate));
    restored.write(lastValidBytes);
    restored.close();

    QVERIFY2(store.set(QStringLiteral("input"), QStringLiteral("kbRepeatRate"), 38, &err), qPrintable(err));
    QVERIFY(!store.writeBlocked());
    QCOMPARE(store.get(QStringLiteral("input"), QStringLiteral("kbRepeatRate")).toInt(), 38);

    // Future _version > schemaVersion must block writes without clobbering.
    QFile fut(store.configPath());
    QVERIFY(fut.open(QIODevice::WriteOnly | QIODevice::Truncate));
    fut.write("{\"_version\": 99, \"input\": {\"kbRepeatRate\": 40}}\n");
    fut.close();

    QVERIFY(!store.set(QStringLiteral("input"), QStringLiteral("kbRepeatRate"), 30, &err));
    QVERIFY(store.writeBlocked());

    // External deletion resets back to defaults and unblocks writes.
    QVERIFY(QFile::remove(store.configPath()));
    QVERIFY2(store.set(QStringLiteral("input"), QStringLiteral("kbRepeatRate"), 30, &err), qPrintable(err));
    QVERIFY(!store.writeBlocked());
    QCOMPARE(store.get(QStringLiteral("input"), QStringLiteral("kbRepeatRate")).toInt(), 30);
}

void TestConfigStore::preWriteFreshnessUnknownSectionsAndSymlinkRefusal()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString cfg = dir.path() + QStringLiteral("/cfg");
    const QString st = dir.path() + QStringLiteral("/state");
    const QString cache = dir.path() + QStringLiteral("/cache");
    QVERIFY(QDir().mkpath(cfg + QStringLiteral("/lerp")));

    // Unknown top-level section must be preserved across saves.
    const QString cfgPath = cfg + QStringLiteral("/lerp/config.json");
    {
        QFile f(cfgPath);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{\"_version\": 1, \"customExtension\": {\"foo\": 42}, \"input\": {\"kbRepeatRate\": 31}}\n");
    }

    ConfigStore store(cfg, st, cache);
    store.initialize();
    QCOMPARE(store.get(QStringLiteral("input"), QStringLiteral("kbRepeatRate")).toInt(), 31);

    // Concurrent external edit right before daemon write (before watcher fires):
    // pre-write freshness check must preserve the external key edit!
    {
        QFile f(cfgPath);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("{\"_version\": 1, \"customExtension\": {\"foo\": 42}, \"dock\": {\"desktopIconSize\": 80}}\n");
    }
    QString err;
    QVERIFY2(store.set(QStringLiteral("input"), QStringLiteral("kbRepeatRate"), 33, &err), qPrintable(err));
    QCOMPARE(store.get(QStringLiteral("dock"), QStringLiteral("desktopIconSize")).toInt(), 80);

    QFile out(cfgPath);
    QVERIFY(out.open(QIODevice::ReadOnly));
    const QJsonObject saved = QJsonDocument::fromJson(out.readAll()).object();
    QCOMPARE(saved.value(QStringLiteral("customExtension")).toObject().value(QStringLiteral("foo")).toInt(), 42);
    QCOMPARE(saved.value(QStringLiteral("dock")).toObject().value(QStringLiteral("desktopIconSize")).toInt(), 80);

    // Symlink at config.json must be refused (anti-confused-deputy).
    const QString victim = dir.path() + QStringLiteral("/victim.txt");
    {
        QFile vf(victim);
        QVERIFY(vf.open(QIODevice::WriteOnly));
        vf.write("DO_NOT_TOUCH");
    }
    QVERIFY(QFile::remove(cfgPath));
    QCOMPARE(::symlink(QFile::encodeName(victim).constData(), QFile::encodeName(cfgPath).constData()), 0);
    QVERIFY(!store.set(QStringLiteral("input"), QStringLiteral("kbRepeatRate"), 35, &err));
    QFile vfCheck(victim);
    QVERIFY(vfCheck.open(QIODevice::ReadOnly));
    QCOMPARE(vfCheck.readAll(), QByteArrayLiteral("DO_NOT_TOUCH"));
}

void TestConfigStore::patchBatchIsAtomicAndHonestOnStateWriteFailure()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString cfg = dir.path() + QStringLiteral("/cfg");
    const QString st = dir.path() + QStringLiteral("/state");
    const QString cache = dir.path() + QStringLiteral("/cache");
    ConfigStore store(cfg, st, cache);
    store.initialize();

    const bool origDark = store.get(QStringLiteral("appearance"), QStringLiteral("darkMode")).toBool();
    QString err;
    QVERIFY(!store.patchBatch(
        {
            {QStringLiteral("appearance"), QVariantMap{{QStringLiteral("darkMode"), !origDark}}},
            {QStringLiteral("glass"), QVariantMap{{QStringLiteral("nonexistentKey"), true}}},
        },
        &err));
    QCOMPARE(store.get(QStringLiteral("appearance"), QStringLiteral("darkMode")).toBool(), origDark);
    QVERIFY(!QFileInfo::exists(store.configPath()));

    // Injected post-config-commit state-write failure (>4 MiB state payload triggers
    // write-size cap AFTER config.json is already committed): verify honest partial error,
    // committed config on disk + in memory, emitted config delta, and rolled-back state.
    QSignalSpy valSpy(&store, &ConfigStore::valuesChanged);
    const QString hugeStateVal(5 * 1024 * 1024, QLatin1Char('x'));
    QVERIFY(!store.patchBatch(
        {
            {QStringLiteral("input"), QVariantMap{{QStringLiteral("kbRepeatRate"), 45}}},
            {QStringLiteral("bar"), QVariantMap{{QStringLiteral("wpRestorePath"), hugeStateVal}}},
        },
        &err));
    QVERIFY2(err.contains(QStringLiteral("partial")) || err.contains(QStringLiteral("state.json")),
             qPrintable(err));
    // Config WAS committed both in memory and on disk, and valuesChanged was emitted.
    QCOMPARE(store.get(QStringLiteral("input"), QStringLiteral("kbRepeatRate")).toInt(), 45);
    QVERIFY(QFileInfo::exists(store.configPath()));
    QFile cfgCheck(store.configPath());
    QVERIFY(cfgCheck.open(QIODevice::ReadOnly));
    const QJsonObject cfgDisk = QJsonDocument::fromJson(cfgCheck.readAll()).object();
    QCOMPARE(cfgDisk.value(QStringLiteral("input")).toObject().value(QStringLiteral("kbRepeatRate")).toInt(), 45);
    QVERIFY(valSpy.count() >= 1);
    // State was NOT persisted and memory matches disk (no phantom state).
    QVERIFY(!store.state().contains(QStringLiteral("wpRestorePath")));

    // Direct patchState / removeStateKey on ephemeral keys MUST emit valuesChanged for
    // their owning sections (`bar` for wpRestorePath, `spotlight` for emojiRecent).
    valSpy.clear();
    QVERIFY2(store.patchState({
                 {QStringLiteral("wpRestorePath"), QStringLiteral("/tmp/wall.png")},
                 {QStringLiteral("emojiRecent"), QJsonArray{QStringLiteral("🔥")}},
             }, &err),
             qPrintable(err));
    QCOMPARE(valSpy.count(), 1);
    {
        const auto eph = valSpy.last().at(0).value<QList<ConfigStore::ChangeEntry>>();
        bool sawBarWp = false;
        bool sawSpotEmoji = false;
        for (const auto &c : eph) {
            if (c.section == QLatin1String("bar") && c.key == QLatin1String("wpRestorePath"))
                sawBarWp = true;
            if (c.section == QLatin1String("spotlight") && c.key == QLatin1String("emojiRecent"))
                sawSpotEmoji = true;
        }
        QVERIFY(sawBarWp);
        QVERIFY(sawSpotEmoji);
    }
    QCOMPARE(store.get(QStringLiteral("bar"), QStringLiteral("wpRestorePath")).toString(),
             QStringLiteral("/tmp/wall.png"));
    QCOMPARE(store.get(QStringLiteral("spotlight"), QStringLiteral("emojiRecent")).toStringList(),
             QStringList{QStringLiteral("🔥")});
    valSpy.clear();
    QVERIFY2(store.removeStateKey(QStringLiteral("wpRestorePath"), &err), qPrintable(err));
    QVERIFY2(store.removeStateKey(QStringLiteral("emojiRecent"), &err), qPrintable(err));
    QCOMPARE(valSpy.count(), 2);
    QCOMPARE(valSpy.last().at(0).value<QList<ConfigStore::ChangeEntry>>().first().section,
             QStringLiteral("spotlight"));
    QCOMPARE(store.get(QStringLiteral("bar"), QStringLiteral("wpRestorePath")).toString(), QString());
    QVERIFY(store.get(QStringLiteral("spotlight"), QStringLiteral("emojiRecent")).toStringList().isEmpty());

    // External config edit on appearance.darkMode MUST emit valuesChanged for BOTH appearance and bar.
    valSpy.clear();
    QJsonObject extDoc = cfgDisk;
    QJsonObject extApp = extDoc.value(QStringLiteral("appearance")).toObject();
    extApp.insert(QStringLiteral("darkMode"), !origDark);
    extDoc.insert(QStringLiteral("appearance"), extApp);
    {
        QFile extF(store.configPath());
        QVERIFY(extF.open(QIODevice::WriteOnly | QIODevice::Truncate));
        extF.write(QJsonDocument(extDoc).toJson(QJsonDocument::Indented));
    }
    QTRY_VERIFY_WITH_TIMEOUT(valSpy.count() >= 1, 2000);
    bool sawApp = false;
    bool sawBar = false;
    const auto entries = valSpy.last().at(0).value<QList<ConfigStore::ChangeEntry>>();
    for (const auto &c : entries) {
        if (c.section == QLatin1String("appearance") && c.key == QLatin1String("darkMode"))
            sawApp = true;
        if (c.section == QLatin1String("bar") && c.key == QLatin1String("darkMode"))
            sawBar = true;
    }
    QVERIFY(sawApp);
    QVERIFY(sawBar);
}

void TestConfigStore::patchBatchAliasCanonicalizationAndEphemeralValidation()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    ConfigStore store(dir.path() + QStringLiteral("/cfg"),
                      dir.path() + QStringLiteral("/state"),
                      dir.path() + QStringLiteral("/cache"));
    store.initialize();

    QSignalSpy valSpy(&store, &ConfigStore::valuesChanged);
    QString err;
    QJsonObject applied;
    // Both `appearance` and stale `bar` mirror in the same batch:
    // canonical `appearance` (false) MUST win over stale `bar` (true).
    QVERIFY2(store.patchBatch(
                 {
                     {QStringLiteral("appearance"), QVariantMap{{QStringLiteral("darkMode"), false}}},
                     {QStringLiteral("bar"), QVariantMap{{QStringLiteral("darkMode"), true}}},
                 },
                 &err, &applied),
             qPrintable(err));
    QCOMPARE(store.get(QStringLiteral("appearance"), QStringLiteral("darkMode")).toBool(), false);
    QCOMPARE(store.get(QStringLiteral("bar"), QStringLiteral("darkMode")).toBool(), false);
    QCOMPARE(applied.value(QStringLiteral("appearance")).toObject().value(QStringLiteral("darkMode")).toBool(), false);
    QCOMPARE(applied.value(QStringLiteral("bar")).toObject().value(QStringLiteral("darkMode")).toBool(), false);

    // Ephemeral keys are schema-validated on write (rejects non-string element in emojiRecent).
    QVERIFY(!store.set(QStringLiteral("spotlight"), QStringLiteral("emojiRecent"),
                       QVariantList{QStringLiteral("ok"), 123}, &err));
    QVERIFY(!store.patchState(
        QJsonObject{{QStringLiteral("emojiRecent"), QJsonArray{QStringLiteral("ok"), 123}}},
        &err));
    QVERIFY2(store.set(QStringLiteral("spotlight"), QStringLiteral("emojiRecent"),
                       QVariantList{QStringLiteral("😀")}, &err),
             qPrintable(err));

    // Ephemeral keys are also schema-validated when loaded from state.json.
    {
        QFile sf(store.statePath());
        QVERIFY(sf.open(QIODevice::WriteOnly | QIODevice::Truncate));
        sf.write("{\"_version\":1,\"emojiRecent\":[\"ok\",123],\"customState\":\"keep\"}\n");
    }
    ConfigStore reloaded(dir.path() + QStringLiteral("/cfg"),
                         dir.path() + QStringLiteral("/state"),
                         dir.path() + QStringLiteral("/cache"));
    reloaded.initialize();
    QVERIFY(!reloaded.state().contains(QStringLiteral("emojiRecent")));
    QCOMPARE(reloaded.state().value(QStringLiteral("customState")).toString(),
             QStringLiteral("keep"));
}

void TestConfigStore::monitorOverridesStayScopedAndVersionGuarded()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    ConfigStore store(dir.path() + QStringLiteral("/cfg"),
                      dir.path() + QStringLiteral("/state"),
                      dir.path() + QStringLiteral("/cache"));
    store.initialize();

    QSignalSpy globalSpy(&store, &ConfigStore::valuesChanged);
    QSignalSpy ovSpy(&store, &ConfigStore::monitorOverrideChanged);

    QString err;
    QVariant coerced;
    QVERIFY2(store.setMonitorOverride(QStringLiteral("dock"), QStringLiteral("eDP-1"),
                                      QStringLiteral("desktopIconSize"), 80, &err, &coerced),
             qPrintable(err));
    QCOMPARE(coerced.toInt(), 80);
    QCOMPARE(globalSpy.count(), 0);
    QCOMPARE(ovSpy.count(), 1);
    QCOMPARE(store.effectiveForScreen(QStringLiteral("dock"), QStringLiteral("eDP-1"))
                 .value(QStringLiteral("desktopIconSize")).toInt(),
             80);
}

void TestConfigStore::daemonPeerAuthTokenShutdownAndCliRoundtrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString cfg = dir.path() + QStringLiteral("/cfg");
    const QString st = dir.path() + QStringLiteral("/state");
    const QString cache = dir.path() + QStringLiteral("/cache");
    const QString busPath = dir.path() + QStringLiteral("/lerp-admin/bus");

    SettingsDaemon daemon1(cfg, st, cache, busPath, QStringLiteral("none"));
    QString err;
    QVERIFY2(daemon1.start(&err), qPrintable(err));

    // Token file must exist with 0600 permissions inside 0700 directory.
    struct stat tokSt{};
    const QString tokPath = defaultAdminTokenPath(busPath);
    QCOMPARE(::stat(QFile::encodeName(tokPath).constData(), &tokSt), 0);
    QCOMPARE(tokSt.st_mode & 0777, mode_t(0600));

    // Second daemon on same admin bus must fail cleanly via flock.
    SettingsDaemon daemon2(cfg, st, cache, busPath, QStringLiteral("none"));
    QString err2;
    QVERIFY(!daemon2.start(&err2));
    QVERIFY(!err2.isEmpty());

    // Unauthenticated peer & wrong-token peer MUST be rejected on the admin bus!
    bool unauthRejected = false;
    bool wrongTokRejected = false;
    QThread *attacker = QThread::create([&]() {
        QDBusConnection peer = QDBusConnection::connectToPeer(
            QStringLiteral("unix:path=") + busPath, QStringLiteral("unauth-test-peer"));
        if (!peer.isConnected())
            return;
        QDBusMessage setMsg = QDBusMessage::createMethodCall(
            QString(), QStringLiteral("/org/lerp/Settings/Admin"),
            QStringLiteral("org.lerp.Settings.Admin"), QStringLiteral("Set"));
        setMsg << QStringLiteral("input") << QStringLiteral("kbRepeatRate") << QStringLiteral("40");
        const QDBusMessage r1 = peer.call(setMsg, QDBus::Block, 2000);
        if (r1.type() == QDBusMessage::ReplyMessage && !r1.arguments().isEmpty()) {
            const QJsonObject o = QJsonDocument::fromJson(r1.arguments().at(0).toString().toUtf8()).object();
            unauthRejected = !o.value(QStringLiteral("ok")).toBool(true);
        }

        QDBusMessage authMsg = QDBusMessage::createMethodCall(
            QString(), QStringLiteral("/org/lerp/Settings/Admin"),
            QStringLiteral("org.lerp.Settings.Admin"), QStringLiteral("Authenticate"));
        authMsg << QStringLiteral("wrong-token");
        const QDBusMessage r2 = peer.call(authMsg, QDBus::Block, 2000);
        if (r2.type() == QDBusMessage::ReplyMessage && !r2.arguments().isEmpty()) {
            const QJsonObject o = QJsonDocument::fromJson(r2.arguments().at(0).toString().toUtf8()).object();
            wrongTokRejected = !o.value(QStringLiteral("ok")).toBool(true);
        }
        QDBusConnection::disconnectFromPeer(QStringLiteral("unauth-test-peer"));
    });
    attacker->start();
    QElapsedTimer timer;
    timer.start();
    while (attacker->isRunning() && timer.elapsed() < 4000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    QVERIFY(attacker->wait(1000));
    delete attacker;
    QVERIFY(unauthRejected);
    QVERIFY(wrongTokRejected);
    QCOMPARE(daemon1.store()->get(QStringLiteral("input"), QStringLiteral("kbRepeatRate")).toInt(), 35);

    // Run real client CLI (`lerp-config-ctl`) for set + patch-batch.
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LERP_SETTINGS_ADMIN_BUS"), busPath);
    env.insert(QStringLiteral("LERP_SETTINGS_DBUS_SERVICE"), QStringLiteral("none"));

    QProcess ctl;
    ctl.setProcessEnvironment(env);
    ctl.start(QStringLiteral(LERP_CONFIG_CTL_BIN),
              {QStringLiteral("patch-batch"), QStringLiteral("{\"input\":{\"kbRepeatRate\":44},\"dock\":{\"desktopIconSize\":80}}")});
    QVERIFY(ctl.waitForStarted(2000));
    timer.restart();
    while (ctl.state() != QProcess::NotRunning && timer.elapsed() < 4000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    QCOMPARE(ctl.exitCode(), 0);

    // CLI get MUST exit non-zero when the D-Bus service is unreachable (never silent exit 0 + null).
    QProcess ctlFail;
    ctlFail.setProcessEnvironment(env); // LERP_SETTINGS_DBUS_SERVICE=none
    ctlFail.start(QStringLiteral(LERP_CONFIG_CTL_BIN),
                  {QStringLiteral("get"), QStringLiteral("appearance"), QStringLiteral("darkMode")});
    QVERIFY(ctlFail.waitForStarted(2000));
    QVERIFY(ctlFail.waitForFinished(3000));
    QCOMPARE(ctlFail.exitCode(), 1);

    // Exercise SettingsAdminClient from worker thread AND keep peer connected across daemon1.shutdown()
    // to prove synchronous peer teardown never hits UAF on m_store.
    qputenv("LERP_SETTINGS_ADMIN_BUS", busPath.toLocal8Bit());
    bool workerOk = false;
    QString workerErr;
    SettingsAdminClient *liveClient = nullptr;
    QThread *worker = QThread::create([&]() {
        liveClient = new SettingsAdminClient();
        QJsonObject pingRes;
        if (!liveClient->ping(&pingRes, &workerErr) || !pingRes.value(QStringLiteral("ok")).toBool())
            return;
        if (!liveClient->patchState(QJsonObject{{QStringLiteral("testKey"), QStringLiteral("hello")}}, &workerErr))
            return;
        workerOk = true;
    });
    worker->start();
    timer.restart();
    while (worker->isRunning() && timer.elapsed() < 4000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    QVERIFY(worker->wait(1000));
    delete worker;
    qunsetenv("LERP_SETTINGS_ADMIN_BUS");

    QVERIFY2(workerOk, qPrintable(workerErr));
    QCOMPARE(daemon1.store()->get(QStringLiteral("input"), QStringLiteral("kbRepeatRate")).toInt(), 44);
    QCOMPARE(daemon1.store()->get(QStringLiteral("dock"), QStringLiteral("desktopIconSize")).toInt(), 80);
    QCOMPARE(daemon1.store()->state().value(QStringLiteral("testKey")).toString(), QStringLiteral("hello"));

    // Idempotent shutdown with a live connected peer must succeed cleanly and remove token file.
    daemon1.shutdown();
    daemon1.shutdown();
    QVERIFY(!QFileInfo::exists(tokPath));
    delete liveClient;
}

void TestConfigStore::twoClientIsolatedSessionBusReactiveUpdate()
{
    const QString dbusDaemonBin = QStandardPaths::findExecutable(QStringLiteral("dbus-daemon"));
    if (dbusDaemonBin.isEmpty())
        QSKIP("dbus-daemon not available");

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString cfg = dir.path() + QStringLiteral("/cfg");
    const QString st = dir.path() + QStringLiteral("/state");
    const QString cache = dir.path() + QStringLiteral("/cache");
    const QString busPath = dir.path() + QStringLiteral("/lerp-admin/bus");
    const QString svcName = QStringLiteral("org.lerp.SettingsTest_%1").arg(::getpid());

    // Launch an isolated session bus so we test real cross-process D-Bus signals without
    // interfering with the user's live desktop daemon!
    QProcess busProc;
    busProc.start(dbusDaemonBin, {QStringLiteral("--session"), QStringLiteral("--nofork"),
                                  QStringLiteral("--print-address=1")});
    QVERIFY(busProc.waitForStarted(3000));
    QVERIFY(busProc.waitForReadyRead(3000));
    const QString busAddr = QString::fromUtf8(busProc.readAllStandardOutput()).trimmed();
    QVERIFY(!busAddr.isEmpty());

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("DBUS_SESSION_BUS_ADDRESS"), busAddr);
    env.insert(QStringLiteral("XDG_CONFIG_HOME"), cfg);
    env.insert(QStringLiteral("XDG_STATE_HOME"), st);
    env.insert(QStringLiteral("XDG_CACHE_HOME"), cache);
    env.insert(QStringLiteral("LERP_SETTINGS_ADMIN_BUS"), busPath);
    env.insert(QStringLiteral("LERP_SETTINGS_DBUS_SERVICE"), svcName);

    QProcess daemonProc;
    daemonProc.setProcessEnvironment(env);
    daemonProc.start(QStringLiteral(LERP_SETTINGSD_BIN), {});
    QVERIFY(daemonProc.waitForStarted(2000));
    QElapsedTimer t;
    t.start();
    while (!QFileInfo::exists(defaultAdminTokenPath(busPath)) && t.elapsed() < 3000)
        QTest::qWait(15);
    QVERIFY(QFileInfo::exists(defaultAdminTokenPath(busPath)));

    // Client B (reader) connects to the isolated session bus directly via connectToBus.
    QDBusConnection isoBus = QDBusConnection::connectToBus(busAddr, QStringLiteral("iso-session-bus"));
    QVERIFY(isoBus.isConnected());

    SectionSignalReceiver receiver;
    QVERIFY(isoBus.connect(
        svcName, QStringLiteral("/org/lerp/Settings"), QStringLiteral("org.lerp.Settings"),
        QStringLiteral("SectionChanged"), &receiver,
        SLOT(onSectionChanged(QString,QString))));
    QVERIFY(isoBus.connect(
        svcName, QStringLiteral("/org/lerp/Settings"), QStringLiteral("org.lerp.Settings"),
        QStringLiteral("Changed"), &receiver,
        SLOT(onChanged(QString))));

    // Spawn Client A (`lerp-config-ctl`) to write kbRepeatRate=999 (must be clamped by schema to 80)
    // and verify both cross-process SectionChanged delivery and GetSection canonical value.
    QProcess ctl;
    ctl.setProcessEnvironment(env);
    ctl.start(QStringLiteral(LERP_CONFIG_CTL_BIN),
              {QStringLiteral("set"), QStringLiteral("input"), QStringLiteral("kbRepeatRate"), QStringLiteral("999")});
    QVERIFY(ctl.waitForStarted(2000));
    QVERIFY(ctl.waitForFinished(3000));
    QCOMPARE(ctl.exitCode(), 0);

    QTRY_VERIFY_WITH_TIMEOUT(receiver.signalOrder.size() >= 2, 2000);
    QCOMPARE(receiver.signalOrder.at(0), QStringLiteral("SectionChanged"));
    QCOMPARE(receiver.signalOrder.at(1), QStringLiteral("Changed"));
    QCOMPARE(receiver.lastSection, QStringLiteral("input"));
    QCOMPARE(receiver.lastRepeatRate, 80);

    QDBusMessage getSec = QDBusMessage::createMethodCall(
        svcName, QStringLiteral("/org/lerp/Settings"),
        QStringLiteral("org.lerp.Settings"), QStringLiteral("GetSection"));
    getSec << QStringLiteral("input");
    const QDBusMessage rep = isoBus.call(getSec, QDBus::Block, 2000);
    QCOMPARE(rep.type(), QDBusMessage::ReplyMessage);
    const QJsonObject secObj = QJsonDocument::fromJson(rep.arguments().at(0).toString().toUtf8()).object();
    QCOMPARE(secObj.value(QStringLiteral("kbRepeatRate")).toInt(), 80);

    QDBusConnection::disconnectFromBus(QStringLiteral("iso-session-bus"));
    daemonProc.terminate();
    if (!daemonProc.waitForFinished(1500)) daemonProc.kill();
    busProc.terminate();
    if (!busProc.waitForFinished(1500)) busProc.kill();
}

void TestConfigStore::luaLongBracketQuotingIsCollisionFree()
{
    const QString tricky = QStringLiteral("{\"a\":\"hello ]=] world ]==] test\"}");
    const QString quoted = HyprSocketBridge::quoteLuaLongBracket(tricky);
    QVERIFY(quoted.startsWith(QStringLiteral("[===[")));
    QVERIFY(quoted.endsWith(QStringLiteral("]===]")));
    QVERIFY(quoted.contains(tricky));
}

QTEST_GUILESS_MAIN(TestConfigStore)
#include "tst_config_store.moc"
