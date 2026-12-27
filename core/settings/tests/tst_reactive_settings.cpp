#include <QtTest>

#include <lerp/kit/UI.hpp>

#include "ConfigStore.h"
#include "ReactiveSettings.hpp"
#include "TypedSettings.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <memory>
#include <unistd.h>

namespace ui = lerp::kit::ui;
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

struct DaemonFixture {
    QTemporaryDir dir;
    QProcess busProc;
    QProcess daemonProc;
    QString cfg;
    QString st;
    QString cache;
    QString busPath;
    QString svcName;
    QString busAddr;
    QProcessEnvironment env;

    bool start()
    {
        const QString dbusDaemonBin = QStandardPaths::findExecutable(QStringLiteral("dbus-daemon"));
        if (dbusDaemonBin.isEmpty() || !dir.isValid())
            return false;

        cfg = dir.path() + QStringLiteral("/cfg");
        st = dir.path() + QStringLiteral("/state");
        cache = dir.path() + QStringLiteral("/cache");
        busPath = dir.path() + QStringLiteral("/lerp-admin/bus");
        svcName = QStringLiteral("org.lerp.ReactiveSettingsTest_%1").arg(::getpid());

        busProc.start(dbusDaemonBin, {QStringLiteral("--session"), QStringLiteral("--nofork"),
                                      QStringLiteral("--print-address=1")});
        if (!busProc.waitForStarted(3000) || !busProc.waitForReadyRead(3000))
            return false;
        busAddr = QString::fromUtf8(busProc.readAllStandardOutput()).trimmed();
        if (busAddr.isEmpty())
            return false;

        env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("DBUS_SESSION_BUS_ADDRESS"), busAddr);
        env.insert(QStringLiteral("XDG_CONFIG_HOME"), cfg);
        env.insert(QStringLiteral("XDG_STATE_HOME"), st);
        env.insert(QStringLiteral("XDG_CACHE_HOME"), cache);
        env.insert(QStringLiteral("LERP_SETTINGS_ADMIN_BUS"), busPath);
        env.insert(QStringLiteral("LERP_SETTINGS_DBUS_SERVICE"), svcName);

        daemonProc.setProcessEnvironment(env);
        daemonProc.start(QStringLiteral(LERP_SETTINGSD_BIN), {});
        if (!daemonProc.waitForStarted(2000))
            return false;

        QElapsedTimer t;
        t.start();
        while (!QFileInfo::exists(defaultAdminTokenPath(busPath)) && t.elapsed() < 3000)
            QTest::qWait(15);
        return QFileInfo::exists(defaultAdminTokenPath(busPath));
    }

    ~DaemonFixture()
    {
        if (daemonProc.state() != QProcess::NotRunning) {
            daemonProc.terminate();
            if (!daemonProc.waitForFinished(1500))
                daemonProc.kill();
        }
        if (busProc.state() != QProcess::NotRunning) {
            busProc.terminate();
            if (!busProc.waitForFinished(1500))
                busProc.kill();
        }
    }
};

} // namespace

class TestReactiveSettings : public QObject
{
    Q_OBJECT

private slots:
    void lazyBindAndLifetimeSafety();
    void liveComputedAndTwoWayWidgetBindings();
    void rejectedWriteSnapBack();
};

void TestReactiveSettings::lazyBindAndLifetimeSafety()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString cfg = dir.path() + QStringLiteral("/cfg");
    QVERIFY(QDir().mkpath(cfg + QStringLiteral("/lerp")));

    ScopedEnvVar envCfg("XDG_CONFIG_HOME", cfg.toUtf8());
    ScopedEnvVar envSvc("LERP_SETTINGS_DBUS_SERVICE", QByteArrayLiteral("none"));

    {
        TypedSettings ts;
        // Unobserved settings allocate zero observer storage.
        QVERIFY(!ts.input().kbRepeatRate.hasObservers());
        QVERIFY(!ts.bar().showSeconds.hasObservers());
        QVERIFY(!ts.appearance().accent.hasObservers());

        {
            QObject scope;
            auto rateBinding = SettingsCore::bind(ts.input().kbRepeatRate, &scope);
            auto secondsBinding = SettingsCore::bind(ts.bar().showSeconds, &scope);
            auto accentBinding = SettingsCore::bind(ts.appearance().accent, &scope);

            QVERIFY(ts.input().kbRepeatRate.hasObservers());
            QVERIFY(ts.bar().showSeconds.hasObservers());
            QVERIFY(ts.appearance().accent.hasObservers());

            QCOMPARE(rateBinding.get(), ts.input().kbRepeatRate.get());
            QCOMPARE(secondsBinding.get(), ts.bar().showSeconds.get());
            QCOMPARE(accentBinding.get(), ts.appearance().accent.get());
            QCOMPARE(rateBinding.peek(), ts.input().kbRepeatRate.get());
            QCOMPARE(secondsBinding.peek(), ts.bar().showSeconds.get());
        }

        // Destroying `scope` auto-prunes observers cleanly.
        QVERIFY(!ts.input().kbRepeatRate.hasObservers());
        QVERIFY(!ts.bar().showSeconds.hasObservers());
        QVERIFY(!ts.appearance().accent.hasObservers());
    }

    // Destroying TypedSettings while Binding<T> and observer scope still live must be safe.
    QObject survivingScope;
    lerp::kit::Binding<int> danglingRate;
    lerp::kit::Binding<double> danglingRateDouble;
    int lastSeen = -1;
    {
        auto ts = std::make_unique<TypedSettings>();
        const int initial = ts->input().kbRepeatRate.get();
        danglingRate = SettingsCore::bind(ts->input().kbRepeatRate, &survivingScope);
        danglingRateDouble = SettingsCore::bindDouble(ts->input().kbRepeatRate, &survivingScope);
        danglingRate.observe(&survivingScope, [&lastSeen](const int &v) { lastSeen = v; });
        QCOMPARE(lastSeen, initial);
        ts.reset();
        QCOMPARE(danglingRate.get(), initial);
        QCOMPARE(qRound(danglingRateDouble.get()), initial);
        // Must be a safe no-op, never UAF.
        danglingRate.set(99);
        danglingRateDouble.set(77.0);
        QCOMPARE(danglingRate.get(), initial);
    }
}

void TestReactiveSettings::rejectedWriteSnapBack()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString cfg = dir.path() + QStringLiteral("/cfg");
    QVERIFY(QDir().mkpath(cfg + QStringLiteral("/lerp")));

    ScopedEnvVar envCfg("XDG_CONFIG_HOME", cfg.toUtf8());
    ScopedEnvVar envSvc("LERP_SETTINGS_DBUS_SERVICE", QByteArrayLiteral("none"));
    ScopedEnvVar envAdmin("LERP_SETTINGS_ADMIN_BUS",
                          (dir.path() + QStringLiteral("/missing-admin/bus")).toUtf8());

    TypedSettings ts;
    const bool origShowSeconds = ts.bar().showSeconds.get();
    const int origRepeatRate = ts.input().kbRepeatRate.get();

    auto window = std::make_unique<QQuickWindow>();
    window->resize(480, 320);

    auto secondsBinding = SettingsCore::bind(ts.bar().showSeconds, window.get());
    auto rateDoubleBinding = SettingsCore::bindDouble(ts.input().kbRepeatRate, window.get());

    lerp::kit::SwitchRow *switchRow = nullptr;
    lerp::kit::SliderRow *sliderRow = nullptr;
    auto root = ui::VStack(window->contentItem())
        .children(
            ui::SwitchRow(QStringLiteral("Show Seconds"))
                .bindChecked(secondsBinding)
                .ref(switchRow),
            ui::SliderRow(QStringLiteral("Repeat Rate"))
                .range(10, 80)
                .bindValue(rateDoubleBinding)
                .ref(sliderRow));
    Q_UNUSED(root);

    QVERIFY(switchRow != nullptr);
    QVERIFY(sliderRow != nullptr);

    // Simulate user flipping the switch & dragging the slider while daemon is offline.
    // Rejected writes MUST snap widgets back to the authoritative values.
    switchRow->setChecked(!origShowSeconds);
    secondsBinding.set(!origShowSeconds);
    QCOMPARE(switchRow->isChecked(), origShowSeconds);
    QCOMPARE(ts.bar().showSeconds.get(), origShowSeconds);

    sliderRow->setValue(44.0);
    rateDoubleBinding.set(44.0);
    QCOMPARE(qRound(sliderRow->value()), origRepeatRate);
    QCOMPARE(ts.input().kbRepeatRate.get(), origRepeatRate);
}

void TestReactiveSettings::liveComputedAndTwoWayWidgetBindings()
{
    if (QStandardPaths::findExecutable(QStringLiteral("dbus-daemon")).isEmpty())
        QSKIP("dbus-daemon not available");

    DaemonFixture fx;
    QVERIFY(fx.start());

    ScopedEnvVar envBus("DBUS_SESSION_BUS_ADDRESS", fx.busAddr.toUtf8());
    ScopedEnvVar envCfg("XDG_CONFIG_HOME", fx.cfg.toUtf8());
    ScopedEnvVar envSt("XDG_STATE_HOME", fx.st.toUtf8());
    ScopedEnvVar envCache("XDG_CACHE_HOME", fx.cache.toUtf8());
    ScopedEnvVar envAdmin("LERP_SETTINGS_ADMIN_BUS", fx.busPath.toUtf8());
    ScopedEnvVar envSvc("LERP_SETTINGS_DBUS_SERVICE", fx.svcName.toUtf8());

    TypedSettings ts;
    QTRY_VERIFY_WITH_TIMEOUT(ts.hydrated(), 3000);

    auto repeatRate = SettingsCore::bind(ts.input().kbRepeatRate);
    auto showSeconds = SettingsCore::bind(ts.bar().showSeconds);

    // 1) Auto-tracking computed() reacts to TypedSettings mutations
    auto summary = lerp::kit::computed([repeatRate, showSeconds]() {
        return QStringLiteral("%1:%2")
            .arg(repeatRate.get())
            .arg(showSeconds.get() ? 1 : 0);
    });

    const int initialRate = ts.input().kbRepeatRate.get();
    const bool initialSeconds = ts.bar().showSeconds.get();
    QCOMPARE(summary.get(), QStringLiteral("%1:%2").arg(initialRate).arg(initialSeconds ? 1 : 0));

    QString err;
    QVERIFY2(ts.set(QStringLiteral("input"), QStringLiteral("kbRepeatRate"), 40, &err), qPrintable(err));
    QCOMPARE(repeatRate.get(), 40);
    QCOMPARE(summary.get(), QStringLiteral("40:%1").arg(initialSeconds ? 1 : 0));

    QVERIFY2(ts.set(QStringLiteral("bar"), QStringLiteral("showSeconds"), !initialSeconds, &err), qPrintable(err));
    QCOMPARE(showSeconds.get(), !initialSeconds);
    QCOMPARE(summary.get(), QStringLiteral("40:%1").arg(!initialSeconds ? 1 : 0));

    // 2) Two-way declarative widget bindings + lifetime safety on window teardown
    const bool origShowSeconds = ts.bar().showSeconds.get();
    const int origRepeatRate = ts.input().kbRepeatRate.get();

    lerp::kit::SwitchRow *switchRow = nullptr;
    lerp::kit::SliderRow *sliderRow = nullptr;

    {
        auto window = std::make_unique<QQuickWindow>();
        window->resize(480, 320);

        auto scopedSeconds = SettingsCore::bind(ts.bar().showSeconds, window.get());
        auto scopedRateDouble = SettingsCore::bindDouble(ts.input().kbRepeatRate, window.get());

        auto root = ui::VStack(window->contentItem())
            .children(
                ui::SwitchRow(QStringLiteral("Show Seconds"))
                    .bindChecked(scopedSeconds)
                    .ref(switchRow),
                ui::SliderRow(QStringLiteral("Repeat Rate"))
                    .range(10, 80)
                    .bindValue(scopedRateDouble)
                    .ref(sliderRow));
        Q_UNUSED(root);

        QVERIFY(switchRow != nullptr);
        QVERIFY(sliderRow != nullptr);
        QCOMPARE(switchRow->isChecked(), origShowSeconds);
        QCOMPARE(qRound(sliderRow->value()), origRepeatRate);

        // TypedSettings -> widget propagation.
        QVERIFY2(ts.set(QStringLiteral("bar"), QStringLiteral("showSeconds"), !origShowSeconds, &err), qPrintable(err));
        QVERIFY2(ts.set(QStringLiteral("input"), QStringLiteral("kbRepeatRate"), 44, &err), qPrintable(err));
        QCOMPARE(switchRow->isChecked(), !origShowSeconds);
        QCOMPARE(qRound(sliderRow->value()), 44);

        // Widget/binding -> TypedSettings propagation.
        scopedSeconds.set(origShowSeconds);
        scopedRateDouble.set(36.0);
        QCOMPARE(ts.bar().showSeconds.get(), origShowSeconds);
        QCOMPARE(ts.input().kbRepeatRate.get(), 36);
        QCOMPARE(switchRow->isChecked(), origShowSeconds);
        QCOMPARE(qRound(sliderRow->value()), 36);

        // Destroying window must cleanly disconnect all scoped observers.
        window.reset();
    }

    err.clear();
    QVERIFY2(ts.set(QStringLiteral("input"), QStringLiteral("kbRepeatRate"), 32, &err), qPrintable(err));
    QVERIFY2(ts.set(QStringLiteral("bar"), QStringLiteral("showSeconds"), !origShowSeconds, &err), qPrintable(err));
    QCOMPARE(repeatRate.get(), 32);
    QCOMPARE(showSeconds.get(), !origShowSeconds);

    // 3) Synchronous observers on bindDebounced / bindDoubleDebounced immediately see
    //    the new pending value via binding.get() during state.set(), and nested writes win.
    {
        QObject scope;
        const int cur = ts.input().kbRepeatRate.get();
        auto debouncedInt = SettingsCore::bindDebounced(ts.input().kbRepeatRate, &scope, 50);
        int sawDuringInt = -1;
        bool didNest = false;
        debouncedInt.observe(&scope, [&](const int &) {
            sawDuringInt = debouncedInt.get();
            if (!didNest && sawDuringInt == cur + 5) {
                didNest = true;
                debouncedInt.set(cur + 7);
            }
        }, /*fireImmediately=*/false);
        debouncedInt.set(cur + 5);
        QCOMPARE(sawDuringInt, cur + 7);
        QCOMPARE(debouncedInt.get(), cur + 7);
        QTRY_COMPARE_WITH_TIMEOUT(ts.input().kbRepeatRate.get(), cur + 7, 1000);
        QTest::qWait(80);

        auto debouncedDbl = SettingsCore::bindDoubleDebounced(ts.input().kbRepeatRate, &scope, 50);
        int sawDuringDbl = -1;
        debouncedDbl.observe(&scope, [&](const double &) {
            sawDuringDbl = qRound(debouncedDbl.get());
        }, /*fireImmediately=*/false);
        debouncedDbl.set(static_cast<double>(cur));
        QCOMPARE(sawDuringDbl, cur);
        QTRY_COMPARE_WITH_TIMEOUT(ts.input().kbRepeatRate.get(), cur, 1000);
        QTest::qWait(80);
    }

    // 4) Debounced slider binding coalesces rapid drags into a single daemon write.
    {
        QTest::qWait(80); // drain prior synchronous writes' queued D-Bus broadcasts
        QObject scope;
        QList<int> seenValues;
        QObject::connect(&ts, &TypedSettings::keyChanged, &scope,
                         [&](const QString &sec, const QString &key) {
                             if (sec == QLatin1String("input") && key == QLatin1String("kbRepeatRate"))
                                 seenValues.append(ts.input().kbRepeatRate.get());
                         });
        auto debounced = SettingsCore::bindDoubleDebounced(ts.input().kbRepeatRate, &scope, 50);
        debounced.set(34.0);
        debounced.set(36.0);
        debounced.set(38.0);
        debounced.set(42.0);
        // Immediate reactive state reflects latest drag before daemon flush.
        QCOMPARE(qRound(debounced.get()), 42);
        QCOMPARE(ts.input().kbRepeatRate.get(), 32);
        QTRY_COMPARE_WITH_TIMEOUT(ts.input().kbRepeatRate.get(), 42, 1000);
        QTest::qWait(80);
        QCOMPARE(seenValues, (QList<int>{42}));
    }
}

QTEST_MAIN(TestReactiveSettings)
#include "tst_reactive_settings.moc"
