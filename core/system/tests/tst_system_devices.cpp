#include "tst_system_common.h"

class TestSystem : public QObject
{
    Q_OBJECT

private slots:
    void networkBridgeWifiMockDBus();
    void imeBridgeAndProcessTerminate();
    void udisks2BridgeHelpersAndMockDBus();
    void printersBridgeHelpersAndPaperSize();
    void printersBridgeSaneScanners();
    void a11yBridgeHelpersStateAndHyprSocket();
    void a11yBridgeSsipSpeech();
    void a11yShaderDefaultAssetsDirOrder();
    void evdevLayoutsKbdBacklightAndIpv4();
    void recorderBridgeHelpersAndEncoderProbe();
    void nativeOpenPathAndA11yLuaBinds();
};

void TestSystem::networkBridgeWifiMockDBus()
{
    QCOMPARE(NetworkBridge::apSecurityLabel(0u, 0u, 0u), QStringLiteral("Open"));
    QCOMPARE(NetworkBridge::apSecurityLabel(0x1u, 0u, 0u), QStringLiteral("WEP"));
    QCOMPARE(NetworkBridge::apSecurityLabel(0x1u, 0x100u, 0u), QStringLiteral("WPA Personal"));
    QCOMPARE(NetworkBridge::apSecurityLabel(0x1u, 0u, 0x100u), QStringLiteral("WPA2 Personal"));
    QCOMPARE(NetworkBridge::apSecurityLabel(0x1u, 0u, 0x400u), QStringLiteral("WPA3 Personal"));
    QCOMPARE(NetworkBridge::apSecurityLabel(0x1u, 0u, 0x200u), QStringLiteral("WPA Enterprise"));
    QCOMPARE(NetworkBridge::apSecurityLabel(0u, 0u, 0x800u), QStringLiteral("OWE"));

    QVERIFY(NetworkBridge::isValidWifiSsid(QStringLiteral("TestNet")));
    QVERIFY(NetworkBridge::isValidWifiSsid(QString(32, QLatin1Char('a'))));
    QVERIFY(!NetworkBridge::isValidWifiSsid(QString()));
    QVERIFY(!NetworkBridge::isValidWifiSsid(QString(33, QLatin1Char('a'))));
    QVERIFY(!NetworkBridge::isValidWifiSsid(QStringLiteral("\u4E2D").repeated(11)));
    QVERIFY(!NetworkBridge::isValidWifiSsid(QStringLiteral("bad\nssid")));
    QVERIFY(!NetworkBridge::isValidWifiSsid(QStringLiteral("bad\x01ssid")));

    QVERIFY(NetworkBridge::isValidWifiPassphrase(QStringLiteral("12345678")));
    QVERIFY(NetworkBridge::isValidWifiPassphrase(QString(63, QLatin1Char('x'))));
    QVERIFY(NetworkBridge::isValidWifiPassphrase(QString(64, QLatin1Char('a'))));
    QVERIFY(NetworkBridge::isValidWifiPassphrase(QString(64, QLatin1Char('F'))));
    QVERIFY(!NetworkBridge::isValidWifiPassphrase(QString()));
    QVERIFY(!NetworkBridge::isValidWifiPassphrase(QStringLiteral("short")));
    QVERIFY(!NetworkBridge::isValidWifiPassphrase(QStringLiteral("1234567")));
    QVERIFY(!NetworkBridge::isValidWifiPassphrase(QString(64, QLatin1Char('g'))));
    QVERIFY(!NetworkBridge::isValidWifiPassphrase(QString(65, QLatin1Char('a'))));
    QVERIFY(!NetworkBridge::isValidWifiPassphrase(QStringLiteral("pass\nword12")));

    QVERIFY(NetworkBridge::isValidSaePassphrase(QStringLiteral("short")));
    QVERIFY(NetworkBridge::isValidSaePassphrase(QStringLiteral("p\u00E4ssw\u00F6rd-\u65E5\u672C\u8A9E")));
    QVERIFY(NetworkBridge::isValidSaePassphrase(QString(256, QLatin1Char('a'))));
    QVERIFY(!NetworkBridge::isValidSaePassphrase(QString()));
    QVERIFY(!NetworkBridge::isValidSaePassphrase(QString(257, QLatin1Char('a'))));
    QVERIFY(!NetworkBridge::isValidSaePassphrase(QStringLiteral("bad\npass")));

    if (!QDBusConnection::sessionBus().isConnected())
        QSKIP("session D-Bus is unavailable");

    qDBusRegisterMetaType<QMap<QString, QVariantMap>>();
    qRegisterMetaType<QMap<QString, QVariantMap>>("QMap<QString,QVariantMap>");
    qRegisterMetaType<QMap<QString, QMap<QString, QVariant>>>("QMap<QString,QMap<QString,QVariant>>");
    qDBusRegisterMetaType<QList<QDBusObjectPath>>();

    const QString nmSvc =
        QStringLiteral("org.lerp.test.p%1.nmwifi").arg(QCoreApplication::applicationPid());
    const QString devPath = QStringLiteral("/org/freedesktop/NetworkManager/Devices/2");
    const QString ap1Path = QStringLiteral("/org/freedesktop/NetworkManager/AccessPoint/1");
    const QString ap2Path = QStringLiteral("/org/freedesktop/NetworkManager/AccessPoint/2");
    const QString ap3Path = QStringLiteral("/org/freedesktop/NetworkManager/AccessPoint/3");
    const QString ap4Path = QStringLiteral("/org/freedesktop/NetworkManager/AccessPoint/4");
    const QString ap5Path = QStringLiteral("/org/freedesktop/NetworkManager/AccessPoint/5");
    const QString ap6Path = QStringLiteral("/org/freedesktop/NetworkManager/AccessPoint/6");
    const QString ap7Path = QStringLiteral("/org/freedesktop/NetworkManager/AccessPoint/7");
    const QString ap8Path = QStringLiteral("/org/freedesktop/NetworkManager/AccessPoint/8");
    const QString savedConPath = QStringLiteral("/org/freedesktop/NetworkManager/Settings/7");

    struct MockNmWifiServerThread : QThread
    {
        QString connName;
        QString nmSvc;
        QString devPath;
        QString ap1Path;
        QString ap2Path;
        QString ap3Path;
        QString ap4Path;
        QString ap5Path;
        QString ap6Path;
        QString ap7Path;
        QString ap8Path;
        QString savedConPath;

        QMutex readyMutex;
        QWaitCondition readyCond;
        bool initialized = false;
        bool ready = false;

        MockNmManager *mgr = nullptr;
        MockNmWifiDevice *dev = nullptr;

        void run() override
        {
            QDBusConnection bus =
                QDBusConnection::connectToBus(QDBusConnection::SessionBus, connName);

            MockNmManager mockMgr;
            mockMgr.devices = {QDBusObjectPath(devPath)};

            MockNmSettings mockSettings;
            mockSettings.connections = {QDBusObjectPath(savedConPath)};

            MockNmConnection mockSavedCon;
            mockSavedCon.initialSettings = {
                {QStringLiteral("connection"),
                 QVariantMap{
                     {QStringLiteral("id"), QStringLiteral("ActiveNet")},
                     {QStringLiteral("uuid"), QStringLiteral("aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee")},
                     {QStringLiteral("type"), QStringLiteral("802-11-wireless")},
                 }},
                {QStringLiteral("802-11-wireless"),
                 QVariantMap{
                     {QStringLiteral("ssid"), QByteArrayLiteral("ActiveNet")},
                 }},
            };

            MockNmWifiDevice mockDev;
            mockDev.activeAccessPoint = QDBusObjectPath(ap1Path);
            mockDev.accessPoints = {
                QDBusObjectPath(ap1Path),
                QDBusObjectPath(ap2Path),
                QDBusObjectPath(ap3Path),
                QDBusObjectPath(ap4Path),
                QDBusObjectPath(ap5Path),
                QDBusObjectPath(ap6Path),
                QDBusObjectPath(ap7Path),
                QDBusObjectPath(ap8Path),
            };
            new MockNmDeviceAdaptor(&mockDev);
            new MockNmWirelessAdaptor(&mockDev);

            MockNmAccessPoint ap1;
            ap1.apSsid = QByteArrayLiteral("ActiveNet");
            ap1.apStrength = 55;
            ap1.apFlags = 0x1u;
            ap1.apRsnFlags = 0x100u;
            ap1.apHwAddress = QStringLiteral("11:11:11:11:11:01");
            ap1.apFrequency = 5180;

            MockNmAccessPoint ap2;
            ap2.apSsid = QByteArrayLiteral("TestNet");
            ap2.apStrength = 40;
            ap2.apFlags = 0x1u;
            ap2.apRsnFlags = 0x100u;
            ap2.apHwAddress = QStringLiteral("22:22:22:22:22:01");
            ap2.apFrequency = 2412;

            MockNmAccessPoint ap3;
            ap3.apSsid = QByteArrayLiteral("TestNet");
            ap3.apStrength = 88;
            ap3.apFlags = 0x1u;
            ap3.apRsnFlags = 0x400u;
            ap3.apHwAddress = QStringLiteral("22:22:22:22:22:02");
            ap3.apFrequency = 5200;

            MockNmAccessPoint ap4;
            ap4.apSsid = QByteArrayLiteral("OpenCafe");
            ap4.apStrength = 70;
            ap4.apFlags = 0u;
            ap4.apWpaFlags = 0u;
            ap4.apRsnFlags = 0u;
            ap4.apHwAddress = QStringLiteral("33:33:33:33:33:01");
            ap4.apFrequency = 2437;

            MockNmAccessPoint ap5;
            ap5.apSsid = QByteArray();
            ap5.apStrength = 95;
            ap5.apHwAddress = QStringLiteral("44:44:44:44:44:01");

            MockNmAccessPoint ap6;
            ap6.apSsid = QByteArrayLiteral("PskOffice");
            ap6.apStrength = 65;
            ap6.apFlags = 0x1u;
            ap6.apRsnFlags = 0x100u;
            ap6.apHwAddress = QStringLiteral("55:55:55:55:55:01");
            ap6.apFrequency = 5220;

            MockNmAccessPoint ap7;
            ap7.apSsid = QByteArrayLiteral("OweGuest");
            ap7.apStrength = 60;
            ap7.apFlags = 0u;
            ap7.apWpaFlags = 0u;
            ap7.apRsnFlags = 0x800u;
            ap7.apHwAddress = QStringLiteral("66:66:66:66:66:01");
            ap7.apFrequency = 5240;

            MockNmAccessPoint ap8;
            ap8.apSsid = QByteArrayLiteral("Corp8021X");
            ap8.apStrength = 50;
            ap8.apFlags = 0x1u;
            ap8.apWpaFlags = 0u;
            ap8.apRsnFlags = 0x200u;
            ap8.apHwAddress = QStringLiteral("77:77:77:77:77:01");
            ap8.apFrequency = 5260;

            mgr = &mockMgr;
            dev = &mockDev;

            QStringList regObjects;
            bool svcReg = false;
            auto cleanup = qScopeGuard([&]() {
                if (bus.isConnected()) {
                    if (svcReg)
                        bus.unregisterService(nmSvc);
                    for (const QString &p : regObjects)
                        bus.unregisterObject(p);
                }
                mgr = nullptr;
                dev = nullptr;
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

            const bool ok = bus.isConnected()
                && regObj(QStringLiteral("/org/freedesktop/NetworkManager"), &mockMgr,
                          QDBusConnection::ExportAllSlots)
                && regObj(QStringLiteral("/org/freedesktop/NetworkManager/Settings"), &mockSettings,
                          QDBusConnection::ExportAllSlots)
                && regObj(savedConPath, &mockSavedCon, QDBusConnection::ExportAllSlots)
                && regObj(devPath, &mockDev, QDBusConnection::ExportAdaptors)
                && regObj(ap1Path, &ap1, QDBusConnection::ExportAllProperties)
                && regObj(ap2Path, &ap2, QDBusConnection::ExportAllProperties)
                && regObj(ap3Path, &ap3, QDBusConnection::ExportAllProperties)
                && regObj(ap4Path, &ap4, QDBusConnection::ExportAllProperties)
                && regObj(ap5Path, &ap5, QDBusConnection::ExportAllProperties)
                && regObj(ap6Path, &ap6, QDBusConnection::ExportAllProperties)
                && regObj(ap7Path, &ap7, QDBusConnection::ExportAllProperties)
                && regObj(ap8Path, &ap8, QDBusConnection::ExportAllProperties)
                && (svcReg = bus.registerService(nmSvc));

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

    MockNmWifiServerThread server;
    server.connName =
        QStringLiteral("lerp-mock-nmwifi-p%1").arg(QCoreApplication::applicationPid());
    server.nmSvc = nmSvc;
    server.devPath = devPath;
    server.ap1Path = ap1Path;
    server.ap2Path = ap2Path;
    server.ap3Path = ap3Path;
    server.ap4Path = ap4Path;
    server.ap5Path = ap5Path;
    server.ap6Path = ap6Path;
    server.ap7Path = ap7Path;
    server.ap8Path = ap8Path;
    server.savedConPath = savedConPath;
    server.start();
    auto stopServer = qScopeGuard([&]() {
        server.quit();
        server.wait(3000);
    });

    {
        QMutexLocker lock(&server.readyMutex);
        while (!server.initialized)
            server.readyCond.wait(&server.readyMutex, 3000);
    }
    QVERIFY(server.ready);

    auto readOnServer = [&](auto fn) {
        QMetaObject::invokeMethod(server.mgr, std::move(fn), Qt::BlockingQueuedConnection);
    };

    ScopedEnvVar envNetBus("LERP_NETWORK_BUS", "session");
    ScopedEnvVar envNmSvc("LERP_NM_SERVICE", nmSvc.toUtf8());

    NetworkBridge bridge;
    const QVector<lerp::core::WifiAccessPointInfo> aps = bridge.wifiAccessPointsTyped();
    QCOMPARE(aps.size(), 6);

    const lerp::core::WifiAccessPointInfo &first = aps.at(0);
    QCOMPARE(first.ssid, QStringLiteral("ActiveNet"));
    QCOMPARE(first.active, true);
    QCOMPARE(first.known, true);
    QCOMPARE(first.signal, 55);

    const lerp::core::WifiAccessPointInfo &second = aps.at(1);
    QCOMPARE(second.ssid, QStringLiteral("TestNet"));
    QCOMPARE(second.active, false);
    QCOMPARE(second.known, false);
    QCOMPARE(second.signal, 88);
    QCOMPARE(second.bssid, QStringLiteral("22:22:22:22:22:02"));
    QCOMPARE(second.apPath, ap3Path);
    QCOMPARE(second.security, QStringLiteral("WPA3 Personal"));
    QCOMPARE(second.secure, true);
    QCOMPARE(second.owe, false);
    QCOMPARE(second.frequency, 5200);

    const lerp::core::WifiAccessPointInfo &third = aps.at(2);
    QCOMPARE(third.ssid, QStringLiteral("OpenCafe"));
    QCOMPARE(third.signal, 70);
    QCOMPARE(third.security, QStringLiteral("Open"));
    QCOMPARE(third.secure, false);
    QCOMPARE(third.owe, false);

    const lerp::core::WifiAccessPointInfo &fourth = aps.at(3);
    QCOMPARE(fourth.ssid, QStringLiteral("PskOffice"));
    QCOMPARE(fourth.security, QStringLiteral("WPA2 Personal"));
    QCOMPARE(fourth.secure, true);
    QCOMPARE(fourth.owe, false);

    const lerp::core::WifiAccessPointInfo &fifth = aps.at(4);
    QCOMPARE(fifth.ssid, QStringLiteral("OweGuest"));
    QCOMPARE(fifth.security, QStringLiteral("OWE"));
    QCOMPARE(fifth.secure, false);
    QCOMPARE(fifth.owe, true);

    const lerp::core::WifiAccessPointInfo &sixth = aps.at(5);
    QCOMPARE(sixth.ssid, QStringLiteral("Corp8021X"));
    QCOMPARE(sixth.security, QStringLiteral("WPA Enterprise"));
    QCOMPARE(sixth.secure, true);
    QCOMPARE(sixth.owe, false);

    QSignalSpy opSpy(&bridge, &NetworkBridge::operationFinished);

    bridge.connectWifi(QString(), QStringLiteral("supersecret123"));
    QCOMPARE(opSpy.count(), 1);
    QCOMPARE(opSpy.at(0).at(1).toBool(), false);
    opSpy.clear();

    bridge.connectWifi(QStringLiteral("PskOffice"), QStringLiteral("short"));
    QCOMPARE(opSpy.count(), 1);
    QCOMPARE(opSpy.at(0).at(1).toBool(), false);
    opSpy.clear();

    bridge.connectWifi(QStringLiteral("Corp8021X"), QStringLiteral("supersecret123"));
    QCOMPARE(opSpy.count(), 1);
    QCOMPARE(opSpy.at(0).at(1).toBool(), false);
    QVERIFY(opSpy.at(0).at(2).toString().contains(QStringLiteral("Enterprise (802.1X)")));
    opSpy.clear();

    bridge.requestWifiScan();
    QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("requestWifiScan"));
    QCOMPARE(opSpy.at(0).at(1).toBool(), true);
    QCOMPARE(opSpy.at(0).at(2).toString(), QString());
    int scanCalls = 0;
    bool scanPolkit = false;
    readOnServer([&]() {
        scanCalls = server.dev->scanCalls;
        scanPolkit = server.dev->lastScanPolkit;
    });
    QCOMPARE(scanCalls, 1);
    QCOMPARE(scanPolkit, true);

    opSpy.clear();
    readOnServer([&]() {
        server.dev->scanErrorName = QStringLiteral("org.freedesktop.NetworkManager.Device.NotAllowed");
        server.dev->scanErrorMessage =
            QStringLiteral("Scanning not allowed immediately following previous scan");
    });
    bridge.requestWifiScan();
    QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("requestWifiScan"));
    QCOMPARE(opSpy.at(0).at(1).toBool(), true);
    QCOMPARE(opSpy.at(0).at(2).toString(), QString());

    opSpy.clear();
    readOnServer([&]() {
        server.dev->scanErrorName = QStringLiteral("org.freedesktop.NetworkManager.Device.NotAllowed");
        server.dev->scanErrorMessage = QStringLiteral("Scanning not allowed while unavailable");
    });
    bridge.requestWifiScan();
    QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("requestWifiScan"));
    QCOMPARE(opSpy.at(0).at(1).toBool(), false);
    readOnServer([&]() {
        server.dev->scanErrorName.clear();
        server.dev->scanErrorMessage.clear();
    });

    opSpy.clear();
    const QString utf8SaePass = QStringLiteral("p\u00E4ss-\u65E5\u672C\u8A9E");
    bridge.connectWifi(QStringLiteral("TestNet"), utf8SaePass);
    QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("connectWifi"));
    QVERIFY2(opSpy.at(0).at(1).toBool(), qPrintable(opSpy.at(0).at(2).toString()));
    QCOMPARE(opSpy.at(0).at(2).toString(), QString());

    int addCalls = 0;
    bool addPolkit = false;
    QString addDev;
    QString addAp;
    QMap<QString, QVariantMap> addSettings;
    readOnServer([&]() {
        addCalls = server.mgr->addAndActivateCalls;
        addPolkit = server.mgr->lastAddAndActivatePolkit;
        addDev = server.mgr->lastDevicePath;
        addAp = server.mgr->lastSpecificObject;
        addSettings = server.mgr->lastAddedSettings;
    });
    QCOMPARE(addCalls, 1);
    QCOMPARE(addPolkit, true);
    QCOMPARE(addDev, devPath);
    QCOMPARE(addAp, ap3Path);

    const QVariantMap conSec = addSettings.value(QStringLiteral("connection"));
    QCOMPARE(conSec.value(QStringLiteral("id")).toString(), QStringLiteral("TestNet"));
    QCOMPARE(conSec.value(QStringLiteral("type")).toString(), QStringLiteral("802-11-wireless"));
    QCOMPARE(conSec.value(QStringLiteral("autoconnect")).toBool(), true);

    const QVariantMap wlSec = addSettings.value(QStringLiteral("802-11-wireless"));
    QCOMPARE(wlSec.value(QStringLiteral("ssid")).toByteArray(), QByteArrayLiteral("TestNet"));
    QCOMPARE(wlSec.value(QStringLiteral("mode")).toString(), QStringLiteral("infrastructure"));

    const QVariantMap secSec = addSettings.value(QStringLiteral("802-11-wireless-security"));
    QCOMPARE(secSec.value(QStringLiteral("key-mgmt")).toString(), QStringLiteral("sae"));
    QCOMPARE(secSec.value(QStringLiteral("psk")).toString(), utf8SaePass);

    opSpy.clear();
    bridge.connectWifi(QStringLiteral("OweGuest"));
    QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("connectWifi"));
    QCOMPARE(opSpy.at(0).at(1).toBool(), true);
    readOnServer([&]() {
        addAp = server.mgr->lastSpecificObject;
        addSettings = server.mgr->lastAddedSettings;
    });
    QCOMPARE(addAp, ap7Path);
    QCOMPARE(addSettings.value(QStringLiteral("802-11-wireless-security"))
                 .value(QStringLiteral("key-mgmt"))
                 .toString(),
             QStringLiteral("owe"));
    QVERIFY(!addSettings.value(QStringLiteral("connection")).contains(QStringLiteral("permissions")));

    // When NetworkManager requires auth for modify.system (openSUSE/Debian), scope to user:<name>.
    readOnServer([&]() {
        server.mgr->permissions.insert(
            QStringLiteral("org.freedesktop.NetworkManager.settings.modify.system"),
            QStringLiteral("auth"));
    });
    QCOMPARE(bridge.canModifySystemConnections(), false);
    opSpy.clear();
    bridge.connectWifi(QStringLiteral("OweGuest"));
    QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
    QCOMPARE(opSpy.at(0).at(1).toBool(), true);
    readOnServer([&]() { addSettings = server.mgr->lastAddedSettings; });
    const QStringList perms = addSettings.value(QStringLiteral("connection"))
                                  .value(QStringLiteral("permissions"))
                                  .toStringList();
    QCOMPARE(perms, QStringList{NetworkBridge::currentUserPermission()});
}

void TestSystem::imeBridgeAndProcessTerminate()
{
    QVERIFY(ImeBridge::isValidImName(QStringLiteral("keyboard-us")));
    QVERIFY(ImeBridge::isValidImName(QStringLiteral("mozc")));
    QVERIFY(ImeBridge::isValidImName(QStringLiteral("pinyin")));
    QVERIFY(!ImeBridge::isValidImName(QString()));
    QVERIFY(!ImeBridge::isValidImName(QStringLiteral("   ")));
    QVERIFY(!ImeBridge::isValidImName(QString(129, QLatin1Char('a'))));
    QVERIFY(!ImeBridge::isValidImName(QStringLiteral("mozc\n")));
    QVERIFY(!ImeBridge::isValidImName(QStringLiteral("mozc\x01")));

    ProcessInfo procInfo;
    QCOMPARE(procInfo.terminatePid(0, false), false);
    QCOMPARE(procInfo.terminatePid(-1, false), false);
    QCOMPARE(procInfo.terminatePid(1, false), false);
    QCOMPARE(procInfo.terminatePid(static_cast<qint64>(::getpid()), false), false);
    QCOMPARE(procInfo.terminatePid(static_cast<qint64>(::getpid()), true), false);

    {
        QProcess sleeperTerm;
        auto cleanupTerm = qScopeGuard([&]() {
            if (sleeperTerm.state() != QProcess::NotRunning) {
                sleeperTerm.kill();
                sleeperTerm.waitForFinished(1000);
            }
        });
        sleeperTerm.start(QStringLiteral("sleep"), {QStringLiteral("30")});
        QVERIFY(sleeperTerm.waitForStarted(2000));
        const qint64 pidTerm = sleeperTerm.processId();
        QVERIFY(pidTerm > 1);
        QVERIFY(procInfo.terminatePid(pidTerm, false));
        QVERIFY(sleeperTerm.waitForFinished(3000));
        QCOMPARE(sleeperTerm.exitStatus(), QProcess::CrashExit);
    }

    {
        QProcess sleeperKill;
        auto cleanupKill = qScopeGuard([&]() {
            if (sleeperKill.state() != QProcess::NotRunning) {
                sleeperKill.kill();
                sleeperKill.waitForFinished(1000);
            }
        });
        sleeperKill.start(QStringLiteral("sleep"), {QStringLiteral("30")});
        QVERIFY(sleeperKill.waitForStarted(2000));
        const qint64 pidKill = sleeperKill.processId();
        QVERIFY(pidKill > 1);
        QVERIFY(procInfo.terminatePid(pidKill, true));
        QVERIFY(sleeperKill.waitForFinished(3000));
        QCOMPARE(sleeperKill.exitStatus(), QProcess::CrashExit);
    }

    AudioBridge audioBridge;
    QCOMPARE(audioBridge.setDefaultAudioNode(QStringLiteral("bad sink"), false), false);
    QCOMPARE(audioBridge.setDefaultAudioNode(QStringLiteral("foo\"bar"), false), false);
    QCOMPARE(audioBridge.setDefaultAudioNode(QString(), false), false);
    QCOMPARE(audioBridge.setDefaultAudioNode(QStringLiteral("bad\nsink"), true), false);

    if (!QDBusConnection::sessionBus().isConnected())
        QSKIP("session D-Bus is unavailable");

    const QString imeSvc =
        QStringLiteral("org.lerp.test.p%1.fcitx5").arg(QCoreApplication::applicationPid());

    struct MockImeServerThread : QThread
    {
        QString connName;
        QString serviceName;

        QMutex readyMutex;
        QWaitCondition readyCond;
        bool initialized = false;
        bool ready = false;

        MockFcitxController *controller = nullptr;

        void run() override
        {
            QDBusConnection bus =
                QDBusConnection::connectToBus(QDBusConnection::SessionBus, connName);
            MockFcitxController mockCtrl;
            controller = &mockCtrl;

            bool objReg = false;
            bool svcReg = false;
            auto cleanup = qScopeGuard([&]() {
                if (bus.isConnected()) {
                    if (svcReg)
                        bus.unregisterService(serviceName);
                    if (objReg)
                        bus.unregisterObject(QStringLiteral("/controller"));
                }
                controller = nullptr;
                bus = QDBusConnection(QString());
                QDBusConnection::disconnectFromBus(connName);
            });

            const bool ok = bus.isConnected()
                && (objReg = bus.registerObject(QStringLiteral("/controller"), &mockCtrl,
                                                QDBusConnection::ExportAllSlots))
                && (svcReg = bus.registerService(serviceName));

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

    MockImeServerThread server;
    server.connName =
        QStringLiteral("lerp-mock-ime-p%1").arg(QCoreApplication::applicationPid());
    server.serviceName = imeSvc;
    server.start();
    auto stopServer = qScopeGuard([&]() {
        server.quit();
        server.wait(3000);
    });

    {
        QMutexLocker lock(&server.readyMutex);
        while (!server.initialized)
            server.readyCond.wait(&server.readyMutex, 3000);
    }
    QVERIFY(server.ready);

    auto readOnServer = [&](auto fn) {
        QMetaObject::invokeMethod(server.controller, std::move(fn), Qt::BlockingQueuedConnection);
    };

    ScopedEnvVar envIme("LERP_IME_SERVICE", imeSvc.toUtf8());

    ImeBridge ime;
    QSignalSpy availSpy(&ime, &ImeBridge::availableChanged);
    QSignalSpy imSpy(&ime, &ImeBridge::currentImChanged);

    ime.start();
    QTRY_COMPARE_WITH_TIMEOUT(ime.available(), true, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(ime.currentIm(), QStringLiteral("keyboard-us"), 2000);
    QVERIFY(availSpy.count() >= 1);
    QVERIFY(imSpy.count() >= 1);

    ime.toggle();
    QTRY_COMPARE_WITH_TIMEOUT(ime.currentIm(), QStringLiteral("mozc"), 2000);
    int toggleCalls = 0;
    readOnServer([&]() { toggleCalls = server.controller->toggleCalls; });
    QCOMPARE(toggleCalls, 1);

    ime.setCurrentIm(QStringLiteral("pinyin"));
    QTRY_COMPARE_WITH_TIMEOUT(ime.currentIm(), QStringLiteral("pinyin"), 2000);
    int setCalls = 0;
    QString lastSetIm;
    readOnServer([&]() {
        setCalls = server.controller->setCalls;
        lastSetIm = server.controller->lastSetIm;
    });
    QCOMPARE(setCalls, 1);
    QCOMPARE(lastSetIm, QStringLiteral("pinyin"));

    ime.setCurrentIm(QStringLiteral("bad\nim"));
    QTest::qWait(50);
    readOnServer([&]() { setCalls = server.controller->setCalls; });
    QCOMPARE(setCalls, 1);
}

void TestSystem::udisks2BridgeHelpersAndMockDBus()
{
    QVERIFY(UDisks2Bridge::isValidUDisksObjectPath(
        QStringLiteral("/org/freedesktop/UDisks2/block_devices/sda1")));
    QVERIFY(UDisks2Bridge::isValidUDisksObjectPath(
        QStringLiteral("/org/freedesktop/UDisks2/drives/foo")));
    QVERIFY(UDisks2Bridge::isValidUDisksObjectPath(
        QStringLiteral("/org/freedesktop/UDisks2/block_devices/sda1"),
        QStringLiteral("/org/freedesktop/UDisks2/block_devices/")));
    QVERIFY(UDisks2Bridge::isValidUDisksObjectPath(
        QStringLiteral("/org/freedesktop/UDisks2/drives/foo"),
        QStringLiteral("/org/freedesktop/UDisks2/drives/")));

    QVERIFY(!UDisks2Bridge::isValidUDisksObjectPath(QString()));
    QVERIFY(!UDisks2Bridge::isValidUDisksObjectPath(QStringLiteral("..")));
    QVERIFY(!UDisks2Bridge::isValidUDisksObjectPath(
        QStringLiteral("/org/freedesktop/UDisks2/block_devices/../sda1")));
    QVERIFY(!UDisks2Bridge::isValidUDisksObjectPath(
        QStringLiteral("/org/freedesktop/Other/block_devices/sda1")));
    QVERIFY(!UDisks2Bridge::isValidUDisksObjectPath(
        QStringLiteral("/org/freedesktop/UDisks2/block_devices/sda1\n")));
    QVERIFY(!UDisks2Bridge::isValidUDisksObjectPath(
        QStringLiteral("/org/freedesktop/UDisks2/block_devices/sda1/")));
    QVERIFY(!UDisks2Bridge::isValidUDisksObjectPath(
        QStringLiteral("/org/freedesktop/UDisks2/drives/foo"),
        QStringLiteral("/org/freedesktop/UDisks2/block_devices/")));
    QVERIFY(!UDisks2Bridge::isValidUDisksObjectPath(
        QStringLiteral("/org/freedesktop/UDisks2/block_devices/a/b"),
        QStringLiteral("/org/freedesktop/UDisks2/block_devices/")));

    QCOMPARE(UDisks2Bridge::unescapeMountField(
                 QStringLiteral("/run/media/user/My\\040USB\\011Drive\\1341")),
             QStringLiteral("/run/media/user/My USB\tDrive\\1"));
    QCOMPARE(UDisks2Bridge::unescapeMountField(QStringLiteral("/mnt/plain")),
             QStringLiteral("/mnt/plain"));

    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString mountsFixture = temp.filePath(QStringLiteral("mounts"));
    writeFile(mountsFixture,
              "# comment\n"
              "\n"
              "/dev/nvme0n1p2 / ext4 rw,relatime 0 0\n"
              "/dev/sdb1 /run/media/alice/My\\040USB ext4 rw,nosuid 0 0\n"
              "incomplete_line /only_two\n");
    const QVariantList mounts = UDisks2Bridge::parseMountsFile(mountsFixture);
    QCOMPARE(mounts.size(), 2);
    QCOMPARE(mounts.at(0).toMap().value(QStringLiteral("dev")).toString(),
             QStringLiteral("/dev/nvme0n1p2"));
    QCOMPARE(mounts.at(0).toMap().value(QStringLiteral("mount")).toString(), QStringLiteral("/"));
    QCOMPARE(mounts.at(0).toMap().value(QStringLiteral("fs")).toString(), QStringLiteral("ext4"));
    QCOMPARE(mounts.at(1).toMap().value(QStringLiteral("mount")).toString(),
             QStringLiteral("/run/media/alice/My USB"));
    QCOMPARE(mounts.at(1).toMap().value(QStringLiteral("options")).toString(),
             QStringLiteral("rw,nosuid"));

    {
        QTemporaryDir fakeHome;
        QVERIFY(fakeHome.isValid());
        QVERIFY(QDir().mkpath(fakeHome.filePath(QStringLiteral("Documents"))));
        QVERIFY(QDir().mkpath(fakeHome.filePath(QStringLiteral("Downloads"))));
        writeFile(fakeHome.filePath(QStringLiteral("Documents/readme.txt")), "hello");

        ScopedEnvVar envHome("HOME", fakeHome.path().toUtf8());
        ScopedEnvVar envCfg("XDG_CONFIG_HOME", fakeHome.filePath(QStringLiteral(".config")).toUtf8());
        ScopedEnvVar envData("XDG_DATA_HOME", fakeHome.filePath(QStringLiteral(".local/share")).toUtf8());

        UDisks2Bridge localBridge;
        const QVariantMap summary = localBridge.diskSummary();
        QCOMPARE(summary.value(QStringLiteral("mount")).toString(), QStringLiteral("/"));
        const qint64 total = summary.value(QStringLiteral("total")).toLongLong();
        const qint64 avail = summary.value(QStringLiteral("avail")).toLongLong();
        QVERIFY(total > 0);
        QVERIFY(avail >= 0);
        QVERIFY(avail <= total);

        QSignalSpy breakdownSpy(&localBridge, &UDisks2Bridge::breakdownReady);
        localBridge.refreshBreakdown();
        QTRY_COMPARE_WITH_TIMEOUT(breakdownSpy.count(), 1, 15000);
        const QVariantMap bd = breakdownSpy.at(0).at(0).toMap();
        const QVariantList cats = bd.value(QStringLiteral("categories")).toList();
        QCOMPARE(cats.size(), 7);
        QStringList catKeys;
        for (const QVariant &c : cats)
            catKeys.append(c.toMap().value(QStringLiteral("key")).toString());
        QCOMPARE(catKeys,
                 (QStringList{QStringLiteral("apps"), QStringLiteral("docs"),
                              QStringLiteral("downloads"), QStringLiteral("pictures"),
                              QStringLiteral("videos"), QStringLiteral("music"),
                              QStringLiteral("system")}));
    }

    if (!QDBusConnection::sessionBus().isConnected())
        QSKIP("session D-Bus is unavailable");

    qDBusRegisterMetaType<TestUDisksInterfaceMap>();
    qDBusRegisterMetaType<TestUDisksManagedObjectsMap>();
    qDBusRegisterMetaType<QList<QByteArray>>();

    const QString udisksSvc =
        QStringLiteral("org.lerp.test.p%1.udisks2").arg(QCoreApplication::applicationPid());
    const QString drivePath = QStringLiteral("/org/freedesktop/UDisks2/drives/usb_drive_1");
    const QString sdb1Path = QStringLiteral("/org/freedesktop/UDisks2/block_devices/sdb1");
    const QString sdb2Path = QStringLiteral("/org/freedesktop/UDisks2/block_devices/sdb2");
    const QString sdb3Path = QStringLiteral("/org/freedesktop/UDisks2/block_devices/sdb3");

    TestUDisksManagedObjectsMap managedObjects;
    managedObjects.insert(
        QDBusObjectPath(drivePath),
        TestUDisksInterfaceMap{
            {QStringLiteral("org.freedesktop.UDisks2.Drive"),
             QVariantMap{
                 {QStringLiteral("ConnectionBus"), QStringLiteral("usb")},
                 {QStringLiteral("Removable"), true},
                 {QStringLiteral("MediaRemovable"), true},
                 {QStringLiteral("Ejectable"), true},
                 {QStringLiteral("CanPowerOff"), true},
                 {QStringLiteral("Model"), QStringLiteral("Ultra USB")},
                 {QStringLiteral("Vendor"), QStringLiteral("SanDisk")},
             }},
        });
    managedObjects.insert(
        QDBusObjectPath(sdb1Path),
        TestUDisksInterfaceMap{
            {QStringLiteral("org.freedesktop.UDisks2.Block"),
             QVariantMap{
                 {QStringLiteral("Device"), QByteArray("/dev/sdb1\0", 10)},
                 {QStringLiteral("PreferredDevice"), QByteArray("/dev/sdb1\0", 10)},
                 {QStringLiteral("Drive"), QVariant::fromValue(QDBusObjectPath(drivePath))},
                 {QStringLiteral("IdType"), QStringLiteral("ext4")},
                 {QStringLiteral("IdUsage"), QStringLiteral("filesystem")},
                 {QStringLiteral("IdLabel"), QStringLiteral("MyUSB")},
                 {QStringLiteral("IdUUID"), QStringLiteral("1111-2222")},
                 {QStringLiteral("Size"), static_cast<quint64>(16000000000ULL)},
                 {QStringLiteral("ReadOnly"), false},
                 {QStringLiteral("HintSystem"), false},
                 {QStringLiteral("HintIgnore"), false},
             }},
            {QStringLiteral("org.freedesktop.UDisks2.Filesystem"),
             QVariantMap{
                 {QStringLiteral("MountPoints"),
                  QVariant::fromValue(QList<QByteArray>{QByteArray("/run/media/test/MyUSB\0", 22)})},
             }},
        });
    managedObjects.insert(
        QDBusObjectPath(sdb2Path),
        TestUDisksInterfaceMap{
            {QStringLiteral("org.freedesktop.UDisks2.Block"),
             QVariantMap{
                 {QStringLiteral("Device"), QByteArray("/dev/sdb2\0", 10)},
                 {QStringLiteral("Drive"), QVariant::fromValue(QDBusObjectPath(drivePath))},
                 {QStringLiteral("IdType"), QStringLiteral("crypto_LUKS")},
                 {QStringLiteral("IdUsage"), QStringLiteral("crypto")},
                 {QStringLiteral("IdLabel"), QStringLiteral("SecretVault")},
                 {QStringLiteral("IdUUID"), QStringLiteral("3333-4444")},
                 {QStringLiteral("Size"), static_cast<quint64>(8000000000ULL)},
                 {QStringLiteral("HintIgnore"), false},
             }},
            {QStringLiteral("org.freedesktop.UDisks2.Encrypted"),
             QVariantMap{
                 {QStringLiteral("CleartextDevice"),
                  QVariant::fromValue(QDBusObjectPath(QStringLiteral("/")))},
             }},
        });
    managedObjects.insert(
        QDBusObjectPath(sdb3Path),
        TestUDisksInterfaceMap{
            {QStringLiteral("org.freedesktop.UDisks2.Block"),
             QVariantMap{
                 {QStringLiteral("Device"), QByteArray("/dev/sdb3\0", 10)},
                 {QStringLiteral("HintIgnore"), true},
             }},
            {QStringLiteral("org.freedesktop.UDisks2.Filesystem"), QVariantMap{}},
        });

    struct MockUDisksServerThread : QThread
    {
        QString connName;
        QString serviceName;
        QString drivePath;
        QString sdb1Path;
        QString sdb2Path;
        TestUDisksManagedObjectsMap managedObjects;

        QMutex readyMutex;
        QWaitCondition readyCond;
        bool initialized = false;
        bool ready = false;

        MockUDisksObjectManager *objMgr = nullptr;
        MockUDisksFilesystem *fs = nullptr;
        MockUDisksEncrypted *enc = nullptr;
        MockUDisksDrive *drive = nullptr;

        void run() override
        {
            QDBusConnection bus =
                QDBusConnection::connectToBus(QDBusConnection::SessionBus, connName);
            MockUDisksObjectManager mockMgr;
            mockMgr.objects = managedObjects;
            MockUDisksFilesystem mockFs;
            MockUDisksEncrypted mockEnc;
            MockUDisksDrive mockDrive;

            objMgr = &mockMgr;
            fs = &mockFs;
            enc = &mockEnc;
            drive = &mockDrive;

            QStringList regObjects;
            bool svcReg = false;
            auto cleanup = qScopeGuard([&]() {
                if (bus.isConnected()) {
                    if (svcReg)
                        bus.unregisterService(serviceName);
                    for (const QString &p : regObjects)
                        bus.unregisterObject(p);
                }
                objMgr = nullptr;
                fs = nullptr;
                enc = nullptr;
                drive = nullptr;
                bus = QDBusConnection(QString());
                QDBusConnection::disconnectFromBus(connName);
            });

            auto regObj = [&](const QString &path, QObject *obj) -> bool {
                if (!bus.registerObject(path, obj, QDBusConnection::ExportAllSlots))
                    return false;
                regObjects.append(path);
                return true;
            };

            const bool ok = bus.isConnected()
                && regObj(QStringLiteral("/org/freedesktop/UDisks2"), &mockMgr)
                && regObj(sdb1Path, &mockFs)
                && regObj(sdb2Path, &mockEnc)
                && regObj(drivePath, &mockDrive)
                && (svcReg = bus.registerService(serviceName));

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

    MockUDisksServerThread server;
    server.connName =
        QStringLiteral("lerp-mock-udisks-p%1").arg(QCoreApplication::applicationPid());
    server.serviceName = udisksSvc;
    server.drivePath = drivePath;
    server.sdb1Path = sdb1Path;
    server.sdb2Path = sdb2Path;
    server.managedObjects = managedObjects;
    server.start();
    auto stopServer = qScopeGuard([&]() {
        server.quit();
        server.wait(3000);
    });

    {
        QMutexLocker lock(&server.readyMutex);
        while (!server.initialized)
            server.readyCond.wait(&server.readyMutex, 3000);
    }
    QVERIFY(server.ready);

    auto readOnServer = [&](auto fn) {
        QMetaObject::invokeMethod(server.objMgr, std::move(fn), Qt::BlockingQueuedConnection);
    };

    ScopedEnvVar envBus("LERP_UDISKS_BUS", "session");
    ScopedEnvVar envSvc("LERP_UDISKS_SERVICE", udisksSvc.toUtf8());

    UDisks2Bridge bridge;
    QVERIFY(bridge.available());

    const QVariantList vols = bridge.volumes();
    QCOMPARE(vols.size(), 2);

    const QVariantMap vol1 = vols.at(0).toMap();
    QCOMPARE(vol1.value(QStringLiteral("objectPath")).toString(), sdb1Path);
    QCOMPARE(vol1.value(QStringLiteral("devPath")).toString(), QStringLiteral("/dev/sdb1"));
    QCOMPARE(vol1.value(QStringLiteral("label")).toString(), QStringLiteral("MyUSB"));
    QCOMPARE(vol1.value(QStringLiteral("mountPoint")).toString(),
             QStringLiteral("/run/media/test/MyUSB"));
    QCOMPARE(vol1.value(QStringLiteral("mounted")).toBool(), true);
    QCOMPARE(vol1.value(QStringLiteral("removable")).toBool(), true);
    QCOMPARE(vol1.value(QStringLiteral("usb")).toBool(), true);
    QCOMPARE(vol1.value(QStringLiteral("ejectable")).toBool(), true);
    QCOMPARE(vol1.value(QStringLiteral("canPowerOff")).toBool(), true);
    QCOMPARE(vol1.value(QStringLiteral("encrypted")).toBool(), false);
    QCOMPARE(vol1.value(QStringLiteral("model")).toString(), QStringLiteral("Ultra USB"));
    QCOMPARE(vol1.value(QStringLiteral("vendor")).toString(), QStringLiteral("SanDisk"));

    const QVariantMap vol2 = vols.at(1).toMap();
    QCOMPARE(vol2.value(QStringLiteral("objectPath")).toString(), sdb2Path);
    QCOMPARE(vol2.value(QStringLiteral("devPath")).toString(), QStringLiteral("/dev/sdb2"));
    QCOMPARE(vol2.value(QStringLiteral("label")).toString(), QStringLiteral("SecretVault"));
    QCOMPARE(vol2.value(QStringLiteral("fsType")).toString(), QStringLiteral("crypto_LUKS"));
    QCOMPARE(vol2.value(QStringLiteral("encrypted")).toBool(), true);
    QCOMPARE(vol2.value(QStringLiteral("locked")).toBool(), true);
    QCOMPARE(vol2.value(QStringLiteral("removable")).toBool(), true);

    QSignalSpy opSpy(&bridge, &UDisks2Bridge::operationFinished);
    QSignalSpy mountedSpy(&bridge, &UDisks2Bridge::mounted);
    QSignalSpy unlockedSpy(&bridge, &UDisks2Bridge::unlocked);

    bridge.mount(QStringLiteral("/bad/path"));
    QCOMPARE(opSpy.count(), 1);
    QCOMPARE(opSpy.at(0).at(2).toBool(), false);
    opSpy.clear();

    bridge.mount(sdb1Path, QVariantMap{
        {QStringLiteral("readOnly"), true},
        {QStringLiteral("options"), QStringLiteral("suid,dev,exec")},
        {QStringLiteral("fstype"), QStringLiteral("ext4")},
    });
    QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("mount"));
    QCOMPARE(opSpy.at(0).at(1).toString(), sdb1Path);
    QCOMPARE(opSpy.at(0).at(2).toBool(), true);
    QCOMPARE(opSpy.at(0).at(3).toString(), QString());
    QCOMPARE(mountedSpy.count(), 1);
    QCOMPARE(mountedSpy.at(0).at(1).toString(), QStringLiteral("/run/media/test/MyUSB"));
    int mountCalls = 0;
    bool mountPolkit = false;
    QVariantMap mountOpts;
    readOnServer([&]() {
        mountCalls = server.fs->mountCalls;
        mountPolkit = server.fs->lastMountPolkit;
        mountOpts = server.fs->lastMountOptions;
    });
    QCOMPARE(mountCalls, 1);
    QCOMPARE(mountPolkit, true);
    QCOMPARE(mountOpts.size(), 1);
    QCOMPARE(mountOpts.value(QStringLiteral("options")).toString(), QStringLiteral("ro"));
    QVERIFY(!mountOpts.contains(QStringLiteral("fstype")));

    opSpy.clear();
    bridge.unmount(sdb1Path, true);
    QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("unmount"));
    QCOMPARE(opSpy.at(0).at(1).toString(), sdb1Path);
    QCOMPARE(opSpy.at(0).at(2).toBool(), true);
    QCOMPARE(opSpy.at(0).at(3).toString(), QString());
    int unmountCalls = 0;
    bool unmountPolkit = false;
    QVariantMap unmountOpts;
    readOnServer([&]() {
        unmountCalls = server.fs->unmountCalls;
        unmountPolkit = server.fs->lastUnmountPolkit;
        unmountOpts = server.fs->lastUnmountOptions;
    });
    QCOMPARE(unmountCalls, 1);
    QCOMPARE(unmountPolkit, true);
    QCOMPARE(unmountOpts.value(QStringLiteral("force")).toBool(), true);

    opSpy.clear();
    bridge.unlock(sdb2Path, QStringLiteral("luks-secret-pass"));
    QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("unlock"));
    QCOMPARE(opSpy.at(0).at(1).toString(), sdb2Path);
    QCOMPARE(opSpy.at(0).at(2).toBool(), true);
    QCOMPARE(opSpy.at(0).at(3).toString(), QString());
    QCOMPARE(unlockedSpy.count(), 1);
    QCOMPARE(unlockedSpy.at(0).at(1).toString(),
             QStringLiteral("/org/freedesktop/UDisks2/block_devices/dm_0"));
    int unlockCalls = 0;
    bool unlockPolkit = false;
    QString unlockPass;
    readOnServer([&]() {
        unlockCalls = server.enc->unlockCalls;
        unlockPolkit = server.enc->lastUnlockPolkit;
        unlockPass = server.enc->lastPassphrase;
    });
    QCOMPARE(unlockCalls, 1);
    QCOMPARE(unlockPolkit, true);
    QCOMPARE(unlockPass, QStringLiteral("luks-secret-pass"));

    opSpy.clear();
    bridge.lock(sdb2Path);
    QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("lock"));
    QCOMPARE(opSpy.at(0).at(1).toString(), sdb2Path);
    QCOMPARE(opSpy.at(0).at(2).toBool(), true);
    QCOMPARE(opSpy.at(0).at(3).toString(), QString());
    int lockCalls = 0;
    bool lockPolkit = false;
    readOnServer([&]() {
        lockCalls = server.enc->lockCalls;
        lockPolkit = server.enc->lastLockPolkit;
    });
    QCOMPARE(lockCalls, 1);
    QCOMPARE(lockPolkit, true);

    opSpy.clear();
    bridge.eject(drivePath);
    QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("eject"));
    QCOMPARE(opSpy.at(0).at(1).toString(), drivePath);
    QCOMPARE(opSpy.at(0).at(2).toBool(), true);
    QCOMPARE(opSpy.at(0).at(3).toString(), QString());
    int ejectCalls = 0;
    bool ejectPolkit = false;
    readOnServer([&]() {
        ejectCalls = server.drive->ejectCalls;
        ejectPolkit = server.drive->lastEjectPolkit;
    });
    QCOMPARE(ejectCalls, 1);
    QCOMPARE(ejectPolkit, true);
}

void TestSystem::printersBridgeHelpersAndPaperSize()
{
    // normalizePaperSize
    QCOMPARE(PrintersBridge::normalizePaperSize(QStringLiteral("A4")), QStringLiteral("A4"));
    QCOMPARE(PrintersBridge::normalizePaperSize(QStringLiteral("a4")), QStringLiteral("A4"));
    QCOMPARE(PrintersBridge::normalizePaperSize(QStringLiteral("iso_a4_210x297mm")),
             QStringLiteral("A4"));
    QCOMPARE(PrintersBridge::normalizePaperSize(QStringLiteral("na_letter_8.5x11in")),
             QStringLiteral("Letter"));
    QCOMPARE(PrintersBridge::normalizePaperSize(QStringLiteral("Legal")), QStringLiteral("Legal"));
    QCOMPARE(PrintersBridge::normalizePaperSize(QStringLiteral("na_legal_8.5x14in")),
             QStringLiteral("Legal"));
    QCOMPARE(PrintersBridge::normalizePaperSize(QStringLiteral("Tabloid")), QString());
    QCOMPARE(PrintersBridge::normalizePaperSize(QString()), QString());
    QCOMPARE(PrintersBridge::normalizePaperSize(QStringLiteral("a4\nbad")), QString());
    QCOMPARE(PrintersBridge::normalizePaperSize(QStringLiteral("a4\x01")), QString());

    // isValidQueueName
    QVERIFY(PrintersBridge::isValidQueueName(QStringLiteral("HP_LaserJet-4000")));
    QVERIFY(PrintersBridge::isValidQueueName(QStringLiteral("office.printer1")));
    QVERIFY(!PrintersBridge::isValidQueueName(QString()));
    QVERIFY(!PrintersBridge::isValidQueueName(QStringLiteral(".")));
    QVERIFY(!PrintersBridge::isValidQueueName(QStringLiteral("..")));
    QVERIFY(!PrintersBridge::isValidQueueName(QStringLiteral("bad/queue")));
    QVERIFY(!PrintersBridge::isValidQueueName(QStringLiteral("bad queue")));
    QVERIFY(!PrintersBridge::isValidQueueName(QStringLiteral("bad#queue")));
    QVERIFY(!PrintersBridge::isValidQueueName(QStringLiteral("bad\nqueue")));
    QVERIFY(!PrintersBridge::isValidQueueName(QStringLiteral("bad\x01queue")));
    QVERIFY(!PrintersBridge::isValidQueueName(QString(128, QLatin1Char('p'))));

    // setPaperSize + detectPaperSize round-trip with temp XDG_CONFIG_HOME
    QTemporaryDir cfgDir;
    QVERIFY(cfgDir.isValid());
    ScopedEnvVar envCfg("XDG_CONFIG_HOME", cfgDir.path().toUtf8());

    PrintersBridge bridge;
    QSignalSpy opSpy(&bridge, &PrintersBridge::operationFinished);
    QSignalSpy chSpy(&bridge, &PrintersBridge::printersChanged);

    bridge.setPaperSize(QStringLiteral("Letter"));
    QCOMPARE(opSpy.count(), 1);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("setPaperSize"));
    QCOMPARE(opSpy.at(0).at(1).toBool(), true);
    QCOMPARE(opSpy.at(0).at(2).toString(), QString());
    QCOMPARE(chSpy.count(), 1);
    QCOMPARE(bridge.detectPaperSize(), QStringLiteral("Letter"));

    opSpy.clear();
    bridge.setPaperSize(QStringLiteral("Legal"));
    QCOMPARE(opSpy.count(), 1);
    QCOMPARE(opSpy.at(0).at(1).toBool(), true);
    QCOMPARE(bridge.detectPaperSize(), QStringLiteral("Legal"));

    // Invalid size rejected and does not overwrite persisted preference
    opSpy.clear();
    bridge.setPaperSize(QStringLiteral("Tabloid"));
    QCOMPARE(opSpy.count(), 1);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("setPaperSize"));
    QCOMPARE(opSpy.at(0).at(1).toBool(), false);
    QVERIFY(!opSpy.at(0).at(2).toString().isEmpty());
    QCOMPARE(bridge.detectPaperSize(), QStringLiteral("Legal"));
}

void TestSystem::printersBridgeSaneScanners()
{
    // formatScannerName: vendor+model+type
    QCOMPARE(PrintersBridge::formatScannerName(QStringLiteral("Epson"),
                                               QStringLiteral("Perfection V600"),
                                               QStringLiteral("flatbed scanner"),
                                               QStringLiteral("epson2:libusb:001:002")),
             QStringLiteral("Epson Perfection V600 (flatbed scanner)"));

    // formatScannerName: empty vendor and "Noname" vendor
    QCOMPARE(PrintersBridge::formatScannerName(QString(),
                                               QStringLiteral("CanoScan LiDE 400"),
                                               QStringLiteral("flatbed scanner"),
                                               QStringLiteral("pixma:04A91912")),
             QStringLiteral("CanoScan LiDE 400 (flatbed scanner)"));
    QCOMPARE(PrintersBridge::formatScannerName(QStringLiteral("Noname"),
                                               QStringLiteral("Virtual Scanner"),
                                               QString(),
                                               QStringLiteral("test:0")),
             QStringLiteral("Virtual Scanner"));

    // formatScannerName: deduped vendor prefix (case-insensitive)
    QCOMPARE(PrintersBridge::formatScannerName(QStringLiteral("Brother"),
                                               QStringLiteral("Brother ADS-1700W"),
                                               QStringLiteral("sheetfed scanner"),
                                               QStringLiteral("airscan:e0:Brother")),
             QStringLiteral("Brother ADS-1700W (sheetfed scanner)"));
    QCOMPARE(PrintersBridge::formatScannerName(QStringLiteral("hp"),
                                               QStringLiteral("HP ScanJet Pro"),
                                               QStringLiteral("flatbed scanner"),
                                               QStringLiteral("hpaio:/usb/scanjet")),
             QStringLiteral("HP ScanJet Pro (flatbed scanner)"));

    // formatScannerName: empty everything falls back to device name
    QCOMPARE(PrintersBridge::formatScannerName(QString(),
                                               QString(),
                                               QString(),
                                               QStringLiteral("escl:http://127.0.0.1:8080")),
             QStringLiteral("escl:http://127.0.0.1:8080"));
    QCOMPARE(PrintersBridge::formatScannerName(QStringLiteral("   "),
                                               QStringLiteral(" "),
                                               QStringLiteral("\t"),
                                               QStringLiteral("  airscan:w0:demo  ")),
             QStringLiteral("airscan:w0:demo"));

    // Initial scanner properties on a fresh PrintersBridge
    PrintersBridge bridge;
    QVERIFY(bridge.scanners().isEmpty());
    QCOMPARE(bridge.scanning(), false);
}

void TestSystem::a11yBridgeHelpersStateAndHyprSocket()
{
    // parseEnvFile
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString envPath = tmp.filePath(QStringLiteral("sample.env"));
        QVERIFY(writeBytes(envPath, "alpha=one\r\nbeta=two=three\nempty=\ninvalidline\n"));
        const QHash<QString, QString> parsed = A11yBridge::parseEnvFile(envPath);
        QCOMPARE(parsed.value(QStringLiteral("alpha")), QStringLiteral("one"));
        QCOMPARE(parsed.value(QStringLiteral("beta")), QStringLiteral("two=three"));
        QVERIFY(parsed.contains(QStringLiteral("empty")));
        QCOMPARE(parsed.value(QStringLiteral("empty")), QString());
        QVERIFY(!parsed.contains(QStringLiteral("invalidline")));
        QVERIFY(A11yBridge::parseEnvFile(tmp.filePath(QStringLiteral("missing.env"))).isEmpty());
    }

    // parseHyprOptionJson (float, int, str, bool as bool and as 0/1 int)
    QCOMPARE(A11yBridge::parseHyprOptionJson(R"({"float": 2.5})", QStringLiteral("float")).toDouble(),
             2.5);
    QCOMPARE(A11yBridge::parseHyprOptionJson(R"({"int": 3})", QStringLiteral("int")).toInt(), 3);
    QCOMPARE(A11yBridge::parseHyprOptionJson(R"({"str": "/tmp/shader.glsl"})", QStringLiteral("str"))
                 .toString(),
             QStringLiteral("/tmp/shader.glsl"));
    QCOMPARE(A11yBridge::parseHyprOptionJson(R"({"bool": true})", QStringLiteral("bool")).toBool(),
             true);
    QCOMPARE(A11yBridge::parseHyprOptionJson(R"({"bool": false})", QStringLiteral("bool")).toBool(),
             false);
    QCOMPARE(A11yBridge::parseHyprOptionJson(R"({"int": 1})", QStringLiteral("bool")).toBool(),
             true);
    QCOMPARE(A11yBridge::parseHyprOptionJson(R"({"int": 0})", QStringLiteral("bool")).toBool(),
             false);
    QCOMPARE(A11yBridge::parseHyprOptionJson(R"({"float": 1.75})").toDouble(), 1.75);
    QVERIFY(!A11yBridge::parseHyprOptionJson(QByteArray("not-json"), QStringLiteral("float")).isValid());
    QVERIFY(!A11yBridge::parseHyprOptionJson(QByteArray()).isValid());

    // parseEspeakLangDir
    {
        QTemporaryDir langDir;
        QVERIFY(langDir.isValid());
        QVERIFY(writeBytes(langDir.filePath(QStringLiteral("en")),
                           "name English (Great Britain)\nlanguage en-gb 2\n"));
        QVERIFY(writeBytes(langDir.filePath(QStringLiteral("en-us")),
                           "name English (America)\nlanguage en-us 1\n"));
        QVERIFY(writeBytes(langDir.filePath(QStringLiteral("en-gb")),
                           "name English (UK)\nlanguage en-gb 3\n"));
        QVERIFY(writeBytes(langDir.filePath(QStringLiteral("en-029")),
                           "name English (Caribbean)\n"));
        QVERIFY(writeBytes(langDir.filePath(QStringLiteral("de")),
                           "name German\nlanguage de 1\n"));

        const QStringList voices = A11yBridge::parseEspeakLangDir(langDir.path());
        QCOMPARE(voices, QStringList({QStringLiteral("en-us"),
                                      QStringLiteral("en-gb"),
                                      QStringLiteral("en-029")}));
        QVERIFY(A11yBridge::parseEspeakLangDir(langDir.filePath(QStringLiteral("nonexistent")))
                    .isEmpty());
    }

    // shortcutStatus / setShortcutItems / setShortcutSpeak / saveSpeech round-trip
    QTemporaryDir stateDir;
    QVERIFY(stateDir.isValid());
    ScopedEnvVar envState("XDG_STATE_HOME", stateDir.path().toUtf8());

    A11yBridge bridge;
    {
        const QVariantMap initial = bridge.shortcutStatus();
        QVERIFY(initial.value(QStringLiteral("items")).toStringList().size() >= 10);
        QCOMPARE(initial.value(QStringLiteral("speak")).toBool(), false);

        QVERIFY(bridge.setShortcutItems({QStringLiteral("zoom"), QStringLiteral("invert")}));
        QVERIFY(bridge.setShortcutSpeak(true));
        const QVariantMap updated = bridge.shortcutStatus();
        QCOMPARE(updated.value(QStringLiteral("items")).toStringList(),
                 QStringList({QStringLiteral("zoom"), QStringLiteral("invert")}));
        QCOMPARE(updated.value(QStringLiteral("speak")).toBool(), true);

        // Empty items=[] must persist as "items=" and NOT revert to defaults!
        QVERIFY(bridge.setShortcutItems({}));
        const QString shortcutFile =
            stateDir.filePath(QStringLiteral("lerp/a11y-shortcuts.env"));
        const QString rawFile = readTextFile(shortcutFile);
        QVERIFY(rawFile.contains(QStringLiteral("items=\n")));
        const QVariantMap cleared = bridge.shortcutStatus();
        QVERIFY(cleared.value(QStringLiteral("items")).toStringList().isEmpty());
        QCOMPARE(cleared.value(QStringLiteral("speak")).toBool(), true);

        // Reject comma/newline in shortcut item
        QVERIFY(!bridge.setShortcutItems({QStringLiteral("zoom,bad")}));

        // saveSpeech round-trip
        QVERIFY(bridge.saveSpeech(QStringLiteral("speak_selection"), QStringLiteral("1")));
        QVERIFY(bridge.saveSpeech(QStringLiteral("rate"), QStringLiteral("220")));
        QVERIFY(bridge.saveSpeech(QStringLiteral("voice"), QStringLiteral("en-us")));
        QVERIFY(!bridge.saveSpeech(QStringLiteral("unknown_key"), QStringLiteral("1")));
        QVERIFY(!bridge.saveSpeech(QStringLiteral("voice"), QStringLiteral("bad\nval")));

        const QHash<QString, QString> speechEnv =
            A11yBridge::parseEnvFile(stateDir.filePath(QStringLiteral("lerp/a11y-speech.env")));
        QCOMPARE(speechEnv.value(QStringLiteral("speak_selection")), QStringLiteral("1"));
        QCOMPARE(speechEnv.value(QStringLiteral("rate")), QStringLiteral("220"));
        QCOMPARE(speechEnv.value(QStringLiteral("voice")), QStringLiteral("en-us"));

        const QVariantMap speech = bridge.speechStatus();
        QCOMPARE(speech.value(QStringLiteral("speakSelection")).toBool(), true);
        QCOMPARE(speech.value(QStringLiteral("rate")).toInt(), 220);
        QCOMPARE(speech.value(QStringLiteral("voice")).toString(), QStringLiteral("en-us"));
    }

    // Mock Unix socket (QLocalServer + LERP_HYPR_SOCKET)
    QTemporaryDir sockDir;
    QVERIFY(sockDir.isValid());
    const QString sockPath = sockDir.filePath(QStringLiteral("a11y-hypr.sock"));

    MockA11yHyprServer server;
    server.path = sockPath;
    server.replies.insert(QStringLiteral("j/getoption cursor:zoom_factor"),
                          QByteArrayLiteral(R"({"float": 2.25})"));
    server.replies.insert(QStringLiteral("j/getoption cursor:zoom_rigid"),
                          QByteArrayLiteral(R"({"int": 1})"));
    server.replies.insert(QStringLiteral("j/getoption decoration:screen_shader"),
                          QByteArrayLiteral(R"({"str": "/opt/lerp/a11y-invert-smart.glsl"})"));
    server.replies.insert(QStringLiteral("j/getoption general:border_size"),
                          QByteArrayLiteral(R"({"int": 2})"));
    server.start();
    auto stopServer = qScopeGuard([&]() {
        server.quit();
        server.wait(3000);
    });

    {
        QMutexLocker lock(&server.readyMutex);
        while (!server.initialized)
            server.readyCond.wait(&server.readyMutex, 3000);
    }
    QVERIFY(server.ready);

    ScopedEnvVar envSock("LERP_HYPR_SOCKET", sockPath.toUtf8());

    const QVariantMap hypr = bridge.hyprStatus();
    QCOMPARE(hypr.value(QStringLiteral("hypr")).toBool(), true);
    QCOMPARE(hypr.value(QStringLiteral("zoom")).toDouble(), 2.25);
    QCOMPARE(hypr.value(QStringLiteral("zoomRigid")).toBool(), true);
    QCOMPARE(hypr.value(QStringLiteral("shader")).toString(),
             QStringLiteral("/opt/lerp/a11y-invert-smart.glsl"));
    QCOMPARE(hypr.value(QStringLiteral("invert")).toBool(), true);
    QCOMPARE(hypr.value(QStringLiteral("invertMode")).toString(), QStringLiteral("smart"));
    QCOMPARE(hypr.value(QStringLiteral("borderSize")).toInt(), 2);
    QCOMPARE(hypr.value(QStringLiteral("showBorders")).toBool(), true);

    {
        QMutexLocker lock(&server.mutex);
        server.receivedCommands.clear();
    }

    QTemporaryDir assetsDir;
    QVERIFY(assetsDir.isValid());

    QVERIFY(bridge.setZoom(3.5));
    QVERIFY(!bridge.setZoom(std::numeric_limits<double>::quiet_NaN()));
    QVERIFY(bridge.setZoomRigid(true));
    QVERIFY(bridge.setShader(QStringLiteral("smart"), assetsDir.path()));
    QVERIFY(!bridge.setShader(QStringLiteral("invalid-mode")));
    QVERIFY(bridge.setBorders(true));

    QStringList cmds;
    {
        QMutexLocker lock(&server.mutex);
        cmds = server.receivedCommands;
    }

    QVERIFY(cmds.contains(QStringLiteral("eval hl.config({ cursor = { zoom_factor = 3.50 } })")));
    QVERIFY(cmds.contains(QStringLiteral("eval hl.config({ cursor = { zoom_rigid = true } })")));
    QVERIFY(std::any_of(cmds.cbegin(), cmds.cend(), [](const QString &c) {
        return c.startsWith(QStringLiteral("eval hl.config({ decoration = { screen_shader = \""))
            && c.contains(QStringLiteral("a11y-invert-smart.glsl"));
    }));
    QVERIFY(std::any_of(cmds.cbegin(), cmds.cend(), [](const QString &c) {
        return c.startsWith(QStringLiteral("eval hl.config({ general = { border_size = 2,"));
    }));

    const QHash<QString, QString> a11yEnv =
        A11yBridge::parseEnvFile(stateDir.filePath(QStringLiteral("lerp/a11y.env")));
    QCOMPARE(a11yEnv.value(QStringLiteral("zoom_rigid")), QStringLiteral("1"));
    QCOMPARE(a11yEnv.value(QStringLiteral("invert")), QStringLiteral("1"));
    QCOMPARE(a11yEnv.value(QStringLiteral("invert_mode")), QStringLiteral("smart"));
    QCOMPARE(a11yEnv.value(QStringLiteral("show_borders")), QStringLiteral("1"));
}

void TestSystem::a11yShaderDefaultAssetsDirOrder()
{
    const QString rel = QStringLiteral("assets");
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString override = root.filePath(QStringLiteral("override"));
    const QString desktop = root.filePath(QStringLiteral("desktop/share/lerp/") + rel);
    const QString runtime = root.filePath(QStringLiteral("runtime/share/lerp/") + rel);
    const QString userData = root.filePath(QStringLiteral("data"));
    const QString userAssets = userData + QStringLiteral("/lerp/") + rel;
    QVERIFY(QDir().mkpath(override));
    QVERIFY(QDir().mkpath(desktop));
    QVERIFY(QDir().mkpath(runtime));
    QVERIFY(QDir().mkpath(userAssets));

    QTemporaryDir stateDir;
    QVERIFY(stateDir.isValid());
    QTemporaryDir sockDir;
    QVERIFY(sockDir.isValid());

    MockA11yHyprServer server;
    server.path = sockDir.filePath(QStringLiteral("a11y-hypr.sock"));
    server.replies.insert(QStringLiteral("j/getoption cursor:zoom_factor"),
                          QByteArrayLiteral(R"({"float": 1.0})"));
    server.start();
    auto stopServer = qScopeGuard([&]() {
        server.quit();
        server.wait(3000);
    });
    {
        QMutexLocker lock(&server.readyMutex);
        while (!server.initialized)
            server.readyCond.wait(&server.readyMutex, 3000);
    }
    QVERIFY(server.ready);

    ScopedEnvVar envState("XDG_STATE_HOME", stateDir.path().toUtf8());
    ScopedEnvVar envData("XDG_DATA_HOME", userData.toUtf8());
    ScopedEnvVar envSock("LERP_HYPR_SOCKET", server.path.toUtf8());

    // Each case adds one higher-priority location; the last shader sent to Hyprland tells which won.
    auto shaderDir = [&](const QByteArray &assetsOverride, const QByteArray &desktopDir,
                         const QByteArray &runtimePrefix) {
        ScopedEnvVar envOverride("LERP_ASSETS_DIR", assetsOverride);
        ScopedEnvVar envDesktop("LERP_DESKTOP_DIR", desktopDir);
        ScopedEnvVar envRuntime("LERP_RUNTIME_PREFIX", runtimePrefix);
        {
            QMutexLocker lock(&server.mutex);
            server.receivedCommands.clear();
        }
        A11yBridge bridge;
        if (!bridge.setShader(QStringLiteral("smart")))
            return QString();
        QMutexLocker lock(&server.mutex);
        for (const QString &cmd : std::as_const(server.receivedCommands)) {
            const qsizetype end = cmd.indexOf(QStringLiteral("/a11y-invert-smart.glsl"));
            if (cmd.startsWith(QStringLiteral("eval hl.config({ decoration = { screen_shader = \"")) && end > 0)
                return cmd.mid(cmd.indexOf(QLatin1Char('"')) + 1, end - cmd.indexOf(QLatin1Char('"')) - 1);
        }
        return QString();
    };

    QCOMPARE(shaderDir({}, {}, {}), userAssets);
    QCOMPARE(shaderDir({}, {}, root.filePath(QStringLiteral("runtime")).toUtf8()), runtime);
    QCOMPARE(shaderDir({}, root.filePath(QStringLiteral("desktop")).toUtf8(),
                       root.filePath(QStringLiteral("runtime")).toUtf8()), desktop);
    QCOMPARE(shaderDir(override.toUtf8(), root.filePath(QStringLiteral("desktop")).toUtf8(),
                       root.filePath(QStringLiteral("runtime")).toUtf8()), override);
}

void TestSystem::a11yBridgeSsipSpeech()
{
    // mapWpmToSsipRate
    QCOMPARE(A11yBridge::mapWpmToSsipRate(80), -65);
    QCOMPARE(A11yBridge::mapWpmToSsipRate(175), 0);
    QCOMPARE(A11yBridge::mapWpmToSsipRate(320), 100);
    QCOMPARE(A11yBridge::mapWpmToSsipRate(0), -100);
    QCOMPARE(A11yBridge::mapWpmToSsipRate(-500), -100);
    QCOMPARE(A11yBridge::mapWpmToSsipRate(999), 100);

    // dotStuffSsipText
    QCOMPARE(A11yBridge::dotStuffSsipText(QStringLiteral(".")), QByteArrayLiteral(".."));
    QCOMPARE(A11yBridge::dotStuffSsipText(QStringLiteral("first\n.\n.lead\nmid.dot")),
             QByteArrayLiteral("first\r\n..\r\n..lead\r\nmid.dot"));
    QCOMPARE(A11yBridge::dotStuffSsipText(QStringLiteral("a\r\n.b\rc")),
             QByteArrayLiteral("a\r\n..b\r\nc"));
    QCOMPARE(A11yBridge::dotStuffSsipText(QString::fromLatin1("hi\0there\n.end", 13)),
             QByteArrayLiteral("hithere\r\n..end"));

    // Mock QLocalServer SSIP server (LERP_SPEECHD_SOCKET)
    QTemporaryDir sockDir;
    QVERIFY(sockDir.isValid());
    const QString sockPath = sockDir.filePath(QStringLiteral("speechd.sock"));

    MockSsipServer server;
    server.path = sockPath;
    server.start();
    auto stopServer = qScopeGuard([&]() {
        server.quit();
        server.wait(3000);
    });

    {
        QMutexLocker lock(&server.readyMutex);
        while (!server.initialized)
            server.readyCond.wait(&server.readyMutex, 3000);
    }
    QVERIFY(server.ready);

    QTemporaryDir stateDir;
    QVERIFY(stateDir.isValid());
    QTemporaryDir emptyBinDir;
    QVERIFY(emptyBinDir.isValid());

    ScopedEnvVar envState("XDG_STATE_HOME", stateDir.path().toUtf8());
    ScopedEnvVar envPath("PATH", emptyBinDir.path().toUtf8());
    ScopedEnvVar envSpdSock("LERP_SPEECHD_SOCKET", sockPath.toUtf8());

    A11yBridge bridge;
    QVERIFY(bridge.saveSpeech(QStringLiteral("rate"), QStringLiteral("220")));
    QVERIFY(bridge.saveSpeech(QStringLiteral("voice"), QStringLiteral("en-gb")));

    // speechStatus() queries SSIP directly with zero spd-say fork
    const QVariantMap status = bridge.speechStatus();
    QCOMPARE(status.value(QStringLiteral("hasSpd")).toBool(), true);
    QCOMPARE(status.value(QStringLiteral("engine")).toString(),
             QStringLiteral("speech-dispatcher"));
    const QStringList voices = status.value(QStringLiteral("voices")).toStringList();
    QVERIFY(voices.contains(QStringLiteral("en-us")));
    QVERIFY(voices.contains(QStringLiteral("en-gb")));
    QCOMPARE(voices, QStringList({QStringLiteral("en-us"), QStringLiteral("en-gb")}));

    {
        QMutexLocker lock(&server.mutex);
        QCOMPARE(server.receivedCommands,
                 QStringList({QStringLiteral("SET SELF CLIENT_NAME lerp:settings:a11y"),
                              QStringLiteral("LIST SYNTHESIS_VOICES"),
                              QStringLiteral("QUIT")}));
        server.receivedCommands.clear();
        server.receivedData.clear();
    }

    // speak("sample") sends exact SSIP commands and emits speakFinished(true, "") asynchronously
    QSignalSpy speakSpy(&bridge, &A11yBridge::speakFinished);
    bridge.speak(QStringLiteral("sample"));
    QTRY_COMPARE_WITH_TIMEOUT(speakSpy.count(), 1, 2000);
    QCOMPARE(speakSpy.at(0).at(0).toBool(), true);
    QCOMPARE(speakSpy.at(0).at(1).toString(), QString());

    QStringList speakCmds;
    QList<QByteArray> speakData;
    {
        QMutexLocker lock(&server.mutex);
        speakCmds = server.receivedCommands;
        speakData = server.receivedData;
    }

    QCOMPARE(speakCmds,
             QStringList({QStringLiteral("SET SELF CLIENT_NAME lerp:settings:a11y"),
                          QStringLiteral("SET SELF RATE %1").arg(A11yBridge::mapWpmToSsipRate(220)),
                          QStringLiteral("SET SELF SYNTHESIS_VOICE en-gb"),
                          QStringLiteral("SPEAK"),
                          QStringLiteral("QUIT")}));
    QCOMPARE(speakData.size(), 1);
    QCOMPARE(speakData.at(0), QByteArrayLiteral("Lerp Read and Speak voice preview."));
}

void TestSystem::evdevLayoutsKbdBacklightAndIpv4()
{
    // SystemInfo::parseEvdevLayouts (temp evdev.lst + missing file fallback)
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString lstPath = tmp.filePath(QStringLiteral("evdev.lst"));
        QVERIFY(writeBytes(lstPath,
                           "! model\n"
                           "  pc105           Generic 105-key PC\n"
                           "\n"
                           "! layout\n"
                           "  us              English (US)\n"
                           "  de              German\n"
                           "  jp              Japanese\n"
                           "\n"
                           "! variant\n"
                           "  dvorak          us: English (Dvorak)\n"));

        const QVariantList layouts = SystemInfo::parseEvdevLayouts(lstPath);
        QCOMPARE(layouts.size(), 3);
        QCOMPARE(layouts.at(0).toMap().value(QStringLiteral("code")).toString(),
                 QStringLiteral("us"));
        QCOMPARE(layouts.at(0).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("English (US)"));
        QCOMPARE(layouts.at(1).toMap().value(QStringLiteral("code")).toString(),
                 QStringLiteral("de"));
        QCOMPARE(layouts.at(1).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("German"));
        QCOMPARE(layouts.at(2).toMap().value(QStringLiteral("code")).toString(),
                 QStringLiteral("jp"));
        QCOMPARE(layouts.at(2).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Japanese"));

        const QVariantList fallback =
            SystemInfo::parseEvdevLayouts(tmp.filePath(QStringLiteral("missing.lst")));
        QCOMPARE(fallback.size(), 8);
        QCOMPARE(fallback.at(0).toMap().value(QStringLiteral("code")).toString(),
                 QStringLiteral("us"));
    }

    // Brightness::kbdBacklightStatus + setKbdBacklight with temp LERP_LEDS_ROOT
    {
        QTemporaryDir backlightDir;
        QTemporaryDir ledsDir;
        QVERIFY(backlightDir.isValid());
        QVERIFY(ledsDir.isValid());

        ScopedEnvVar envBacklight("LERP_BACKLIGHT_ROOT", backlightDir.path().toUtf8());
        ScopedEnvVar envLeds("LERP_LEDS_ROOT", ledsDir.path().toUtf8());
        ScopedEnvVar envLogind("LERP_LOGIND_BUS", "session");

        Brightness brightness;
        const QVariantMap emptyStatus = brightness.kbdBacklightStatus();
        QCOMPARE(emptyStatus.value(QStringLiteral("available")).toBool(), false);
        QCOMPARE(emptyStatus.value(QStringLiteral("device")).toString(), QString());
        QCOMPARE(emptyStatus.value(QStringLiteral("percent")).toInt(), 0);

        // Non-keyboard LED should be ignored; keyboard backlight should be selected.
        QVERIFY(makeDevice(ledsDir.path(), QStringLiteral("input0::capslock")));
        QVERIFY(writeAttribute(ledsDir.path(), QStringLiteral("input0::capslock"),
                               QStringLiteral("max_brightness"), "1\n"));
        QVERIFY(writeAttribute(ledsDir.path(), QStringLiteral("input0::capslock"),
                               QStringLiteral("brightness"), "1\n"));

        QVERIFY(makeDevice(ledsDir.path(), QStringLiteral("tpacpi::kbd_backlight")));
        QVERIFY(writeAttribute(ledsDir.path(), QStringLiteral("tpacpi::kbd_backlight"),
                               QStringLiteral("max_brightness"), "2\n"));
        QVERIFY(writeAttribute(ledsDir.path(), QStringLiteral("tpacpi::kbd_backlight"),
                               QStringLiteral("brightness"), "1\n"));

        const QVariantMap kbd = brightness.kbdBacklightStatus();
        QCOMPARE(kbd.value(QStringLiteral("available")).toBool(), true);
        QCOMPARE(kbd.value(QStringLiteral("device")).toString(),
                 QStringLiteral("tpacpi::kbd_backlight"));
        QCOMPARE(kbd.value(QStringLiteral("percent")).toInt(), 50);

        // setKbdBacklight falls back to sysfs write when logind is not on the test session bus.
        brightness.setKbdBacklight(100);
        QTRY_COMPARE_WITH_TIMEOUT(
            brightness.kbdBacklightStatus().value(QStringLiteral("percent")).toInt(), 100, 2000);
        QCOMPARE(readTextFile(ledsDir.filePath(QStringLiteral("tpacpi::kbd_backlight/brightness")))
                     .trimmed(),
                 QStringLiteral("2"));

        brightness.setKbdBacklight(0);
        QTRY_COMPARE_WITH_TIMEOUT(
            brightness.kbdBacklightStatus().value(QStringLiteral("percent")).toInt(), 0, 2000);
        QCOMPARE(readTextFile(ledsDir.filePath(QStringLiteral("tpacpi::kbd_backlight/brightness")))
                     .trimmed(),
                 QStringLiteral("0"));
    }

    // NetworkHelpers::ipv4Addresses() returns a valid QVariantMap
    {
        NetworkHelpers net;
        const QVariantMap addrs = net.ipv4Addresses();
        QVERIFY(!addrs.contains(QStringLiteral("lo")));
        for (auto it = addrs.cbegin(); it != addrs.cend(); ++it) {
            QVERIFY(!it.key().isEmpty());
            const QHostAddress ip(it.value().toString());
            QCOMPARE(ip.protocol(), QAbstractSocket::IPv4Protocol);
            QVERIFY(!ip.isNull());
            QVERIFY(!ip.isLoopback());
            QVERIFY(!ip.isLinkLocal());
        }
    }
}

void TestSystem::recorderBridgeHelpersAndEncoderProbe()
{
    auto makeVfsCap = [](uint32_t magicEtc, uint32_t permitted0, qsizetype totalSize) {
        QByteArray raw(totalSize, '\0');
        auto writeLe32 = [&](qsizetype offset, uint32_t v) {
            if (offset + 4 <= raw.size()) {
                raw[offset + 0] = static_cast<char>(v & 0xFFu);
                raw[offset + 1] = static_cast<char>((v >> 8) & 0xFFu);
                raw[offset + 2] = static_cast<char>((v >> 16) & 0xFFu);
                raw[offset + 3] = static_cast<char>((v >> 24) & 0xFFu);
            }
        };
        writeLe32(0, magicEtc);
        writeLe32(4, permitted0);
        return raw;
    };

    constexpr uint32_t kSysAdminBit = 1u << static_cast<unsigned int>(CAP_SYS_ADMIN);
    static_assert(CAP_SYS_ADMIN == 21, "CAP_SYS_ADMIN expected to be bit 21");

    // parseVfsCapHasSysAdmin: v2 / v3 with bit 21 set vs clear, v1 / truncated / empty
    QVERIFY(RecorderBridge::parseVfsCapHasSysAdmin(
        makeVfsCap(VFS_CAP_REVISION_2 | VFS_CAP_FLAGS_EFFECTIVE, kSysAdminBit, XATTR_CAPS_SZ_2)));
    QVERIFY(!RecorderBridge::parseVfsCapHasSysAdmin(
        makeVfsCap(VFS_CAP_REVISION_2 | VFS_CAP_FLAGS_EFFECTIVE, 1u << 20, XATTR_CAPS_SZ_2)));
    QVERIFY(!RecorderBridge::parseVfsCapHasSysAdmin(
        makeVfsCap(VFS_CAP_REVISION_2, 0u, XATTR_CAPS_SZ_2)));

    QVERIFY(RecorderBridge::parseVfsCapHasSysAdmin(
        makeVfsCap(VFS_CAP_REVISION_3 | VFS_CAP_FLAGS_EFFECTIVE, kSysAdminBit, XATTR_CAPS_SZ_3)));
    QVERIFY(!RecorderBridge::parseVfsCapHasSysAdmin(
        makeVfsCap(VFS_CAP_REVISION_3 | VFS_CAP_FLAGS_EFFECTIVE, ~kSysAdminBit, XATTR_CAPS_SZ_3)));
    QVERIFY(!RecorderBridge::parseVfsCapHasSysAdmin(
        makeVfsCap(VFS_CAP_REVISION_3 | VFS_CAP_FLAGS_EFFECTIVE, kSysAdminBit, XATTR_CAPS_SZ_2)));

    QVERIFY(!RecorderBridge::parseVfsCapHasSysAdmin(
        makeVfsCap(VFS_CAP_REVISION_1 | VFS_CAP_FLAGS_EFFECTIVE, kSysAdminBit, XATTR_CAPS_SZ_1)));
    QVERIFY(!RecorderBridge::parseVfsCapHasSysAdmin(
        makeVfsCap(VFS_CAP_REVISION_1 | VFS_CAP_FLAGS_EFFECTIVE, kSysAdminBit, XATTR_CAPS_SZ_2)));
    QVERIFY(!RecorderBridge::parseVfsCapHasSysAdmin(
        makeVfsCap(VFS_CAP_REVISION_2 | VFS_CAP_FLAGS_EFFECTIVE, kSysAdminBit,
                   XATTR_CAPS_SZ_2 - 1)));
    QVERIFY(!RecorderBridge::parseVfsCapHasSysAdmin(QByteArray()));

    // isValidTargetPath
    QVERIFY(RecorderBridge::isValidTargetPath(QStringLiteral("/tmp/out.mp4")));
    QVERIFY(RecorderBridge::isValidTargetPath(QStringLiteral("/home/user/Videos/clip.mkv")));
    QVERIFY(!RecorderBridge::isValidTargetPath(QStringLiteral("out.mp4")));
    QVERIFY(!RecorderBridge::isValidTargetPath(QStringLiteral("relative/out.mp4")));
    QVERIFY(!RecorderBridge::isValidTargetPath(QStringLiteral("/tmp/../etc/out.mp4")));
    QVERIFY(!RecorderBridge::isValidTargetPath(QStringLiteral("/tmp/sub/../out.mp4")));
    QVERIFY(!RecorderBridge::isValidTargetPath(QStringLiteral("/tmp/out\n.mp4")));
    QVERIFY(!RecorderBridge::isValidTargetPath(QStringLiteral("/tmp/out\x01.mp4")));
    QVERIFY(!RecorderBridge::isValidTargetPath(QString::fromLatin1("/tmp/a\0b.mp4", 12)));
    QVERIFY(!RecorderBridge::isValidTargetPath(QStringLiteral("/")));
    QVERIFY(!RecorderBridge::isValidTargetPath(QString()));

    // isRecorderComm
    QVERIFY(RecorderBridge::isRecorderComm(QStringLiteral("wf-recorder")));
    QVERIFY(RecorderBridge::isRecorderComm(QStringLiteral("gpu-screen-reco")));
    QVERIFY(RecorderBridge::isRecorderComm(QStringLiteral("gpu-screen-recorder")));
    QVERIFY(!RecorderBridge::isRecorderComm(QStringLiteral("bash")));
    QVERIFY(!RecorderBridge::isRecorderComm(QStringLiteral("ffmpeg")));
    QVERIFY(!RecorderBridge::isRecorderComm(QString()));

    // parseProcStatPpid
    QCOMPARE(RecorderBridge::parseProcStatPpid(
                 QByteArrayLiteral("1234 (gpu (screen) rec) S 1 1234 1234 0 -1 4194304")),
             static_cast<pid_t>(1));
    QCOMPARE(RecorderBridge::parseProcStatPpid(
                 QByteArrayLiteral("42 (wf-recorder) S 9876 42 42 0 -1")),
             static_cast<pid_t>(9876));
    QCOMPARE(RecorderBridge::parseProcStatPpid(QByteArrayLiteral("1234 (no-close S 1")),
             static_cast<pid_t>(-1));
    QCOMPARE(RecorderBridge::parseProcStatPpid(QByteArrayLiteral("1234 (rec) S abc")),
             static_cast<pid_t>(-1));
    QCOMPARE(RecorderBridge::parseProcStatPpid(QByteArray()), static_cast<pid_t>(-1));

    // probeBestEncoder(true) and initial running() state
    RecorderBridge bridge;
    QCOMPARE(bridge.running(), false);

    const QVariantMap swProbe = bridge.probeBestEncoder(true);
    const QString encoder = swProbe.value(QStringLiteral("encoder")).toString();
    const QString codecName = swProbe.value(QStringLiteral("codecName")).toString();
    const QString vaapiDevice = swProbe.value(QStringLiteral("vaapiDevice")).toString();

    const QStringList swEncoders = {
        QStringLiteral("sw"),
        QStringLiteral("openh264"),
        QStringLiteral("vp9"),
        QStringLiteral("mpeg4"),
    };
    const QStringList swCodecs = {
        QStringLiteral("libx264"),
        QStringLiteral("libopenh264"),
        QStringLiteral("libvpx-vp9"),
        QStringLiteral("mpeg4"),
    };
    QVERIFY2(swEncoders.contains(encoder), qPrintable(QStringLiteral("Unexpected encoder: ") + encoder));
    QVERIFY2(swCodecs.contains(codecName), qPrintable(QStringLiteral("Unexpected codecName: ") + codecName));
    QVERIFY(vaapiDevice.isEmpty());
    QCOMPARE(bridge.probeBestEncoder(true), swProbe);

    // parseFfmpegEncoders: extracts video encoders only and ignores legend / audio / subtitle lines.
    {
        const QString sample = QStringLiteral(
            "Encoders:\n"
            " V..... = Video\n"
            " A..... = Audio\n"
            " S..... = Subtitle\n"
            " ------\n"
            " V....D libx264              libx264 H.264 / AVC\n"
            " V....D libopenh264          OpenH264 H.264\n"
            " V....D h264_vaapi           H.264/AVC (VAAPI)\n"
            " V....D libvpx-vp9           libvpx VP9\n"
            " V.S..D mpeg4                MPEG-4 part 2\n"
            " A....D aac                  AAC\n"
            " S..... srt                  SubRip subtitle\n");
        const QSet<QString> parsed = RecorderBridge::parseFfmpegEncoders(sample);
        QVERIFY(parsed.contains(QStringLiteral("libx264")));
        QVERIFY(parsed.contains(QStringLiteral("libopenh264")));
        QVERIFY(parsed.contains(QStringLiteral("h264_vaapi")));
        QVERIFY(parsed.contains(QStringLiteral("libvpx-vp9")));
        QVERIFY(parsed.contains(QStringLiteral("mpeg4")));
        QVERIFY(!parsed.contains(QStringLiteral("=")));
        QVERIFY(!parsed.contains(QStringLiteral("aac")));
        QVERIFY(!parsed.contains(QStringLiteral("srt")));
    }

    // buildWfRecorderArgs: explicitly specifies -c and -x for every encoder so distro-patched
    // wf-recorder defaults (e.g. openSUSE's utvideo + gbrp) cannot break mp4 or VA-API recording.
    {
        const QStringList swArgs = RecorderBridge::buildWfRecorderArgs(
            QStringLiteral("/tmp/out.mp4"), QStringLiteral("sw"), QString(),
            QStringLiteral("eDP-1"), true, true, true);
        QVERIFY(swArgs.contains(QStringLiteral("-c")));
        QCOMPARE(swArgs.at(swArgs.indexOf(QStringLiteral("-c")) + 1), QStringLiteral("libx264"));
        QVERIFY(swArgs.contains(QStringLiteral("-x")));
        QCOMPARE(swArgs.at(swArgs.indexOf(QStringLiteral("-x")) + 1), QStringLiteral("yuv420p"));
        QVERIFY(swArgs.contains(QStringLiteral("-o")));
        QCOMPARE(swArgs.at(swArgs.indexOf(QStringLiteral("-o")) + 1), QStringLiteral("eDP-1"));
        QVERIFY(swArgs.contains(QStringLiteral("-r")));
        QVERIFY(swArgs.contains(QStringLiteral("--audio")));

        const QStringList vaapiArgs = RecorderBridge::buildWfRecorderArgs(
            QStringLiteral("/tmp/out.mp4"), QStringLiteral("vaapi"),
            QStringLiteral("/dev/dri/renderD128"), QString(), false, true, false);
        QCOMPARE(vaapiArgs.at(vaapiArgs.indexOf(QStringLiteral("-c")) + 1), QStringLiteral("h264_vaapi"));
        QCOMPARE(vaapiArgs.at(vaapiArgs.indexOf(QStringLiteral("-d")) + 1), QStringLiteral("/dev/dri/renderD128"));
        QVERIFY(vaapiArgs.contains(QStringLiteral("-x")));
        QCOMPARE(vaapiArgs.at(vaapiArgs.indexOf(QStringLiteral("-x")) + 1), QStringLiteral("vaapi"));
        QVERIFY(!vaapiArgs.contains(QStringLiteral("--audio")));

        const QStringList openh264Args = RecorderBridge::buildWfRecorderArgs(
            QStringLiteral("/tmp/out.mp4"), QStringLiteral("openh264"), QString(),
            QString(), false, false, false);
        QCOMPARE(openh264Args.at(openh264Args.indexOf(QStringLiteral("-c")) + 1), QStringLiteral("libopenh264"));
        QCOMPARE(openh264Args.at(openh264Args.indexOf(QStringLiteral("-x")) + 1), QStringLiteral("yuv420p"));
    }

    // probeBestEncoder(true) via mock host ffmpeg without libx264 (e.g. Fedora ffmpeg-free / stock openSUSE)
    {
        QTemporaryDir fakeBin;
        QVERIFY(fakeBin.isValid());
        const QString fakeFfmpeg = fakeBin.filePath(QStringLiteral("ffmpeg"));
        writeFile(fakeFfmpeg,
                  "#!/bin/sh\n"
                  "echo 'Encoders:'\n"
                  "echo ' V..... = Video'\n"
                  "echo ' ------'\n"
                  "echo ' V....D libopenh264          OpenH264 H.264'\n"
                  "echo ' V....D libvpx-vp9           libvpx VP9'\n");
        QVERIFY(QFile::setPermissions(
            fakeFfmpeg, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));

        const QByteArray oldPath = qgetenv("PATH");
        ScopedEnvVar envPath("PATH", fakeBin.path().toUtf8() + ":" + oldPath);
        RecorderBridge mockBridge;
        const QVariantMap res = mockBridge.probeBestEncoder(true);
        QCOMPARE(res.value(QStringLiteral("encoder")).toString(), QStringLiteral("openh264"));
        QCOMPARE(res.value(QStringLiteral("codecName")).toString(), QStringLiteral("libopenh264"));
        QVERIFY(res.value(QStringLiteral("vaapiDevice")).toString().isEmpty());
    }
}

void TestSystem::nativeOpenPathAndA11yLuaBinds()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());

    const QString termDesktop = temp.filePath(QStringLiteral("term.desktop"));
    writeFile(termDesktop,
              "[Desktop Entry]\n"
              "Type=Application\n"
              "Terminal=true\n"
              "Categories=System;FileManager;\n"
              "Exec=yazi\n");
    QCOMPARE(PortalDialogs::isNonTerminalDesktopEntry(termDesktop, false), false);

    const QString catTermDesktop = temp.filePath(QStringLiteral("catterm.desktop"));
    writeFile(catTermDesktop,
              "[Desktop Entry]\n"
              "Type=Application\n"
              "Categories=System;TerminalEmulator;FileManager;\n"
              "Exec=footclient\n");
    QCOMPARE(PortalDialogs::isNonTerminalDesktopEntry(catTermDesktop, false), false);

    const QString blacklistedExecDesktop = temp.filePath(QStringLiteral("kittyfm.desktop"));
    writeFile(blacklistedExecDesktop,
              "[Desktop Entry]\n"
              "Type=Application\n"
              "Terminal=false\n"
              "Categories=System;FileManager;\n"
              "Exec=env LANG=C /usr/bin/kitty --single-instance\n");
    QCOMPARE(PortalDialogs::isNonTerminalDesktopEntry(blacklistedExecDesktop, false), false);

    const QString viewerDesktop = temp.filePath(QStringLiteral("viewer.desktop"));
    writeFile(viewerDesktop,
              "[Desktop Entry]\n"
              "Type=Application\n"
              "Categories=System;Utility;\n"
              "Exec=nautilus --new-window %U\n");
    QCOMPARE(PortalDialogs::isNonTerminalDesktopEntry(viewerDesktop, false), true);
    QCOMPARE(PortalDialogs::isNonTerminalDesktopEntry(viewerDesktop, true), false);

    const QString fmDesktop = temp.filePath(QStringLiteral("fm.desktop"));
    writeFile(fmDesktop,
              "[Desktop Entry]\n"
              "Type=Application\n"
              "Terminal=false\n"
              "Categories=Qt;KDE;System;FileManager;\n"
              "Exec=dolphin %u\n");
    QCOMPARE(PortalDialogs::isNonTerminalDesktopEntry(fmDesktop, true), true);

    const QString fmLinkDesktop = temp.filePath(QStringLiteral("fm-link.desktop"));
    QVERIFY(QFile::link(fmDesktop, fmLinkDesktop));
    QCOMPARE(PortalDialogs::isNonTerminalDesktopEntry(fmLinkDesktop, true), true);

    QVERIFY(!PortalDialogs::isTrustedDesktopFile(QString()));
    QVERIFY(!PortalDialogs::isTrustedDesktopFile(temp.filePath(QStringLiteral("missing.desktop"))));
    QVERIFY(!PortalDialogs::isTrustedDesktopFile(fmDesktop));
    QFile fmFile(fmDesktop);
    QVERIFY(fmFile.setPermissions(fmFile.permissions() | QFileDevice::ExeOwner));
    QVERIFY(PortalDialogs::isTrustedDesktopFile(fmDesktop));

    PortalDialogs dialogs;
    QVERIFY(!dialogs.openFolder(QString()));
    QVERIFY(!dialogs.openFolder(fmDesktop));
    QVERIFY(!dialogs.openPath(QString()));
    QVERIFY(!dialogs.openPath(temp.filePath(QStringLiteral("does-not-exist"))));

    // Verify A11yBridge::setZoomBinds and ShortcutsBridge emit native Lua callbacks.
    const QString cfgHome = temp.filePath(QStringLiteral("cfg"));
    const QString stateHome = temp.filePath(QStringLiteral("state"));
    const QString sockPath = temp.filePath(QStringLiteral("hypr.sock"));
    QVERIFY(QDir().mkpath(cfgHome + QStringLiteral("/lerp")));
    QVERIFY(QDir().mkpath(stateHome + QStringLiteral("/lerp")));

    MockA11yHyprServer server;
    server.path = sockPath;
    server.replies.insert(QStringLiteral("j/getoption cursor:zoom_factor"),
                          QByteArrayLiteral(R"({"float": 1.0})"));
    server.start();
    auto stopServer = qScopeGuard([&]() {
        server.quit();
        server.wait(3000);
    });
    {
        QMutexLocker lock(&server.readyMutex);
        while (!server.initialized)
            server.readyCond.wait(&server.readyMutex, 3000);
    }
    QVERIFY(server.ready);

    ScopedEnvVar envCfg("XDG_CONFIG_HOME", cfgHome.toUtf8());
    ScopedEnvVar envState("XDG_STATE_HOME", stateHome.toUtf8());
    ScopedEnvVar envSock("LERP_HYPR_SOCKET", sockPath.toUtf8());

    A11yBridge a11y;
    QVERIFY(a11y.setZoomBinds(true, true, QStringLiteral("CTRL")));

    QStringList a11yCmds;
    {
        QMutexLocker lock(&server.mutex);
        a11yCmds = server.receivedCommands;
    }
    QVERIFY(std::any_of(a11yCmds.cbegin(), a11yCmds.cend(), [](const QString &c) {
        return c.contains(QStringLiteral("hl.bind(\"ALT + SUPER + 8\""))
            && c.contains(QStringLiteral("hl.get_config(\"cursor.zoom_factor\")"))
            && !c.contains(QStringLiteral("a11y-hypr.sh"));
    }));
    QVERIFY(std::any_of(a11yCmds.cbegin(), a11yCmds.cend(), [](const QString &c) {
        return c.contains(QStringLiteral("hl.bind(\"CTRL + mouse_up\""))
            && c.contains(QStringLiteral("hl.get_config(\"cursor.zoom_factor\")"))
            && !c.contains(QStringLiteral("a11y-hypr.sh"));
    }));

    ShortcutsBridge shortcuts;
    const QVariantList updated =
        shortcuts.setShortcut(QStringLiteral("a11y.zoom_toggle"), QStringLiteral("ALT + SUPER + 8"), true);
    QVERIFY(!updated.isEmpty());

    QFile luaOut(cfgHome + QStringLiteral("/lerp/shortcuts.lua"));
    QVERIFY(luaOut.open(QIODevice::ReadOnly));
    const QString luaText = QString::fromUtf8(luaOut.readAll());
    QVERIFY(luaText.contains(QStringLiteral("hl.get_config(\"cursor.zoom_factor\")")));
    QVERIFY(!luaText.contains(QStringLiteral("a11y-hypr.sh")));
}

QTEST_MAIN(TestSystem)
#include "tst_system_devices.moc"
