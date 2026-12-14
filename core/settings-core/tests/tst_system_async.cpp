#include "tst_system_common.h"

class TestSystem : public QObject
{
    Q_OBJECT

private slots:
    void keyedListModelSurgicalDiff();
    void asyncRunnerGenerationCancellation();
    void asyncRefreshAndReactiveModels();
};

void TestSystem::keyedListModelSurgicalDiff()
{
    KeyedListModel model(QStringLiteral("id"));
    QCOMPARE(model.rowCount(), 0);
    QCOMPARE(model.property("count").toInt(), 0);
    QCOMPARE(model.roleNames().value(KeyedListModel::EntryRole), QByteArrayLiteral("modelData"));
    QCOMPARE(model.roleNames().value(KeyedListModel::KeyRole), QByteArrayLiteral("itemKey"));

    QSignalSpy insertedSpy(&model, &QAbstractItemModel::rowsInserted);
    QSignalSpy removedSpy(&model, &QAbstractItemModel::rowsRemoved);
    QSignalSpy movedSpy(&model, &QAbstractItemModel::rowsMoved);
    QSignalSpy dataSpy(&model, &QAbstractItemModel::dataChanged);
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy countSpy(&model, &KeyedListModel::countChanged);

    auto clearSpies = [&]() {
        insertedSpy.clear();
        removedSpy.clear();
        movedSpy.clear();
        dataSpy.clear();
        resetSpy.clear();
        countSpy.clear();
    };

    auto makeItem = [](const QString &id, const QString &label, int val) -> QVariantMap {
        return QVariantMap{
            {QStringLiteral("id"), id},
            {QStringLiteral("label"), label},
            {QStringLiteral("val"), val},
        };
    };

    const QVariantMap itemA = makeItem(QStringLiteral("a"), QStringLiteral("Alpha"), 1);
    const QVariantMap itemB = makeItem(QStringLiteral("b"), QStringLiteral("Beta"), 2);
    const QVariantMap itemC = makeItem(QStringLiteral("c"), QStringLiteral("Gamma"), 3);

    // 1. Initial populate [a, b, c]
    model.update(QVariantList{itemA, itemB, itemC});
    QCOMPARE(model.rowCount(), 3);
    QCOMPARE(model.property("count").toInt(), 3);
    QCOMPARE(insertedSpy.count(), 3);
    QCOMPARE(insertedSpy.at(0).at(1).toInt(), 0);
    QCOMPARE(insertedSpy.at(0).at(2).toInt(), 0);
    QCOMPARE(insertedSpy.at(1).at(1).toInt(), 1);
    QCOMPARE(insertedSpy.at(1).at(2).toInt(), 1);
    QCOMPARE(insertedSpy.at(2).at(1).toInt(), 2);
    QCOMPARE(insertedSpy.at(2).at(2).toInt(), 2);
    QCOMPARE(removedSpy.count(), 0);
    QCOMPARE(movedSpy.count(), 0);
    QCOMPARE(dataSpy.count(), 0);
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(countSpy.count(), 1);

    QCOMPARE(model.get(0), itemA);
    QCOMPARE(model.get(1), itemB);
    QCOMPARE(model.get(2), itemC);
    QCOMPARE(model.get(-1), QVariantMap());
    QCOMPARE(model.get(3), QVariantMap());
    QCOMPARE(model.data(model.index(0), KeyedListModel::EntryRole).toMap(), itemA);
    QCOMPARE(model.data(model.index(1), Qt::DisplayRole).toMap(), itemB);
    QCOMPARE(model.data(model.index(2), KeyedListModel::KeyRole).toString(), QStringLiteral("c"));
    QVERIFY(!model.data(model.index(3), KeyedListModel::EntryRole).isValid());
    QCOMPARE(model.toVariantList(), (QVariantList{itemA, itemB, itemC}));

    // 2. In-place update on b only -> dataChanged ONLY for row 1
    clearSpies();
    const QVariantMap itemB2 = makeItem(QStringLiteral("b"), QStringLiteral("Beta-Updated"), 20);
    model.update(QVariantList{itemA, itemB2, itemC});
    QCOMPARE(dataSpy.count(), 1);
    QCOMPARE(dataSpy.at(0).at(0).value<QModelIndex>().row(), 1);
    QCOMPARE(dataSpy.at(0).at(1).value<QModelIndex>().row(), 1);
    QCOMPARE(dataSpy.at(0).at(2).value<QList<int>>(), QList<int>{KeyedListModel::EntryRole});
    QCOMPARE(insertedSpy.count(), 0);
    QCOMPARE(removedSpy.count(), 0);
    QCOMPARE(movedSpy.count(), 0);
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(countSpy.count(), 0);
    QCOMPARE(model.get(1), itemB2);

    // 3. Reorder [c, a, b2] -> rowsMoved emitted, zero inserts/removes/resets
    clearSpies();
    model.update(QVariantList{itemC, itemA, itemB2});
    QCOMPARE(movedSpy.count(), 1);
    QCOMPARE(movedSpy.at(0).at(1).toInt(), 2);
    QCOMPARE(movedSpy.at(0).at(2).toInt(), 2);
    QCOMPARE(movedSpy.at(0).at(4).toInt(), 0);
    QCOMPARE(insertedSpy.count(), 0);
    QCOMPARE(removedSpy.count(), 0);
    QCOMPARE(dataSpy.count(), 0);
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(countSpy.count(), 0);
    QCOMPARE(model.get(0), itemC);
    QCOMPARE(model.get(1), itemA);
    QCOMPARE(model.get(2), itemB2);

    // 4. Mixed remove (a) + insert (d) + update (b2 -> b3): [c, d, b3]
    clearSpies();
    const QVariantMap itemD = makeItem(QStringLiteral("d"), QStringLiteral("Delta"), 4);
    const QVariantMap itemB3 = makeItem(QStringLiteral("b"), QStringLiteral("Beta-Final"), 200);
    model.update(QVariantList{itemC, itemD, itemB3});
    QCOMPARE(model.rowCount(), 3);
    QCOMPARE(removedSpy.count(), 1);
    QCOMPARE(removedSpy.at(0).at(1).toInt(), 1);
    QCOMPARE(removedSpy.at(0).at(2).toInt(), 1);
    QCOMPARE(insertedSpy.count(), 1);
    QCOMPARE(insertedSpy.at(0).at(1).toInt(), 1);
    QCOMPARE(insertedSpy.at(0).at(2).toInt(), 1);
    QCOMPARE(dataSpy.count(), 1);
    QCOMPARE(dataSpy.at(0).at(0).value<QModelIndex>().row(), 2);
    QCOMPARE(dataSpy.at(0).at(1).value<QModelIndex>().row(), 2);
    QCOMPARE(movedSpy.count(), 0);
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(countSpy.count(), 0);
    QCOMPARE(model.get(0), itemC);
    QCOMPARE(model.get(1), itemD);
    QCOMPARE(model.get(2), itemB3);

    // 5. No-op update with identical list -> zero signals emitted
    clearSpies();
    model.update(QVariantList{itemC, itemD, itemB3});
    QCOMPARE(insertedSpy.count(), 0);
    QCOMPARE(removedSpy.count(), 0);
    QCOMPARE(movedSpy.count(), 0);
    QCOMPARE(dataSpy.count(), 0);
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(countSpy.count(), 0);

    // 6. Clear to empty [] -> rowsRemoved (0..2), count == 0, modelReset == 0
    clearSpies();
    model.update(QVariantList{});
    QCOMPARE(model.rowCount(), 0);
    QCOMPARE(model.property("count").toInt(), 0);
    QCOMPARE(removedSpy.count(), 3);
    QCOMPARE(insertedSpy.count(), 0);
    QCOMPARE(movedSpy.count(), 0);
    QCOMPARE(dataSpy.count(), 0);
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(countSpy.count(), 1);
}

void TestSystem::asyncRunnerGenerationCancellation()
{
    QThreadPool *pool = QThreadPool::globalInstance();
    const int prevMaxThreads = pool->maxThreadCount();
    if (prevMaxThreads < 4)
        pool->setMaxThreadCount(4);
    auto restoreThreads = qScopeGuard([&]() {
        pool->waitForDone(5000);
        if (prevMaxThreads < 4)
            pool->setMaxThreadCount(prevMaxThreads);
    });

    struct Gate
    {
        QMutex mutex;
        QWaitCondition startedCond;
        QWaitCondition releaseCond;
        QWaitCondition finishedCond;
        bool started = false;
        bool released = false;
        bool finished = false;

        void markStartedAndWait()
        {
            QMutexLocker lock(&mutex);
            started = true;
            startedCond.wakeAll();
            while (!released) {
                if (!releaseCond.wait(&mutex, 5000))
                    break;
            }
        }

        void markFinished()
        {
            QMutexLocker lock(&mutex);
            finished = true;
            finishedCond.wakeAll();
        }

        bool waitStarted(int timeoutMs = 3000)
        {
            QMutexLocker lock(&mutex);
            while (!started) {
                if (!startedCond.wait(&mutex, timeoutMs))
                    return false;
            }
            return true;
        }

        void release()
        {
            QMutexLocker lock(&mutex);
            released = true;
            releaseCond.wakeAll();
        }

        bool waitFinished(int timeoutMs = 3000)
        {
            QMutexLocker lock(&mutex);
            while (!finished) {
                if (!finishedCond.wait(&mutex, timeoutMs))
                    return false;
            }
            return true;
        }
    };

    const QThread *guiThread = QThread::currentThread();

    // 1. Single task runs off-thread and delivers callback on owner's thread
    {
        QObject owner;
        LerpAsync::Runner runner(&owner);

        bool done = false;
        int value = 0;
        const QThread *workThread = nullptr;
        const QThread *doneThread = nullptr;

        runner.run(
            QStringLiteral("single"),
            [&]() {
                workThread = QThread::currentThread();
                return 42;
            },
            [&](int result) {
                doneThread = QThread::currentThread();
                value = result;
                done = true;
            });

        QTRY_COMPARE_WITH_TIMEOUT(done, true, 3000);
        QCOMPARE(value, 42);
        QCOMPARE(doneThread, guiThread);
        QVERIFY(workThread != nullptr);
        QVERIFY(workThread != guiThread);
    }

    // 2. Superseding task on same slot drops slow stale result
    {
        QObject owner;
        LerpAsync::Runner runner(&owner);

        auto slowGate = std::make_shared<Gate>();
        QList<int> received;

        runner.run(
            QStringLiteral("slot"),
            [slowGate]() {
                slowGate->markStartedAndWait();
                slowGate->markFinished();
                return 100;
            },
            [&](int result) { received.append(result); });

        QVERIFY(slowGate->waitStarted());

        // Immediately supersede on the same slot with a fast task.
        runner.run(
            QStringLiteral("slot"),
            []() { return 200; },
            [&](int result) { received.append(result); });

        QTRY_COMPARE_WITH_TIMEOUT(received.size(), 1, 3000);
        QCOMPARE(received.at(0), 200);

        slowGate->release();
        QVERIFY(slowGate->waitFinished());
        QCoreApplication::processEvents();
        QTest::qWait(30);
        QCOMPARE(received, QList<int>{200});
    }

    // 3. cancel("slot") and cancelAll() drop in-flight callbacks cleanly
    {
        QObject owner;
        LerpAsync::Runner runner(&owner);

        auto gateA = std::make_shared<Gate>();
        int callbackA = 0;
        runner.run(
            QStringLiteral("slotA"),
            [gateA]() {
                gateA->markStartedAndWait();
                gateA->markFinished();
                return 1;
            },
            [&](int) { ++callbackA; });

        QVERIFY(gateA->waitStarted());
        runner.cancel(QStringLiteral("slotA"));
        gateA->release();
        QVERIFY(gateA->waitFinished());
        QCoreApplication::processEvents();
        QTest::qWait(30);
        QCOMPARE(callbackA, 0);

        auto gateB = std::make_shared<Gate>();
        auto gateC = std::make_shared<Gate>();
        int callbackB = 0;
        int callbackC = 0;
        runner.run(
            QStringLiteral("slotB"),
            [gateB]() {
                gateB->markStartedAndWait();
                gateB->markFinished();
                return 2;
            },
            [&](int) { ++callbackB; });
        runner.run(
            QStringLiteral("slotC"),
            [gateC]() {
                gateC->markStartedAndWait();
                gateC->markFinished();
                return 3;
            },
            [&](int) { ++callbackC; });

        QVERIFY(gateB->waitStarted());
        QVERIFY(gateC->waitStarted());
        runner.cancelAll();
        gateB->release();
        gateC->release();
        QVERIFY(gateB->waitFinished());
        QVERIFY(gateC->waitFinished());
        QCoreApplication::processEvents();
        QTest::qWait(30);
        QCOMPARE(callbackB, 0);
        QCOMPARE(callbackC, 0);
    }

    // 4. Destroying the owner QObject while a worker is still running drops callback safely
    {
        struct AsyncOwner : QObject
        {
            LerpAsync::Runner runner{this};
        };

        auto gateD = std::make_shared<Gate>();
        auto callbackInvoked = std::make_shared<std::atomic<bool>>(false);

        auto owner = std::make_unique<AsyncOwner>();
        owner->runner.run(
            QStringLiteral("destroy"),
            [gateD]() {
                gateD->markStartedAndWait();
                gateD->markFinished();
                return 999;
            },
            [callbackInvoked](int) { callbackInvoked->store(true, std::memory_order_relaxed); });

        QVERIFY(gateD->waitStarted());
        owner.reset();
        gateD->release();
        QVERIFY(gateD->waitFinished());
        QCoreApplication::processEvents();
        QTest::qWait(30);
        QCOMPARE(callbackInvoked->load(std::memory_order_relaxed), false);
    }
}

void TestSystem::asyncRefreshAndReactiveModels()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());

    const QString efiDir = temp.filePath(QStringLiteral("efivars"));
    const QString etcDir = temp.filePath(QStringLiteral("etc"));
    const QString pamDir = temp.filePath(QStringLiteral("pam"));
    const QString powerDir = temp.filePath(QStringLiteral("power_supply"));
    const QString cfgDir = temp.filePath(QStringLiteral("config"));
    const QString dataDir = temp.filePath(QStringLiteral("data"));
    const QString stateDir = temp.filePath(QStringLiteral("state"));
    const QString emptyBinDir = temp.filePath(QStringLiteral("empty-bin"));
    QVERIFY(QDir().mkpath(efiDir));
    QVERIFY(QDir().mkpath(etcDir));
    QVERIFY(QDir().mkpath(pamDir));
    QVERIFY(QDir().mkpath(powerDir));
    QVERIFY(QDir().mkpath(cfgDir));
    QVERIFY(QDir().mkpath(dataDir));
    QVERIFY(QDir().mkpath(stateDir));
    QVERIFY(QDir().mkpath(emptyBinDir));

    writeFile(etcDir + QStringLiteral("/group"),
              "wheel:x:10:alice\n");
    writeFile(etcDir + QStringLiteral("/passwd"),
              "alice:x:1001:1001:Alice User:/home/user:/bin/bash\n"
              "bob:x:1002:1002:Bob User:/home/you:/bin/zsh\n");

    ScopedEnvVar envCfg("XDG_CONFIG_HOME", cfgDir.toUtf8());
    ScopedEnvVar envData("XDG_DATA_HOME", dataDir.toUtf8());
    ScopedEnvVar envState("XDG_STATE_HOME", stateDir.toUtf8());
    ScopedEnvVar envPath("PATH", emptyBinDir.toUtf8());
    ScopedEnvVar envSkipGs("LERP_SKIP_GSETTINGS", "1");
    ScopedEnvVar envHyprSock("LERP_HYPR_SOCKET", temp.filePath(QStringLiteral("missing-hypr.sock")).toUtf8());
    ScopedEnvVar envSpdSock("LERP_SPEECHD_SOCKET", temp.filePath(QStringLiteral("missing-spd.sock")).toUtf8());
    ScopedEnvVar envSecBus("LERP_SECURITY_BUS", "session");
    ScopedEnvVar envEfi("LERP_EFIVARS_ROOT", efiDir.toUtf8());
    ScopedEnvVar envEtc("LERP_ETC_ROOT", etcDir.toUtf8());
    ScopedEnvVar envPam("LERP_PAM_DIR", pamDir.toUtf8());
    ScopedEnvVar envPowerBus("LERP_POWER_BUS", "session");
    ScopedEnvVar envPowerRoot("LERP_POWER_SUPPLY_ROOT", powerDir.toUtf8());
    ScopedEnvVar envAccountsBus("LERP_ACCOUNTS_BUS", "session");
    ScopedEnvVar envAccountsSvc("LERP_ACCOUNTS_SERVICE", "org.lerp.test.nonexistent.accounts");
    ScopedEnvVar envSystemdBus("LERP_SYSTEMD_BUS", "session");
    ScopedEnvVar envTimedateSvc("LERP_TIMEDATE_SERVICE", "org.lerp.test.nonexistent.timedate1");
    ScopedEnvVar envHostnameSvc("LERP_HOSTNAME_SERVICE", "org.lerp.test.nonexistent.hostname1");
    ScopedEnvVar envLocaleSvc("LERP_LOCALE_SERVICE", "org.lerp.test.nonexistent.locale1");
    ScopedEnvVar envSystemdSvc("LERP_SYSTEMD_SERVICE", "org.lerp.test.nonexistent.systemd1");
    ScopedEnvVar envUDisksBus("LERP_UDISKS_BUS", "session");
    ScopedEnvVar envUDisksSvc("LERP_UDISKS_SERVICE", "org.lerp.test.nonexistent.udisks2");
    ScopedEnvVar envNetBus("LERP_NETWORK_BUS", "session");
    ScopedEnvVar envNmSvc("LERP_NM_SERVICE", "org.lerp.test.nonexistent.nm");
    ScopedEnvVar envBluezSvc("LERP_BLUEZ_SERVICE", "org.lerp.test.nonexistent.bluez");

    auto waitPool = qScopeGuard([&]() {
        QThreadPool::globalInstance()->waitForDone(5000);
        QCoreApplication::processEvents();
    });

    const QThread *guiThread = QThread::currentThread();

    // 1. SecurityBridge privacy/fingerprint + FirewallBridge async refreshes
    {
        SecurityBridge bridge;
        FirewallBridge fwBridge;
        const QThread *privThread = nullptr;
        const QThread *fpThread = nullptr;
        const QThread *fwThread = nullptr;
        connect(&bridge, &SecurityBridge::privacyReady, this,
                [&](const QVariantMap &) { privThread = QThread::currentThread(); });
        connect(&bridge, &SecurityBridge::fingerprintReady, this,
                [&](const QVariantMap &) { fpThread = QThread::currentThread(); });
        connect(&fwBridge, &FirewallBridge::firewallReady, this,
                [&](const QVariantMap &) { fwThread = QThread::currentThread(); });

        QSignalSpy privSpy(&bridge, &SecurityBridge::privacyReady);
        QSignalSpy fpSpy(&bridge, &SecurityBridge::fingerprintReady);
        QSignalSpy fwSpy(&fwBridge, &FirewallBridge::firewallReady);

        bridge.refreshPrivacy();
        bridge.refreshFingerprint();
        fwBridge.refreshFirewall();

        QTRY_COMPARE_WITH_TIMEOUT(privSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(fpSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(fwSpy.count(), 1, 5000);
        QCOMPARE(privThread, guiThread);
        QCOMPARE(fpThread, guiThread);
        QCOMPARE(fwThread, guiThread);
        QVERIFY(privSpy.at(0).at(0).toMap().contains(QStringLiteral("sbState")));
        QVERIFY(fpSpy.at(0).at(0).toMap().contains(QStringLiteral("pamEnabled")));
        QVERIFY(fwSpy.at(0).at(0).toMap().contains(QStringLiteral("backend")));

        bridge.cancelPending();
        fwBridge.cancelPending();
    }

    // 2. PowerBridge async refreshes
    {
        PowerBridge bridge;
        const QThread *batThread = nullptr;
        const QThread *profThread = nullptr;
        connect(&bridge, &PowerBridge::batteryReady, this,
                [&](const QVariantMap &) { batThread = QThread::currentThread(); });
        connect(&bridge, &PowerBridge::powerProfileReady, this,
                [&](const QVariantMap &) { profThread = QThread::currentThread(); });

        QSignalSpy batSpy(&bridge, &PowerBridge::batteryReady);
        QSignalSpy profSpy(&bridge, &PowerBridge::powerProfileReady);

        bridge.refreshBattery();
        bridge.refreshPowerProfile();

        QTRY_COMPARE_WITH_TIMEOUT(batSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(profSpy.count(), 1, 5000);
        QCOMPARE(batThread, guiThread);
        QCOMPARE(profThread, guiThread);
        QVERIFY(batSpy.at(0).at(0).toMap().contains(QStringLiteral("present")));
        QVERIFY(profSpy.at(0).at(0).toMap().contains(QStringLiteral("available")));

        bridge.cancelPending();
    }

    // 3. PrintersBridge async refresh + queuesModel
    {
        PrintersBridge bridge;
        auto *queuesModel = qobject_cast<KeyedListModel *>(bridge.queuesModel());
        QVERIFY(queuesModel != nullptr);

        const QThread *statusThread = nullptr;
        connect(&bridge, &PrintersBridge::statusReady, this,
                [&](const QVariantMap &) { statusThread = QThread::currentThread(); });
        QSignalSpy statusSpy(&bridge, &PrintersBridge::statusReady);

        bridge.refreshStatus();
        QTRY_COMPARE_WITH_TIMEOUT(statusSpy.count(), 1, 5000);
        QCOMPARE(statusThread, guiThread);
        const QVariantMap st = statusSpy.at(0).at(0).toMap();
        QVERIFY(st.contains(QStringLiteral("queues")));
        QCOMPARE(queuesModel->rowCount(), st.value(QStringLiteral("queues")).toList().size());

        bridge.cancelPending();
    }

    // 4. AccountsBridge async refresh + usersModel
    {
        AccountsBridge bridge;
        auto *usersModel = qobject_cast<KeyedListModel *>(bridge.usersModel());
        QVERIFY(usersModel != nullptr);

        const QThread *usersThread = nullptr;
        connect(&bridge, &AccountsBridge::usersReady, this,
                [&](const QVariantMap &) { usersThread = QThread::currentThread(); });
        QSignalSpy usersSpy(&bridge, &AccountsBridge::usersReady);

        bridge.refreshUsers();
        QTRY_COMPARE_WITH_TIMEOUT(usersSpy.count(), 1, 5000);
        QCOMPARE(usersThread, guiThread);
        const QVariantMap info = usersSpy.at(0).at(0).toMap();
        QVERIFY(info.contains(QStringLiteral("users")));
        const QVariantList users = info.value(QStringLiteral("users")).toList();
        QCOMPARE(users.size(), 2);
        QCOMPARE(usersModel->rowCount(), users.size());
        QCOMPARE(usersModel->toVariantList(), users);
        QCOMPARE(usersModel->data(usersModel->index(0), KeyedListModel::KeyRole).toString(),
                 users.at(0).toMap().value(QStringLiteral("uid")).toString());

        bridge.cancelPending();
    }

    // 5. SystemdBridge async refreshes (including unitStatus & timezones)
    {
        SystemdBridge bridge;
        const QThread *tdThread = nullptr;
        const QThread *tzThread = nullptr;
        const QThread *hnThread = nullptr;
        const QThread *locThread = nullptr;
        const QThread *shThread = nullptr;
        const QThread *unitThread = nullptr;
        connect(&bridge, &SystemdBridge::timedateReady, this,
                [&](const QVariantMap &) { tdThread = QThread::currentThread(); });
        connect(&bridge, &SystemdBridge::timezonesReady, this,
                [&](const QStringList &) { tzThread = QThread::currentThread(); });
        connect(&bridge, &SystemdBridge::hostnameReady, this,
                [&](const QVariantMap &) { hnThread = QThread::currentThread(); });
        connect(&bridge, &SystemdBridge::localeReady, this,
                [&](const QVariantMap &) { locThread = QThread::currentThread(); });
        connect(&bridge, &SystemdBridge::sharingReady, this,
                [&](const QVariantMap &) { shThread = QThread::currentThread(); });
        connect(&bridge, &SystemdBridge::unitStatusReady, this,
                [&](const QString &, const QVariantMap &) { unitThread = QThread::currentThread(); });

        QSignalSpy tdSpy(&bridge, &SystemdBridge::timedateReady);
        QSignalSpy tzSpy(&bridge, &SystemdBridge::timezonesReady);
        QSignalSpy hnSpy(&bridge, &SystemdBridge::hostnameReady);
        QSignalSpy locSpy(&bridge, &SystemdBridge::localeReady);
        QSignalSpy shSpy(&bridge, &SystemdBridge::sharingReady);
        QSignalSpy unitSpy(&bridge, &SystemdBridge::unitStatusReady);

        bridge.refreshTimedate();
        bridge.refreshTimezones();
        bridge.refreshHostname();
        bridge.refreshLocale();
        bridge.refreshSharing();
        bridge.refreshUnitStatus(QStringLiteral("sshd.service"));

        QTRY_COMPARE_WITH_TIMEOUT(tdSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(tzSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(hnSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(locSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(shSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(unitSpy.count(), 1, 5000);
        QCOMPARE(tdThread, guiThread);
        QCOMPARE(tzThread, guiThread);
        QCOMPARE(hnThread, guiThread);
        QCOMPARE(locThread, guiThread);
        QCOMPARE(shThread, guiThread);
        QCOMPARE(unitThread, guiThread);
        QCOMPARE(unitSpy.at(0).at(0).toString(), QStringLiteral("sshd.service"));
        QVERIFY(unitSpy.at(0).at(1).toMap().contains(QStringLiteral("exists")));

        bridge.cancelPending();

        // Immediate cancelPending() drops queued callbacks cleanly
        SystemdBridge cancelBridge;
        QSignalSpy cancelTzSpy(&cancelBridge, &SystemdBridge::timezonesReady);
        QSignalSpy cancelUnitSpy(&cancelBridge, &SystemdBridge::unitStatusReady);
        cancelBridge.refreshTimezones();
        cancelBridge.refreshUnitStatus(QStringLiteral("sshd.service"));
        cancelBridge.cancelPending();
        QThreadPool::globalInstance()->waitForDone(3000);
        QCoreApplication::processEvents();
        QCOMPARE(cancelTzSpy.count(), 0);
        QCOMPARE(cancelUnitSpy.count(), 0);
    }

    // 6. UDisks2Bridge async refreshes (volumes + diskSummary) + volumesModel
    {
        UDisks2Bridge bridge;
        auto *volumesModel = qobject_cast<KeyedListModel *>(bridge.volumesModel());
        QVERIFY(volumesModel != nullptr);

        const QThread *volThread = nullptr;
        const QThread *diskThread = nullptr;
        connect(&bridge, &UDisks2Bridge::volumesReady, this,
                [&](const QVariantList &) { volThread = QThread::currentThread(); });
        connect(&bridge, &UDisks2Bridge::diskSummaryReady, this,
                [&](const QVariantMap &) { diskThread = QThread::currentThread(); });
        QSignalSpy volSpy(&bridge, &UDisks2Bridge::volumesReady);
        QSignalSpy diskSpy(&bridge, &UDisks2Bridge::diskSummaryReady);

        bridge.refreshVolumes();
        bridge.refreshDiskSummary();
        QTRY_COMPARE_WITH_TIMEOUT(volSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(diskSpy.count(), 1, 5000);
        QCOMPARE(volThread, guiThread);
        QCOMPARE(diskThread, guiThread);
        QCOMPARE(volumesModel->rowCount(), volSpy.at(0).at(0).toList().size());
        const QVariantMap disk = diskSpy.at(0).at(0).toMap();
        QCOMPARE(disk.value(QStringLiteral("mount")).toString(), QStringLiteral("/"));
        QVERIFY(disk.contains(QStringLiteral("total")));
        QVERIFY(disk.contains(QStringLiteral("used")));

        bridge.cancelPending();

        UDisks2Bridge cancelBridge;
        QSignalSpy cancelDiskSpy(&cancelBridge, &UDisks2Bridge::diskSummaryReady);
        cancelBridge.refreshDiskSummary();
        cancelBridge.cancelPending();
        QThreadPool::globalInstance()->waitForDone(3000);
        QCoreApplication::processEvents();
        QCOMPARE(cancelDiskSpy.count(), 0);
    }

    // 7. NetworkBridge async refreshes + wifiModel / servicesModel / vpnModel
    {
        NetworkBridge bridge;
        BluetoothBridge btBridge;
        auto *wifiModel = qobject_cast<KeyedListModel *>(bridge.wifiModel());
        auto *servicesModel = qobject_cast<KeyedListModel *>(bridge.servicesModel());
        auto *vpnModel = qobject_cast<KeyedListModel *>(bridge.vpnModel());
        QVERIFY(wifiModel != nullptr);
        QVERIFY(servicesModel != nullptr);
        QVERIFY(vpnModel != nullptr);

        const QThread *wsThread = nullptr;
        const QThread *advThread = nullptr;
        const QThread *wdThread = nullptr;
        const QThread *svcThread = nullptr;
        const QThread *vpnThread = nullptr;
        const QThread *vdThread = nullptr;
        const QThread *apThread = nullptr;
        const QThread *btThread = nullptr;
        connect(&bridge, &NetworkBridge::wifiStateReady, this,
                [&](const QVariantMap &) { wsThread = QThread::currentThread(); });
        connect(&bridge, &NetworkBridge::wifiAdvancedReady, this,
                [&](const QVariantMap &) { advThread = QThread::currentThread(); });
        connect(&bridge, &NetworkBridge::wifiDetailsReady, this,
                [&](const QString &, const QVariantMap &) { wdThread = QThread::currentThread(); });
        connect(&bridge, &NetworkBridge::servicesReady, this,
                [&](const QVariantList &) { svcThread = QThread::currentThread(); });
        connect(&bridge, &NetworkBridge::vpnListReady, this,
                [&](const QVariantList &) { vpnThread = QThread::currentThread(); });
        connect(&bridge, &NetworkBridge::vpnDetailsReady, this,
                [&](const QString &, const QVariantMap &) { vdThread = QThread::currentThread(); });
        connect(&bridge, &NetworkBridge::wifiAccessPointsReady, this,
                [&](const QVariantList &) { apThread = QThread::currentThread(); });
        connect(&btBridge, &BluetoothBridge::btInfoReady, this,
                [&](const QString &, const QVariantMap &) { btThread = QThread::currentThread(); });

        QSignalSpy wsSpy(&bridge, &NetworkBridge::wifiStateReady);
        QSignalSpy advSpy(&bridge, &NetworkBridge::wifiAdvancedReady);
        QSignalSpy wdSpy(&bridge, &NetworkBridge::wifiDetailsReady);
        QSignalSpy svcSpy(&bridge, &NetworkBridge::servicesReady);
        QSignalSpy vpnSpy(&bridge, &NetworkBridge::vpnListReady);
        QSignalSpy vdSpy(&bridge, &NetworkBridge::vpnDetailsReady);
        QSignalSpy apSpy(&bridge, &NetworkBridge::wifiAccessPointsReady);
        QSignalSpy btSpy(&btBridge, &BluetoothBridge::btInfoReady);

        bridge.refreshWifiState();
        bridge.refreshWifiAdvanced();
        bridge.refreshWifiDetails(QStringLiteral("ActiveNet"));
        bridge.refreshServices();
        bridge.refreshVpnList();
        bridge.refreshVpnDetails(QStringLiteral("CorpVPN"));
        bridge.refreshWifiAccessPoints();
        btBridge.refreshBtInfo(QStringLiteral("AA:BB:CC:DD:EE:FF"));

        QTRY_COMPARE_WITH_TIMEOUT(wsSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(advSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(wdSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(svcSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(vpnSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(vdSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(apSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(btSpy.count(), 1, 5000);

        QCOMPARE(wsThread, guiThread);
        QCOMPARE(advThread, guiThread);
        QCOMPARE(wdThread, guiThread);
        QCOMPARE(svcThread, guiThread);
        QCOMPARE(vpnThread, guiThread);
        QCOMPARE(vdThread, guiThread);
        QCOMPARE(apThread, guiThread);
        QCOMPARE(btThread, guiThread);

        QCOMPARE(wdSpy.at(0).at(0).toString(), QStringLiteral("ActiveNet"));
        QCOMPARE(vdSpy.at(0).at(0).toString(), QStringLiteral("CorpVPN"));
        QCOMPARE(btSpy.at(0).at(0).toString(), QStringLiteral("AA:BB:CC:DD:EE:FF"));
        QVERIFY(advSpy.at(0).at(0).toMap().contains(QStringLiteral("available")));
        QCOMPARE(wifiModel->rowCount(), apSpy.at(0).at(0).toList().size());
        QCOMPARE(servicesModel->rowCount(), svcSpy.at(0).at(0).toList().size());
        QCOMPARE(vpnModel->rowCount(), vpnSpy.at(0).at(0).toList().size());

        bridge.cancelPending();

        NetworkBridge cancelBridge;
        BluetoothBridge cancelBtBridge;
        QSignalSpy cancelAdvSpy(&cancelBridge, &NetworkBridge::wifiAdvancedReady);
        QSignalSpy cancelWdSpy(&cancelBridge, &NetworkBridge::wifiDetailsReady);
        QSignalSpy cancelVdSpy(&cancelBridge, &NetworkBridge::vpnDetailsReady);
        QSignalSpy cancelBtSpy(&cancelBtBridge, &BluetoothBridge::btInfoReady);
        cancelBridge.refreshWifiAdvanced();
        cancelBridge.refreshWifiDetails(QStringLiteral("ActiveNet"));
        cancelBridge.refreshVpnDetails(QStringLiteral("CorpVPN"));
        cancelBtBridge.refreshBtInfo(QStringLiteral("AA:BB:CC:DD:EE:FF"));
        cancelBridge.cancelPending();
        cancelBtBridge.cancelPending();
        QThreadPool::globalInstance()->waitForDone(3000);
        QCoreApplication::processEvents();
        QCOMPARE(cancelAdvSpy.count(), 0);
        QCOMPARE(cancelWdSpy.count(), 0);
        QCOMPARE(cancelVdSpy.count(), 0);
        QCOMPARE(cancelBtSpy.count(), 0);
    }

    // 8. ClipboardBridge::entriesModel stays surgically in sync on load, remove, prune, and wipe
    {
        QTemporaryDir clipDir;
        QVERIFY(clipDir.isValid());

        const QJsonObject histRoot{
            {QStringLiteral("version"), 1},
            {QStringLiteral("nextId"), 3},
            {QStringLiteral("entries"),
             QJsonArray{
                 QJsonObject{
                     {QStringLiteral("id"), 3},
                     {QStringLiteral("ts"), 1700000003},
                     {QStringLiteral("kind"), QStringLiteral("text")},
                     {QStringLiteral("text"), QStringLiteral("Third entry")},
                 },
                 QJsonObject{
                     {QStringLiteral("id"), 2},
                     {QStringLiteral("ts"), 1700000002},
                     {QStringLiteral("kind"), QStringLiteral("text")},
                     {QStringLiteral("text"), QStringLiteral("Second entry")},
                 },
                 QJsonObject{
                     {QStringLiteral("id"), 1},
                     {QStringLiteral("ts"), 1700000001},
                     {QStringLiteral("kind"), QStringLiteral("text")},
                     {QStringLiteral("text"), QStringLiteral("First entry")},
                 },
             }},
        };
        writeFile(clipDir.filePath(QStringLiteral("clip-history.json")),
                  QJsonDocument(histRoot).toJson(QJsonDocument::Compact));

        ClipboardBridge clip;
        auto stopClip = qScopeGuard([&]() { clip.stop(); });
        auto *model = qobject_cast<KeyedListModel *>(clip.entriesModel());
        QVERIFY(model != nullptr);
        QCOMPARE(model->rowCount(), 0);

        QSignalSpy insertedSpy(model, &QAbstractItemModel::rowsInserted);
        QSignalSpy removedSpy(model, &QAbstractItemModel::rowsRemoved);
        QSignalSpy resetSpy(model, &QAbstractItemModel::modelReset);

        auto verifyInSync = [&]() {
            const QVariantList list = clip.entries();
            QCOMPARE(model->rowCount(), list.size());
            QCOMPARE(model->toVariantList(), list);
            for (int i = 0; i < list.size(); ++i) {
                const QVariantMap item = list.at(i).toMap();
                QCOMPARE(model->get(i), item);
                QCOMPARE(model->data(model->index(i), KeyedListModel::KeyRole).toString(),
                         item.value(QStringLiteral("id")).toString());
            }
        };

        clip.start(clipDir.path());
        verifyInSync();
        QCOMPARE(model->rowCount(), 3);
        QCOMPARE(insertedSpy.count(), 3);
        QCOMPARE(resetSpy.count(), 0);

        // Remove middle item (id 2) -> surgical single-row removal
        insertedSpy.clear();
        removedSpy.clear();
        QVERIFY(clip.removeEntry(2));
        verifyInSync();
        QCOMPARE(model->rowCount(), 2);
        QCOMPARE(removedSpy.count(), 1);
        QCOMPARE(removedSpy.at(0).at(1).toInt(), 1);
        QCOMPARE(removedSpy.at(0).at(2).toInt(), 1);
        QCOMPARE(insertedSpy.count(), 0);
        QCOMPARE(resetSpy.count(), 0);

        // Prune via setMaxEntries(1) -> surgical single-row removal of oldest entry
        removedSpy.clear();
        clip.setMaxEntries(1);
        verifyInSync();
        QCOMPARE(model->rowCount(), 1);
        QCOMPARE(removedSpy.count(), 1);
        QCOMPARE(resetSpy.count(), 0);

        // Wipe -> surgical removal to empty
        removedSpy.clear();
        clip.wipe();
        verifyInSync();
        QCOMPARE(model->rowCount(), 0);
        QCOMPARE(removedSpy.count(), 1);
        QCOMPARE(resetSpy.count(), 0);
    }

    // 9. Mock D-Bus services: reactive usersModel / servicesModel / vpnModel + detail/unit/timezone async queries
    if (QDBusConnection::sessionBus().isConnected()) {
        qDBusRegisterMetaType<TestUDisksInterfaceMap>();
        qDBusRegisterMetaType<TestUDisksManagedObjectsMap>();

        const QString pidStr = QString::number(QCoreApplication::applicationPid());
        const QString mockNmSvc = QStringLiteral("org.lerp.test.RichNm.p%1").arg(pidStr);
        const QString mockBluezSvc = QStringLiteral("org.lerp.test.RichBluez.p%1").arg(pidStr);
        const QString mockAccountsSvc = QStringLiteral("org.lerp.test.RichAccounts.p%1").arg(pidStr);
        const QString mockSystemdSvc = QStringLiteral("org.lerp.test.RichSystemd.p%1").arg(pidStr);
        const QString mockTimedateSvc = QStringLiteral("org.lerp.test.RichTimedate.p%1").arg(pidStr);

        struct RichMockServerThread : QThread
        {
            QString connName;
            QString nmSvc;
            QString bluezSvc;
            QString accountsSvc;
            QString systemdSvc;
            QString timedateSvc;

            QMutex readyMutex;
            QWaitCondition readyCond;
            bool initialized = false;
            bool ready = false;

            MockRichAccounts *accounts = nullptr;
            MockNmSettings *nmSettings = nullptr;
            MockTimedate1 *timedate = nullptr;

            void run() override
            {
                QDBusConnection bus =
                    QDBusConnection::connectToBus(QDBusConnection::SessionBus, connName);

                const QDBusObjectPath user1Path(QStringLiteral("/org/freedesktop/Accounts/User1001"));
                const QDBusObjectPath user2Path(QStringLiteral("/org/freedesktop/Accounts/User1002"));
                MockRichAccounts mockAccounts;
                mockAccounts.cachedUsers = {user1Path, user2Path};

                MockRichAccountsUser user1;
                user1.propUserName = QStringLiteral("alice");
                user1.propUid = 1001u;
                user1.propAccountType = 1;
                user1.propRealName = QStringLiteral("Alice Mock");
                user1.propHomeDirectory = QStringLiteral("/home/user");

                MockRichAccountsUser user2;
                user2.propUserName = QStringLiteral("bob");
                user2.propUid = 1002u;
                user2.propAccountType = 0;
                user2.propRealName = QStringLiteral("Bob Mock");
                user2.propHomeDirectory = QStringLiteral("/home/you");

                const QDBusObjectPath ethPath(QStringLiteral("/org/freedesktop/NetworkManager/Settings/1"));
                const QDBusObjectPath wifiPath(QStringLiteral("/org/freedesktop/NetworkManager/Settings/2"));
                const QDBusObjectPath vpnPath(QStringLiteral("/org/freedesktop/NetworkManager/Settings/3"));
                const QDBusObjectPath wgPath(QStringLiteral("/org/freedesktop/NetworkManager/Settings/4"));

                MockRichNmManager mockNmMgr;
                MockNmSettings mockNmSettings;
                mockNmSettings.connections = {ethPath, wifiPath, vpnPath, wgPath};

                MockNmConnection conEth;
                conEth.initialSettings = {
                    {QStringLiteral("connection"),
                     QVariantMap{
                         {QStringLiteral("id"), QStringLiteral("Wired")},
                         {QStringLiteral("uuid"), QStringLiteral("11111111-1111-1111-1111-111111111111")},
                         {QStringLiteral("type"), QStringLiteral("802-3-ethernet")},
                         {QStringLiteral("interface-name"), QStringLiteral("eth0")},
                     }},
                };

                MockNmConnection conWifi;
                conWifi.initialSettings = {
                    {QStringLiteral("connection"),
                     QVariantMap{
                         {QStringLiteral("id"), QStringLiteral("ActiveNet")},
                         {QStringLiteral("uuid"), QStringLiteral("22222222-2222-2222-2222-222222222222")},
                         {QStringLiteral("type"), QStringLiteral("802-11-wireless")},
                     }},
                    {QStringLiteral("802-11-wireless"),
                     QVariantMap{
                         {QStringLiteral("ssid"), QByteArrayLiteral("ActiveNet")},
                     }},
                    {QStringLiteral("802-11-wireless-security"),
                     QVariantMap{
                         {QStringLiteral("key-mgmt"), QStringLiteral("wpa-psk")},
                     }},
                };

                MockNmConnection conVpn;
                conVpn.initialSettings = {
                    {QStringLiteral("connection"),
                     QVariantMap{
                         {QStringLiteral("id"), QStringLiteral("CorpVPN")},
                         {QStringLiteral("uuid"), QStringLiteral("33333333-3333-3333-3333-333333333333")},
                         {QStringLiteral("type"), QStringLiteral("vpn")},
                     }},
                    {QStringLiteral("vpn"),
                     QVariantMap{
                         {QStringLiteral("service-type"),
                          QStringLiteral("org.freedesktop.NetworkManager.openvpn")},
                     }},
                };

                MockNmConnection conWg;
                conWg.initialSettings = {
                    {QStringLiteral("connection"),
                     QVariantMap{
                         {QStringLiteral("id"), QStringLiteral("HomeWG")},
                         {QStringLiteral("uuid"), QStringLiteral("44444444-4444-4444-4444-444444444444")},
                         {QStringLiteral("type"), QStringLiteral("wireguard")},
                         {QStringLiteral("interface-name"), QStringLiteral("wg0")},
                     }},
                };

                MockUDisksObjectManager mockBluez;
                mockBluez.objects.insert(
                    QDBusObjectPath(QStringLiteral("/org/bluez/hci0/dev_AA_BB_CC_DD_EE_FF")),
                    TestUDisksInterfaceMap{
                        {QStringLiteral("org.bluez.Device1"),
                         QVariantMap{
                             {QStringLiteral("Address"), QStringLiteral("AA:BB:CC:DD:EE:FF")},
                             {QStringLiteral("Name"), QStringLiteral("MockHeadphones")},
                             {QStringLiteral("Alias"), QStringLiteral("MockHeadphones")},
                             {QStringLiteral("Paired"), true},
                             {QStringLiteral("Trusted"), true},
                             {QStringLiteral("Connected"), false},
                             {QStringLiteral("Blocked"), false},
                             {QStringLiteral("Adapter"),
                              QVariant::fromValue(QDBusObjectPath(QStringLiteral("/org/bluez/hci0")))},
                         }},
                        {QStringLiteral("org.bluez.Battery1"),
                         QVariantMap{
                             {QStringLiteral("Percentage"), static_cast<uchar>(85)},
                         }},
                    });

                MockRichSystemd mockSystemd;
                MockRichSystemdUnit mockSshdUnit;
                MockTimedate1 mockTimedate;

                accounts = &mockAccounts;
                nmSettings = &mockNmSettings;
                timedate = &mockTimedate;

                QStringList regObjects;
                QStringList regServices;
                auto cleanup = qScopeGuard([&]() {
                    if (bus.isConnected()) {
                        for (const QString &svc : regServices)
                            bus.unregisterService(svc);
                        for (const QString &path : regObjects)
                            bus.unregisterObject(path);
                    }
                    accounts = nullptr;
                    nmSettings = nullptr;
                    timedate = nullptr;
                    bus = QDBusConnection(QString());
                    QDBusConnection::disconnectFromBus(connName);
                });

                auto regObj = [&](const QString &path, QObject *obj,
                                  QDBusConnection::RegisterOptions opts) -> bool {
                    if (!bus.registerObject(path, obj, opts))
                        return false;
                    regObjects.append(path);
                    return true;
                };
                auto regSvc = [&](const QString &svc) -> bool {
                    if (!bus.registerService(svc))
                        return false;
                    regServices.append(svc);
                    return true;
                };

                const bool ok = bus.isConnected()
                    && regObj(QStringLiteral("/org/freedesktop/Accounts"), &mockAccounts,
                              QDBusConnection::ExportAllSlots)
                    && regObj(user1Path.path(), &user1, QDBusConnection::ExportAllProperties)
                    && regObj(user2Path.path(), &user2, QDBusConnection::ExportAllProperties)
                    && regObj(QStringLiteral("/org/freedesktop/NetworkManager"), &mockNmMgr,
                              QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllProperties)
                    && regObj(QStringLiteral("/org/freedesktop/NetworkManager/Settings"), &mockNmSettings,
                              QDBusConnection::ExportAllSlots)
                    && regObj(ethPath.path(), &conEth, QDBusConnection::ExportAllSlots)
                    && regObj(wifiPath.path(), &conWifi, QDBusConnection::ExportAllSlots)
                    && regObj(vpnPath.path(), &conVpn, QDBusConnection::ExportAllSlots)
                    && regObj(wgPath.path(), &conWg, QDBusConnection::ExportAllSlots)
                    && regObj(QStringLiteral("/"), &mockBluez, QDBusConnection::ExportAllSlots)
                    && regObj(QStringLiteral("/org/freedesktop/systemd1"), &mockSystemd,
                              QDBusConnection::ExportAllSlots)
                    && regObj(mockSystemd.unitPath.path(), &mockSshdUnit,
                              QDBusConnection::ExportAllProperties)
                    && regObj(QStringLiteral("/org/freedesktop/timedate1"), &mockTimedate,
                              QDBusConnection::ExportAllSlots)
                    && regSvc(accountsSvc)
                    && regSvc(nmSvc)
                    && regSvc(bluezSvc)
                    && regSvc(systemdSvc)
                    && regSvc(timedateSvc);

                {
                    QMutexLocker lock(&readyMutex);
                    ready = ok;
                    initialized = true;
                    readyCond.wakeAll();
                }

                if (ok)
                    exec();
            }
        };

        ScopedEnvVar envMockAccounts("LERP_ACCOUNTS_SERVICE", mockAccountsSvc.toUtf8());
        ScopedEnvVar envMockNm("LERP_NM_SERVICE", mockNmSvc.toUtf8());
        ScopedEnvVar envMockBluez("LERP_BLUEZ_SERVICE", mockBluezSvc.toUtf8());
        ScopedEnvVar envMockSystemd("LERP_SYSTEMD_SERVICE", mockSystemdSvc.toUtf8());
        ScopedEnvVar envMockTimedate("LERP_TIMEDATE_SERVICE", mockTimedateSvc.toUtf8());
        ScopedEnvVar envEmptyZone("LERP_ZONEINFO_DIR", QByteArray());

        RichMockServerThread server;
        server.connName =
            QStringLiteral("lerp-rich-async-p%1").arg(pidStr);
        server.nmSvc = mockNmSvc;
        server.bluezSvc = mockBluezSvc;
        server.accountsSvc = mockAccountsSvc;
        server.systemdSvc = mockSystemdSvc;
        server.timedateSvc = mockTimedateSvc;
        server.start();
        auto stopServer = qScopeGuard([&]() {
            QThreadPool::globalInstance()->waitForDone(5000);
            QCoreApplication::processEvents();
            server.quit();
            server.wait(3000);
        });

        {
            QMutexLocker lock(&server.readyMutex);
            while (!server.initialized)
                server.readyCond.wait(&server.readyMutex, 3000);
        }
        QVERIFY(server.ready);

        auto mutateServer = [&](auto fn) {
            QMetaObject::invokeMethod(server.accounts, std::move(fn), Qt::BlockingQueuedConnection);
        };

        // AccountsBridge::usersModel() stays in sync with usersInfo()["users"] and refreshUsers()
        {
            AccountsBridge accountsBridge;
            auto *usersModel = qobject_cast<KeyedListModel *>(accountsBridge.usersModel());
            QVERIFY(usersModel != nullptr);

            const QVariantMap syncInfo = accountsBridge.usersInfo();
            QCOMPARE(syncInfo.value(QStringLiteral("accountsServiceAvailable")).toBool(), true);
            const QVariantList syncUsers = syncInfo.value(QStringLiteral("users")).toList();
            QCOMPARE(syncUsers.size(), 2);
            QCOMPARE(usersModel->rowCount(), 2);
            QCOMPARE(usersModel->toVariantList(), syncUsers);
            QCOMPARE(usersModel->data(usersModel->index(0), KeyedListModel::KeyRole).toString(),
                     syncUsers.at(0).toMap().value(QStringLiteral("uid")).toString());

            mutateServer([&]() {
                server.accounts->cachedUsers = {
                    QDBusObjectPath(QStringLiteral("/org/freedesktop/Accounts/User1001")),
                };
            });

            QSignalSpy usersReadySpy(&accountsBridge, &AccountsBridge::usersReady);
            accountsBridge.refreshUsers();
            QTRY_COMPARE_WITH_TIMEOUT(usersReadySpy.count(), 1, 5000);
            const QVariantList updatedUsers =
                usersReadySpy.at(0).at(0).toMap().value(QStringLiteral("users")).toList();
            QCOMPARE(updatedUsers.size(), 1);
            QCOMPARE(usersModel->rowCount(), 1);
            QCOMPARE(usersModel->toVariantList(), updatedUsers);
            QCOMPARE(usersModel->get(0).value(QStringLiteral("user")).toString(),
                     QStringLiteral("alice"));
        }

        // NetworkBridge::servicesModel() & vpnModel() + wifiAdvanced / wifiDetails / vpnDetails
        // BluetoothBridge::btInfo() against the same mock BlueZ service.
        {
            NetworkBridge netBridge;
            BluetoothBridge btBridge;
            auto *servicesModel = qobject_cast<KeyedListModel *>(netBridge.servicesModel());
            auto *vpnModel = qobject_cast<KeyedListModel *>(netBridge.vpnModel());
            QVERIFY(servicesModel != nullptr);
            QVERIFY(vpnModel != nullptr);

            const QVariantList syncServices = netBridge.services();
            QCOMPARE(syncServices.size(), 2);
            QCOMPARE(servicesModel->rowCount(), 2);
            QCOMPARE(servicesModel->toVariantList(), syncServices);
            QCOMPARE(servicesModel->data(servicesModel->index(0), KeyedListModel::KeyRole).toString(),
                     syncServices.at(0).toMap().value(QStringLiteral("uuid")).toString());

            const QVariantList syncVpns = netBridge.vpnList();
            QCOMPARE(syncVpns.size(), 2);
            QCOMPARE(vpnModel->rowCount(), 2);
            QCOMPARE(vpnModel->toVariantList(), syncVpns);
            QCOMPARE(vpnModel->data(vpnModel->index(0), KeyedListModel::KeyRole).toString(),
                     syncVpns.at(0).toMap().value(QStringLiteral("uuid")).toString());

            mutateServer([&]() {
                server.nmSettings->connections = {
                    QDBusObjectPath(QStringLiteral("/org/freedesktop/NetworkManager/Settings/1")),
                    QDBusObjectPath(QStringLiteral("/org/freedesktop/NetworkManager/Settings/3")),
                };
            });

            QSignalSpy svcReadySpy(&netBridge, &NetworkBridge::servicesReady);
            QSignalSpy vpnReadySpy(&netBridge, &NetworkBridge::vpnListReady);
            QSignalSpy advReadySpy(&netBridge, &NetworkBridge::wifiAdvancedReady);
            QSignalSpy wdReadySpy(&netBridge, &NetworkBridge::wifiDetailsReady);
            QSignalSpy vdReadySpy(&netBridge, &NetworkBridge::vpnDetailsReady);
            QSignalSpy btReadySpy(&btBridge, &BluetoothBridge::btInfoReady);

            netBridge.refreshServices();
            netBridge.refreshVpnList();
            netBridge.refreshWifiAdvanced();
            netBridge.refreshWifiDetails(QStringLiteral("Wired"));
            netBridge.refreshVpnDetails(QStringLiteral("CorpVPN"));
            btBridge.refreshBtInfo(QStringLiteral("AA:BB:CC:DD:EE:FF"));

            QTRY_COMPARE_WITH_TIMEOUT(svcReadySpy.count(), 1, 5000);
            QTRY_COMPARE_WITH_TIMEOUT(vpnReadySpy.count(), 1, 5000);
            QTRY_COMPARE_WITH_TIMEOUT(advReadySpy.count(), 1, 5000);
            QTRY_COMPARE_WITH_TIMEOUT(wdReadySpy.count(), 1, 5000);
            QTRY_COMPARE_WITH_TIMEOUT(vdReadySpy.count(), 1, 5000);
            QTRY_COMPARE_WITH_TIMEOUT(btReadySpy.count(), 1, 5000);

            QCOMPARE(servicesModel->rowCount(), 1);
            QCOMPARE(servicesModel->toVariantList(), svcReadySpy.at(0).at(0).toList());
            QCOMPARE(servicesModel->get(0).value(QStringLiteral("name")).toString(),
                     QStringLiteral("Wired"));

            QCOMPARE(vpnModel->rowCount(), 1);
            QCOMPARE(vpnModel->toVariantList(), vpnReadySpy.at(0).at(0).toList());
            QCOMPARE(vpnModel->get(0).value(QStringLiteral("name")).toString(),
                     QStringLiteral("CorpVPN"));

            QCOMPARE(advReadySpy.at(0).at(0).toMap().value(QStringLiteral("available")).toBool(), true);
            QCOMPARE(wdReadySpy.at(0).at(1).toMap().value(QStringLiteral("available")).toBool(), true);
            const QVariantMap vpnDet = vdReadySpy.at(0).at(1).toMap();
            QCOMPARE(vpnDet.value(QStringLiteral("available")).toBool(), true);
            QCOMPARE(vpnDet.value(QStringLiteral("found")).toBool(), true);
            QCOMPARE(vpnDet.value(QStringLiteral("name")).toString(), QStringLiteral("CorpVPN"));
            const QVariantMap btDet = btReadySpy.at(0).at(1).toMap();
            QCOMPARE(btDet.value(QStringLiteral("available")).toBool(), true);
            QCOMPARE(btDet.value(QStringLiteral("found")).toBool(), true);
            QCOMPARE(btDet.value(QStringLiteral("name")).toString(), QStringLiteral("MockHeadphones"));
            QCOMPARE(btDet.value(QStringLiteral("battery")).toInt(), 85);
        }

        // SystemdBridge::refreshUnitStatus() & refreshTimezones() against mock systemd1 / timedate1
        {
            SystemdBridge sysBridge;
            QSignalSpy unitSpy(&sysBridge, &SystemdBridge::unitStatusReady);
            QSignalSpy tzSpy(&sysBridge, &SystemdBridge::timezonesReady);

            sysBridge.refreshUnitStatus(QStringLiteral("sshd.service"));
            sysBridge.refreshTimezones();

            QTRY_COMPARE_WITH_TIMEOUT(unitSpy.count(), 1, 5000);
            QTRY_COMPARE_WITH_TIMEOUT(tzSpy.count(), 1, 5000);

            QCOMPARE(unitSpy.at(0).at(0).toString(), QStringLiteral("sshd.service"));
            const QVariantMap unitMap = unitSpy.at(0).at(1).toMap();
            QCOMPARE(unitMap.value(QStringLiteral("exists")).toBool(), true);
            QCOMPARE(unitMap.value(QStringLiteral("installed")).toBool(), true);
            QCOMPARE(unitMap.value(QStringLiteral("enabled")).toBool(), true);
            QCOMPARE(unitMap.value(QStringLiteral("active")).toBool(), true);
            QCOMPARE(unitMap.value(QStringLiteral("activeState")).toString(),
                     QStringLiteral("active"));

            QStringList expectedZones;
            mutateServer([&]() { expectedZones = server.timedate->timezones; });
            QCOMPARE(tzSpy.at(0).at(0).toStringList(), expectedZones);
        }
    }

    // 10. SystemInfo/AudioBridge async refreshes + cancelPending()
    {
        SystemInfo info;
        AudioBridge audioInfo;
        const QThread *aboutThread = nullptr;
        const QThread *soundThread = nullptr;
        const QThread *a11yThread = nullptr;
        const QThread *xkbThread = nullptr;
        connect(&info, &SystemInfo::aboutInfoReady, this,
                [&](const QVariantMap &) { aboutThread = QThread::currentThread(); });
        connect(&audioInfo, &AudioBridge::soundInfoReady, this,
                [&](const QVariantMap &) { soundThread = QThread::currentThread(); });
        connect(&audioInfo, &AudioBridge::audioA11yStatusReady, this,
                [&](const QVariantMap &) { a11yThread = QThread::currentThread(); });
        connect(&info, &SystemInfo::xkbLayoutsReady, this,
                [&](const QVariantList &) { xkbThread = QThread::currentThread(); });

        QSignalSpy aboutSpy(&info, &SystemInfo::aboutInfoReady);
        QSignalSpy soundSpy(&audioInfo, &AudioBridge::soundInfoReady);
        QSignalSpy a11ySpy(&audioInfo, &AudioBridge::audioA11yStatusReady);
        QSignalSpy xkbSpy(&info, &SystemInfo::xkbLayoutsReady);

        info.refreshAboutInfo();
        audioInfo.refreshSoundInfo();
        audioInfo.refreshAudioA11yStatus();
        info.refreshXkbLayouts();

        QTRY_COMPARE_WITH_TIMEOUT(aboutSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(soundSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(a11ySpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(xkbSpy.count(), 1, 5000);

        QCOMPARE(aboutThread, guiThread);
        QCOMPARE(soundThread, guiThread);
        QCOMPARE(a11yThread, guiThread);
        QCOMPARE(xkbThread, guiThread);
        QVERIFY(aboutSpy.at(0).at(0).toMap().contains(QStringLiteral("osname")));
        QVERIFY(soundSpy.at(0).at(0).toMap().contains(QStringLiteral("pulseAvailable")));
        QVERIFY(a11ySpy.at(0).at(0).toMap().contains(QStringLiteral("audioAvailable")));
        QVERIFY(!xkbSpy.at(0).at(0).toList().isEmpty());

        info.cancelPending();
        audioInfo.cancelPending();

        SystemInfo cancelInfo;
        AudioBridge cancelAudio;
        QSignalSpy cancelAbout(&cancelInfo, &SystemInfo::aboutInfoReady);
        QSignalSpy cancelSound(&cancelAudio, &AudioBridge::soundInfoReady);
        QSignalSpy cancelA11y(&cancelAudio, &AudioBridge::audioA11yStatusReady);
        QSignalSpy cancelXkb(&cancelInfo, &SystemInfo::xkbLayoutsReady);
        cancelInfo.refreshAboutInfo();
        cancelAudio.refreshSoundInfo();
        cancelAudio.refreshAudioA11yStatus();
        cancelInfo.refreshXkbLayouts();
        cancelInfo.cancelPending();
        cancelAudio.cancelPending();
        QThreadPool::globalInstance()->waitForDone(3000);
        QCoreApplication::processEvents();
        QCOMPARE(cancelAbout.count(), 0);
        QCOMPARE(cancelSound.count(), 0);
        QCOMPARE(cancelA11y.count(), 0);
        QCOMPARE(cancelXkb.count(), 0);
    }

    // 11. A11yBridge async refreshes + cancelPending()
    {
        A11yBridge bridge;
        const QThread *hyprThread = nullptr;
        const QThread *speechThread = nullptr;
        const QThread *shortcutThread = nullptr;
        connect(&bridge, &A11yBridge::hyprStatusReady, this,
                [&](const QVariantMap &) { hyprThread = QThread::currentThread(); });
        connect(&bridge, &A11yBridge::speechStatusReady, this,
                [&](const QVariantMap &) { speechThread = QThread::currentThread(); });
        connect(&bridge, &A11yBridge::shortcutStatusReady, this,
                [&](const QVariantMap &) { shortcutThread = QThread::currentThread(); });

        QSignalSpy hyprSpy(&bridge, &A11yBridge::hyprStatusReady);
        QSignalSpy speechSpy(&bridge, &A11yBridge::speechStatusReady);
        QSignalSpy shortcutSpy(&bridge, &A11yBridge::shortcutStatusReady);

        bridge.refreshHyprStatus();
        bridge.refreshSpeechStatus();
        bridge.refreshShortcutStatus();

        QTRY_COMPARE_WITH_TIMEOUT(hyprSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(speechSpy.count(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(shortcutSpy.count(), 1, 5000);

        QCOMPARE(hyprThread, guiThread);
        QCOMPARE(speechThread, guiThread);
        QCOMPARE(shortcutThread, guiThread);
        QVERIFY(hyprSpy.at(0).at(0).toMap().contains(QStringLiteral("zoom")));
        QVERIFY(speechSpy.at(0).at(0).toMap().contains(QStringLiteral("voices")));
        QVERIFY(shortcutSpy.at(0).at(0).toMap().contains(QStringLiteral("items")));

        bridge.cancelPending();

        A11yBridge cancelBridge;
        QSignalSpy cancelHypr(&cancelBridge, &A11yBridge::hyprStatusReady);
        QSignalSpy cancelSpeech(&cancelBridge, &A11yBridge::speechStatusReady);
        QSignalSpy cancelShortcut(&cancelBridge, &A11yBridge::shortcutStatusReady);
        cancelBridge.refreshHyprStatus();
        cancelBridge.refreshSpeechStatus();
        cancelBridge.refreshShortcutStatus();
        cancelBridge.cancelPending();
        QThreadPool::globalInstance()->waitForDone(3000);
        QCoreApplication::processEvents();
        QCOMPARE(cancelHypr.count(), 0);
        QCOMPARE(cancelSpeech.count(), 0);
        QCOMPARE(cancelShortcut.count(), 0);
    }

    // 12. ShortcutsBridge async refreshList + cancelPending()
    {
        ShortcutsBridge bridge;
        const QThread *listThread = nullptr;
        connect(&bridge, &ShortcutsBridge::listReady, this,
                [&](const QVariantList &) { listThread = QThread::currentThread(); });
        QSignalSpy listSpy(&bridge, &ShortcutsBridge::listReady);

        bridge.refreshList();
        QTRY_COMPARE_WITH_TIMEOUT(listSpy.count(), 1, 5000);
        QCOMPARE(listThread, guiThread);
        const QVariantList shortcuts = listSpy.at(0).at(0).toList();
        QVERIFY(!shortcuts.isEmpty());
        QCOMPARE(shortcuts, bridge.list());

        bridge.cancelPending();

        ShortcutsBridge cancelBridge;
        QSignalSpy cancelList(&cancelBridge, &ShortcutsBridge::listReady);
        cancelBridge.refreshList();
        cancelBridge.cancelPending();
        QThreadPool::globalInstance()->waitForDone(3000);
        QCoreApplication::processEvents();
        QCOMPARE(cancelList.count(), 0);
    }
}

QTEST_MAIN(TestSystem)
#include "tst_system_async.moc"
