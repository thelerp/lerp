#include <QtTest>

#include "ConfigStore.h"
#include "TypedSettings.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <unistd.h>

using namespace SettingsCore;

namespace {

struct ScopedEnvVar {
    QByteArray name;
    bool hadPrev = false;
    QByteArray prev;

    ScopedEnvVar(const char *k, const QByteArray &val)
        : name(k)
        , hadPrev(qEnvironmentVariableIsSet(k))
        , prev(qgetenv(k))
    {
        qputenv(name.constData(), val);
    }

    ~ScopedEnvVar()
    {
        if (hadPrev)
            qputenv(name.constData(), prev);
        else
            qunsetenv(name.constData());
    }
};

} // namespace

class TestTypedSettings : public QObject
{
    Q_OBJECT

private slots:
    void defaultsAndColdDiskSnapshot();
    void liveDaemonHydrationRemoteIsolationAndWrites();
};

void TestTypedSettings::defaultsAndColdDiskSnapshot()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString cfg = dir.path() + QStringLiteral("/cfg");
    QVERIFY(QDir().mkpath(cfg + QStringLiteral("/lerp")));

    {
        QFile f(cfg + QStringLiteral("/lerp/config.json"));
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("{\"_version\":1,\"appearance\":{\"darkMode\":false},\"glass\":{\"enabled\":\"false\"},\"bar\":{\"barHeight\":999,\"darkMode\":true},\"dock\":{\"iconSize\":60}}\n");
    }

    ScopedEnvVar envCfg("XDG_CONFIG_HOME", cfg.toUtf8());
    ScopedEnvVar envSvc("LERP_SETTINGS_DBUS_SERVICE", QByteArrayLiteral("none"));

    TypedSettings ts;
    QVERIFY(ts.ready());
    QVERIFY(!ts.hydrated());
    // reload() must return actual hydration status (false when daemon is offline).
    QVERIFY(!ts.reload());

    // Zero eager observer allocations.
    QVERIFY(!ts.appearance().darkMode.hasObservers());
    QVERIFY(!ts.bar().darkMode.hasObservers());
    QVERIFY(!ts.bar().barHeight.hasObservers());
    QVERIFY(!ts.dock().iconSize.hasObservers());
    QVERIFY(!ts.glass().opacity.hasObservers());
    QVERIFY(!ts.spotlight().spotlightEnabled.hasObservers());

    // Cold disk values validated through Schema + canonical appearance wins over bar mirror.
    QCOMPARE(ts.appearance().darkMode.get(), false);
    QCOMPARE(ts.bar().darkMode.get(), false);
    QCOMPARE(ts.glass().enabled.get(), false);
    QCOMPARE(ts.bar().barHeight.get(), 48); // clamped from 999
    QCOMPARE(ts.bar().barHeight(), 48);
    QCOMPARE(ts.dock().iconSize.get(), 60);
    // Unmodified defaults remain intact.
    QCOMPARE(ts.bar().showTray.get(), true);
    QCOMPARE(ts.glass().opacity.get(), 0.42);
    QCOMPARE(ts.spotlight().spotlightEnabled.get(), true);
    QCOMPARE(ts.sectionMap(QStringLiteral("bar")).value(QStringLiteral("barHeight")).toInt(), 48);
}

void TestTypedSettings::liveDaemonHydrationRemoteIsolationAndWrites()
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
    const QString svcName = QStringLiteral("org.lerp.TypedSettingsTest_%1").arg(::getpid());

    QProcess busProc;
    busProc.start(dbusDaemonBin, {QStringLiteral("--session"), QStringLiteral("--nofork"),
                                  QStringLiteral("--print-address=1")});
    QVERIFY(busProc.waitForStarted(3000));
    QVERIFY(busProc.waitForReadyRead(3000));
    const QString busAddr = QString::fromUtf8(busProc.readAllStandardOutput()).trimmed();
    QVERIFY(!busAddr.isEmpty());

    ScopedEnvVar envBus("DBUS_SESSION_BUS_ADDRESS", busAddr.toUtf8());
    ScopedEnvVar envCfg("XDG_CONFIG_HOME", cfg.toUtf8());
    ScopedEnvVar envSt("XDG_STATE_HOME", st.toUtf8());
    ScopedEnvVar envCache("XDG_CACHE_HOME", cache.toUtf8());
    ScopedEnvVar envAdmin("LERP_SETTINGS_ADMIN_BUS", busPath.toUtf8());
    ScopedEnvVar envSvc("LERP_SETTINGS_DBUS_SERVICE", svcName.toUtf8());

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

    // Wait briefly for D-Bus name registration so TypedSettings hydrates cleanly.
    TypedSettings ts;
    QTRY_VERIFY_WITH_TIMEOUT(ts.hydrated(), 3000);
    QCOMPARE(ts.bar().barHeight.get(), 28);
    QCOMPARE(ts.bar().showTray.get(), true);
    QCOMPARE(ts.dock().iconSize.get(), 52);

    QObject obsCtx;
    int barHeightCount = 0;
    int lastBarHeight = -1;
    int showTrayCount = 0;
    int dockIconCount = 0;
    ts.bar().barHeight.observe(&obsCtx, [&](const int &v) {
        ++barHeightCount;
        lastBarHeight = v;
    }, /*fireImmediately=*/true);
    QCOMPARE(barHeightCount, 1);
    QCOMPARE(lastBarHeight, 28);
    barHeightCount = 0;

    ts.bar().showTray.observe(&obsCtx, [&showTrayCount]() { ++showTrayCount; });
    ts.dock().iconSize.observe(&obsCtx, [&dockIconCount]() { ++dockIconCount; });
    QSignalSpy secSpy(&ts, &TypedSettings::sectionChanged);
    int keyChangedBarHeightCount = 0;
    int keyChangedSawBarHeight = -1;
    QObject::connect(&ts, &TypedSettings::keyChanged, &obsCtx,
                     [&](const QString &sec, const QString &key) {
                         if (sec == QLatin1String("bar") && key == QLatin1String("barHeight")) {
                             ++keyChangedBarHeightCount;
                             keyChangedSawBarHeight = ts.bar().barHeight.get();
                         }
                     });

    // Remote write via lerp-config-ctl -> must notify ONLY bar().barHeight
    // and keyChanged MUST observe the fresh value (never stale, never doubled).
    QProcess ctl;
    ctl.setProcessEnvironment(env);
    ctl.start(QStringLiteral(LERP_CONFIG_CTL_BIN),
              {QStringLiteral("set"), QStringLiteral("bar"), QStringLiteral("barHeight"), QStringLiteral("38")});
    QVERIFY(ctl.waitForStarted(2000));
    QVERIFY(ctl.waitForFinished(3000));
    QCOMPARE(ctl.exitCode(), 0);

    QTRY_COMPARE_WITH_TIMEOUT(ts.bar().barHeight.get(), 38, 2500);
    QCOMPARE(barHeightCount, 1);
    QCOMPARE(lastBarHeight, 38);
    QCOMPARE(keyChangedBarHeightCount, 1);
    QCOMPARE(keyChangedSawBarHeight, 38);
    QCOMPARE(showTrayCount, 0);
    QCOMPARE(dockIconCount, 0);
    QVERIFY(secSpy.count() >= 1);
    QCOMPARE(secSpy.last().at(0).toString(), QStringLiteral("bar"));

    // Local write via ts.set() must emit keyChanged EXACTLY ONCE (even after daemon echo arrives).
    keyChangedBarHeightCount = 0;
    QString err;
    QVERIFY2(ts.set(QStringLiteral("bar.barHeight"), 39, &err), qPrintable(err));
    QTest::qWait(80);
    QCOMPARE(keyChangedBarHeightCount, 1);
    QCOMPARE(keyChangedSawBarHeight, 39);
    barHeightCount = 1;

    // Rapid consecutive local writes without draining Qt event loop:
    // queued Session-Bus echo for 31 MUST NOT replay stale 31 after 32.
    {
        QObject rapidCtx;
        QList<int> obsSeen;
        QList<int> keySeen;
        ts.bar().barHeight.observe(&rapidCtx, [&obsSeen](const int &v) { obsSeen.append(v); });
        QObject::connect(&ts, &TypedSettings::keyChanged, &rapidCtx,
                         [&](const QString &sec, const QString &key) {
                             if (sec == QLatin1String("bar") && key == QLatin1String("barHeight"))
                                 keySeen.append(ts.bar().barHeight.get());
                         });
        QVERIFY2(ts.set(QStringLiteral("bar.barHeight"), 31, &err), qPrintable(err));
        QVERIFY2(ts.set(QStringLiteral("bar.barHeight"), 32, &err), qPrintable(err));
        QTest::qWait(100);
        QCOMPARE(ts.bar().barHeight.get(), 32);
        QCOMPARE(obsSeen, (QList<int>{31, 32}));
        QCOMPARE(keySeen, (QList<int>{31, 32}));
        QCOMPARE(barHeightCount, 3);
        barHeightCount = 1;
    }

    // Local C++ Setting::set, dotted-key write, and batch patch.
    QVERIFY2(ts.dock().iconSize.set(64, &err), qPrintable(err));
    QCOMPARE(ts.dock().iconSize.get(), 64);
    QCOMPARE(dockIconCount, 1);
    QCOMPARE(barHeightCount, 1);

    // Resetting `appearance` immediately syncs mirrored `bar.darkMode`.
    QVERIFY2(ts.set(QStringLiteral("appearance.darkMode"), false, &err), qPrintable(err));
    QCOMPARE(ts.bar().darkMode.get(), false);
    QVERIFY2(ts.reset(QStringLiteral("appearance"), {}, &err), qPrintable(err));
    QCOMPARE(ts.appearance().darkMode.get(), true);
    QCOMPARE(ts.bar().darkMode.get(), true);

    QVERIFY2(ts.patch(QVariantMap{
                 {QStringLiteral("bar"), QVariantMap{{QStringLiteral("showTray"), false}}},
             }, &err), qPrintable(err));
    QCOMPARE(ts.bar().showTray.get(), false);
    QCOMPARE(showTrayCount, 1);

    // Observer auto-prunes when context QObject is destroyed.
    {
        auto tempCtx = std::make_unique<QObject>();
        int tempCount = 0;
        ts.bar().barHeight.observe(tempCtx.get(), [&tempCount]() { ++tempCount; });
        QVERIFY(ts.bar().barHeight.hasObservers());
        tempCtx.reset();
        QVERIFY2(ts.set(QStringLiteral("bar.barHeight"), 41, &err), qPrintable(err));
        QCOMPARE(tempCount, 0);
    }

    // Reset domain restores defaults.
    QVERIFY2(ts.reset(QStringLiteral("bar"), {}, &err), qPrintable(err));
    QCOMPARE(ts.bar().barHeight.get(), 28);
    QCOMPARE(ts.bar().showTray.get(), true);

    // Destroying TypedSettings while an observer context outlives it must be safe.
    {
        QObject longLivedCtx;
        auto ephemeral = std::make_unique<TypedSettings>();
        QVERIFY(ephemeral->ready());
        ephemeral->bar().barHeight.observe(&longLivedCtx, [](const int &) {});
        ephemeral.reset();
        // longLivedCtx destructor fires destroyed() after Setting's ObserverList is gone.
    }

    daemonProc.terminate();
    if (!daemonProc.waitForFinished(1500))
        daemonProc.kill();
    busProc.terminate();
    if (!busProc.waitForFinished(1500))
        busProc.kill();
}

QTEST_GUILESS_MAIN(TestTypedSettings)
#include "tst_typed_settings.moc"
