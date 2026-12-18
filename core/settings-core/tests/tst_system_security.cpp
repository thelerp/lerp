#include "tst_system_common.h"

class TestSystem : public QObject
{
    Q_OBJECT

private slots:
    void securityBridgeHelpersAndMockDBus();
    void firewalldPolkitPrecheckAvoidsInteractivePrompt();
    void sysHelperValidatorsAndPolkitAuth();
    void liveDbusSignalSubscriptions();
    void clipboardBridgeHelpersAndPersistence();
    void powerBridgeHelpersAndMockDBus();
};

void TestSystem::securityBridgeHelpersAndMockDBus()
{
    // parseSecureBootBytes
    QCOMPARE(SecurityBridge::parseSecureBootBytes(QByteArray("\0\0\0\0\x01", 5)),
             QStringLiteral("enabled"));
    QCOMPARE(SecurityBridge::parseSecureBootBytes(QByteArray("\x06\0\0\0\x01", 5)),
             QStringLiteral("enabled"));
    QCOMPARE(SecurityBridge::parseSecureBootBytes(QByteArray("\0\0\0\0\0", 5)),
             QStringLiteral("disabled"));
    QCOMPARE(SecurityBridge::parseSecureBootBytes(QByteArray()),
             QStringLiteral("unknown"));
    QCOMPARE(SecurityBridge::parseSecureBootBytes(QByteArray("\0\0\0\0", 4)),
             QStringLiteral("unknown"));
    QCOMPARE(SecurityBridge::parseSecureBootBytes(QByteArray("\0\0\0\0\x02", 5)),
             QStringLiteral("unknown"));
    QCOMPARE(SecurityBridge::parseSecureBootBytes(QByteArray("\0\0\0\0\xff", 5)),
             QStringLiteral("unknown"));

    // parseUfwConf
    {
        const QVariantMap parsed = FirewallBridge::parseUfwConf(QStringLiteral(
            "# /etc/ufw/ufw.conf\n"
            "# ENABLED=no\n"
            "ENABLED=yes\n"
            "LOGLEVEL=low\n"));
        QCOMPARE(parsed.value(QStringLiteral("enabled")).toBool(), true);
        QCOMPARE(parsed.value(QStringLiteral("logLevel")).toString(), QStringLiteral("low"));
        QCOMPARE(parsed.value(QStringLiteral("logging")).toBool(), true);
    }
    {
        const QVariantMap parsed = FirewallBridge::parseUfwConf(QStringLiteral(
            "ENABLED=\"no\" # disabled\n"
            "LOGLEVEL='off' # quiet\n"));
        QCOMPARE(parsed.value(QStringLiteral("enabled")).toBool(), false);
        QCOMPARE(parsed.value(QStringLiteral("logLevel")).toString(), QStringLiteral("off"));
        QCOMPARE(parsed.value(QStringLiteral("logging")).toBool(), false);
    }
    {
        const QVariantMap parsed = FirewallBridge::parseUfwConf(QStringLiteral(
            "ENABLED = \"YES\" # inline comment\n"
            "LOGLEVEL = 'medium' # inline comment\n"));
        QCOMPARE(parsed.value(QStringLiteral("enabled")).toBool(), true);
        QCOMPARE(parsed.value(QStringLiteral("logLevel")).toString(), QStringLiteral("medium"));
        QCOMPARE(parsed.value(QStringLiteral("logging")).toBool(), true);
    }

    // parseDefaultUfw
    QCOMPARE(FirewallBridge::parseDefaultUfw(QStringLiteral(
                 "# default policy\nDEFAULT_INPUT_POLICY=\"ACCEPT\"\n")),
             false);
    QCOMPARE(FirewallBridge::parseDefaultUfw(QStringLiteral(
                 "DEFAULT_INPUT_POLICY=\"DROP\"\n")),
             true);
    QCOMPARE(FirewallBridge::parseDefaultUfw(QStringLiteral(
                 "DEFAULT_INPUT_POLICY='REJECT' # strict\n")),
             true);
    QCOMPARE(FirewallBridge::parseDefaultUfw(QStringLiteral(
                 "# DEFAULT_INPUT_POLICY=\"ACCEPT\"\n")),
             true);

    // parseUfwBeforeRules
    QCOMPARE(FirewallBridge::parseUfwBeforeRules(QStringLiteral(
                 "# ok icmp codes for INPUT\n"
                 "-A ufw-before-input -p icmp --icmp-type echo-request -j DROP\n")),
             true);
    QCOMPARE(FirewallBridge::parseUfwBeforeRules(QStringLiteral(
                 "-A ufw-before-input -p icmp --icmp-type echo-request -j ACCEPT\n")),
             false);
    QCOMPARE(FirewallBridge::parseUfwBeforeRules(QStringLiteral(
                 "# -A ufw-before-input -p icmp --icmp-type echo-request -j DROP\n")),
             false);

    // scanPamForFprintd
    {
        QTemporaryDir pamDir;
        QTemporaryDir outsideDir;
        QVERIFY(pamDir.isValid());
        QVERIFY(outsideDir.isValid());

        // Commented-only file must not match.
        QVERIFY(writeBytes(pamDir.filePath(QStringLiteral("system-auth")),
                           "# auth sufficient pam_fprintd.so\n"
                           "auth required pam_unix.so # pam_fprintd.so\n"));
        QCOMPARE(SecurityBridge::scanPamForFprintd(pamDir.path()), false);

        // Symlink pointing outside pamDir must be rejected (AT_SYMLINK_NOFOLLOW / O_NOFOLLOW).
        const QString outsideFile = outsideDir.filePath(QStringLiteral("evil-pam"));
        QVERIFY(writeBytes(outsideFile, "auth sufficient pam_fprintd.so\n"));
        QVERIFY(QFile::link(outsideFile, pamDir.filePath(QStringLiteral("symlinked-auth"))));
        QCOMPARE(SecurityBridge::scanPamForFprintd(pamDir.path()), false);

        // Regular file with uncommented pam_fprintd.so must match.
        QVERIFY(writeBytes(pamDir.filePath(QStringLiteral("login")),
                           "auth sufficient pam_fprintd.so\n"));
        QCOMPARE(SecurityBridge::scanPamForFprintd(pamDir.path()), true);
    }

    // mapPortalCategory (all 7 categories + audio alias + unknowns)
    QCOMPARE(SecurityBridge::mapPortalCategory(QStringLiteral("location"), QStringLiteral("location")),
             QStringLiteral("location"));
    QCOMPARE(SecurityBridge::mapPortalCategory(QStringLiteral("devices"), QStringLiteral("camera")),
             QStringLiteral("camera"));
    QCOMPARE(SecurityBridge::mapPortalCategory(QStringLiteral("devices"), QStringLiteral("microphone")),
             QStringLiteral("microphone"));
    QCOMPARE(SecurityBridge::mapPortalCategory(QStringLiteral("devices"), QStringLiteral("audio")),
             QStringLiteral("microphone"));
    QCOMPARE(SecurityBridge::mapPortalCategory(QStringLiteral("screencast"), QStringLiteral("screencast")),
             QStringLiteral("screencast"));
    QCOMPARE(SecurityBridge::mapPortalCategory(QStringLiteral("documents"), QStringLiteral("doc1")),
             QStringLiteral("files"));
    QCOMPARE(SecurityBridge::mapPortalCategory(QStringLiteral("background"), QStringLiteral("background")),
             QStringLiteral("background"));
    QCOMPARE(SecurityBridge::mapPortalCategory(QStringLiteral("notifications"), QStringLiteral("notifications")),
             QStringLiteral("notifications"));
    QCOMPARE(SecurityBridge::mapPortalCategory(QStringLiteral("devices"), QStringLiteral("speakers")),
             QString());
    QCOMPARE(SecurityBridge::mapPortalCategory(QStringLiteral("unknown"), QStringLiteral("foo")),
             QString());

    // privacyInfo(), firewallStatus(), fingerprintInfo() with filesystem overrides
    QTemporaryDir efiDir;
    QTemporaryDir etcDir;
    QTemporaryDir pamDir;
    QVERIFY(efiDir.isValid());
    QVERIFY(etcDir.isValid());
    QVERIFY(pamDir.isValid());

    QVERIFY(writeBytes(
        efiDir.filePath(QStringLiteral("SecureBoot-8be4df61-93ca-11d2-aa0d-00e098032b8c")),
        QByteArray("\x06\0\0\0\x01", 5)));
    QVERIFY(QDir().mkpath(etcDir.filePath(QStringLiteral("ufw"))));
    QVERIFY(QDir().mkpath(etcDir.filePath(QStringLiteral("default"))));
    QVERIFY(writeBytes(etcDir.filePath(QStringLiteral("ufw/ufw.conf")),
                       "ENABLED=yes\nLOGLEVEL=medium\n"));
    QVERIFY(writeBytes(etcDir.filePath(QStringLiteral("default/ufw")),
                       "DEFAULT_INPUT_POLICY=\"DROP\"\n"));
    QVERIFY(writeBytes(etcDir.filePath(QStringLiteral("ufw/before.rules")),
                       "-A ufw-before-input -p icmp --icmp-type echo-request -j DROP\n"));
    QVERIFY(writeBytes(pamDir.filePath(QStringLiteral("sudo")),
                       "auth sufficient pam_fprintd.so\n"));

    const QString permSvc =
        QStringLiteral("org.lerp.test.permissionstore.p%1").arg(QCoreApplication::applicationPid());
    ScopedEnvVar envSecBus("LERP_SECURITY_BUS", "session");
    ScopedEnvVar envPermStoreSvc("LERP_PERMISSION_STORE_SERVICE", permSvc.toUtf8());
    ScopedEnvVar envEfi("LERP_EFIVARS_ROOT", efiDir.path().toUtf8());
    ScopedEnvVar envEtc("LERP_ETC_ROOT", etcDir.path().toUtf8());
    ScopedEnvVar envPam("LERP_PAM_DIR", pamDir.path().toUtf8());

    SecurityBridge bridge;
    FirewallBridge firewallBridge;
    {
        const QVariantMap fw = firewallBridge.firewallStatus();
        QCOMPARE(fw.value(QStringLiteral("backend")).toString(), QStringLiteral("ufw"));
        QCOMPARE(fw.value(QStringLiteral("active")).toBool(), true);
        QCOMPARE(fw.value(QStringLiteral("blockAll")).toBool(), true);
        QCOMPARE(fw.value(QStringLiteral("stealth")).toBool(), true);
        QCOMPARE(fw.value(QStringLiteral("logging")).toBool(), true);
        QCOMPARE(fw.value(QStringLiteral("loggingLevel")).toString(), QStringLiteral("medium"));

        const QVariantMap fp = bridge.fingerprintInfo();
        QCOMPARE(fp.value(QStringLiteral("pamEnabled")).toBool(), true);
    }

    // Mock session-bus D-Bus test for org.freedesktop.impl.portal.PermissionStore
    if (!QDBusConnection::sessionBus().isConnected())
        QSKIP("session D-Bus is unavailable");

    qDBusRegisterMetaType<TestPermissionMap>();

    struct MockPermissionStoreThread : QThread
    {
        QString connName;
        QString serviceName;
        QMap<QString, QMap<QString, TestPermissionMap>> initialStore;

        QMutex readyMutex;
        QWaitCondition readyCond;
        bool initialized = false;
        bool ready = false;

        MockPermissionStore *permStore = nullptr;

        void run() override
        {
            QDBusConnection bus =
                QDBusConnection::connectToBus(QDBusConnection::SessionBus, connName);
            MockPermissionStore mock;
            mock.store = initialStore;
            permStore = &mock;

            const QString objectPath =
                QStringLiteral("/org/freedesktop/impl/portal/PermissionStore");

            bool objReg = false;
            bool svcReg = false;
            auto cleanup = qScopeGuard([&]() {
                if (bus.isConnected()) {
                    if (svcReg)
                        bus.unregisterService(serviceName);
                    if (objReg)
                        bus.unregisterObject(objectPath);
                }
                permStore = nullptr;
                bus = QDBusConnection(QString());
                QDBusConnection::disconnectFromBus(connName);
            });

            const bool ok = bus.isConnected()
                && (objReg = bus.registerObject(objectPath, &mock,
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

    MockPermissionStoreThread server;
    server.connName =
        QStringLiteral("lerp-mock-permstore-p%1").arg(QCoreApplication::applicationPid());
    server.serviceName = permSvc;
    server.initialStore[QStringLiteral("devices")][QStringLiteral("camera")][QStringLiteral("org.mozilla.firefox")] =
        {QStringLiteral("yes")};
    server.initialStore[QStringLiteral("devices")][QStringLiteral("microphone")][QStringLiteral("com.obsproject.Studio")] =
        {QStringLiteral("yes")};
    server.initialStore[QStringLiteral("devices")][QStringLiteral("speakers")][QStringLiteral("ignored.App")] =
        {QStringLiteral("yes")};
    server.initialStore[QStringLiteral("location")][QStringLiteral("location")][QStringLiteral("org.gnome.Maps")] =
        {QStringLiteral("EXACT"), QStringLiteral("0")};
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
        QMetaObject::invokeMethod(server.permStore, std::move(fn), Qt::BlockingQueuedConnection);
    };

    const QVariantMap priv = bridge.privacyInfo();
    QCOMPARE(priv.value(QStringLiteral("portalAvailable")).toBool(), true);
    QCOMPARE(priv.value(QStringLiteral("sbState")).toString(), QStringLiteral("enabled"));
    QCOMPARE(priv.value(QStringLiteral("fwBackend")).toString(), QStringLiteral("ufw"));
    QCOMPARE(priv.value(QStringLiteral("fwActive")).toBool(), true);

    const QVariantList perms = priv.value(QStringLiteral("permissions")).toList();
    QCOMPARE(perms.size(), 3);

    auto findPerm = [&](const QString &appId) -> QVariantMap {
        for (const QVariant &v : perms) {
            const QVariantMap m = v.toMap();
            if (m.value(QStringLiteral("appId")).toString() == appId)
                return m;
        }
        return {};
    };

    const QVariantMap mapsPerm = findPerm(QStringLiteral("org.gnome.Maps"));
    QCOMPARE(mapsPerm.value(QStringLiteral("category")).toString(), QStringLiteral("location"));
    QCOMPARE(mapsPerm.value(QStringLiteral("table")).toString(), QStringLiteral("location"));
    QCOMPARE(mapsPerm.value(QStringLiteral("permId")).toString(), QStringLiteral("location"));
    QCOMPARE(mapsPerm.value(QStringLiteral("perms")).toString(), QStringLiteral("EXACT, 0"));

    const QVariantMap ffPerm = findPerm(QStringLiteral("org.mozilla.firefox"));
    QCOMPARE(ffPerm.value(QStringLiteral("category")).toString(), QStringLiteral("camera"));
    QCOMPARE(ffPerm.value(QStringLiteral("table")).toString(), QStringLiteral("devices"));
    QCOMPARE(ffPerm.value(QStringLiteral("permId")).toString(), QStringLiteral("camera"));
    QCOMPARE(ffPerm.value(QStringLiteral("perms")).toString(), QStringLiteral("yes"));

    const QVariantMap obsPerm = findPerm(QStringLiteral("com.obsproject.Studio"));
    QCOMPARE(obsPerm.value(QStringLiteral("category")).toString(), QStringLiteral("microphone"));
    QCOMPARE(obsPerm.value(QStringLiteral("table")).toString(), QStringLiteral("devices"));
    QCOMPARE(obsPerm.value(QStringLiteral("permId")).toString(), QStringLiteral("microphone"));
    QCOMPARE(obsPerm.value(QStringLiteral("perms")).toString(), QStringLiteral("yes"));

    QSignalSpy opSpy(&bridge, &SecurityBridge::operationFinished);
    QSignalSpy privSpy(&bridge, &SecurityBridge::privacyChanged);

    // Invalid params rejected synchronously.
    bridge.revokePortalPermission(QString(), QStringLiteral("camera"),
                                  QStringLiteral("org.mozilla.firefox"));
    QCOMPARE(opSpy.count(), 1);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("revokePortalPermission"));
    QCOMPARE(opSpy.at(0).at(1).toBool(), false);
    opSpy.clear();

    // Valid async DeletePermission call.
    bridge.revokePortalPermission(QStringLiteral("devices"), QStringLiteral("camera"),
                                  QStringLiteral("org.mozilla.firefox"));
    QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("revokePortalPermission"));
    QCOMPARE(opSpy.at(0).at(1).toBool(), true);
    QCOMPARE(opSpy.at(0).at(2).toString(), QString());
    QCOMPARE(privSpy.count(), 1);

    int deleteCalls = 0;
    QString delTable, delId, delApp;
    readOnServer([&]() {
        deleteCalls = server.permStore->deleteCalls;
        delTable = server.permStore->lastDeletedTable;
        delId = server.permStore->lastDeletedId;
        delApp = server.permStore->lastDeletedApp;
    });
    QCOMPARE(deleteCalls, 1);
    QCOMPARE(delTable, QStringLiteral("devices"));
    QCOMPARE(delId, QStringLiteral("camera"));
    QCOMPARE(delApp, QStringLiteral("org.mozilla.firefox"));

    // Verify revoked entry is gone on subsequent privacyInfo().
    const QVariantList afterPerms =
        bridge.privacyInfo().value(QStringLiteral("permissions")).toList();
    QCOMPARE(afterPerms.size(), 2);
}

void TestSystem::sysHelperValidatorsAndPolkitAuth()
{
    // 1. SysHelper::isValidBatteryName
    QVERIFY(SysHelper::isValidBatteryName(QStringLiteral("BAT0")));
    QVERIFY(SysHelper::isValidBatteryName(QStringLiteral("BATT")));
    QVERIFY(SysHelper::isValidBatteryName(QStringLiteral("BAT1")));
    QVERIFY(SysHelper::isValidBatteryName(QStringLiteral("macsmc-battery")));
    QVERIFY(SysHelper::isValidBatteryName(QStringLiteral("BAT_0.1")));
    QVERIFY(SysHelper::isValidBatteryName(QString(255, QLatin1Char('A'))));

    QVERIFY(!SysHelper::isValidBatteryName(QString()));
    QVERIFY(!SysHelper::isValidBatteryName(QStringLiteral(".")));
    QVERIFY(!SysHelper::isValidBatteryName(QStringLiteral("..")));
    QVERIFY(!SysHelper::isValidBatteryName(QStringLiteral("../foo")));
    QVERIFY(!SysHelper::isValidBatteryName(QStringLiteral("../etc/passwd")));
    QVERIFY(!SysHelper::isValidBatteryName(QStringLiteral("BAT/0")));
    QVERIFY(!SysHelper::isValidBatteryName(QStringLiteral("-BAT0")));
    QVERIFY(!SysHelper::isValidBatteryName(QStringLiteral("BAT 0")));
    QVERIFY(!SysHelper::isValidBatteryName(QStringLiteral("BAT0\n")));
    QVERIFY(!SysHelper::isValidBatteryName(QStringLiteral("BAT0\x01")));
    QVERIFY(!SysHelper::isValidBatteryName(QString(256, QLatin1Char('A'))));

    // 2. SysHelper::rewriteUfwBeforeRules (idempotent toggle preserving comments & unrelated rules)
    const QByteArray sampleRules = QByteArrayLiteral(
        "# ok icmp codes for INPUT\n"
        "-A ufw-before-input -p icmp --icmp-type destination-unreachable -j ACCEPT\n"
        "# -A ufw-before-input -p icmp --icmp-type echo-request -j ACCEPT\n"
        "-A ufw-before-input -p icmp --icmp-type echo-request -j ACCEPT\n"
        "-A ufw-before-input -p icmp --icmp-type time-exceeded -j ACCEPT\r\n"
        "COMMIT\n");
    const QByteArray expectedStealth = QByteArrayLiteral(
        "# ok icmp codes for INPUT\n"
        "-A ufw-before-input -p icmp --icmp-type destination-unreachable -j ACCEPT\n"
        "# -A ufw-before-input -p icmp --icmp-type echo-request -j ACCEPT\n"
        "-A ufw-before-input -p icmp --icmp-type echo-request -j DROP\n"
        "-A ufw-before-input -p icmp --icmp-type time-exceeded -j ACCEPT\r\n"
        "COMMIT\n");

    const QByteArray stealthOnce = SysHelper::rewriteUfwBeforeRules(sampleRules, true);
    QCOMPARE(stealthOnce, expectedStealth);
    QCOMPARE(SysHelper::rewriteUfwBeforeRules(stealthOnce, true), expectedStealth);

    const QByteArray unstealthOnce = SysHelper::rewriteUfwBeforeRules(stealthOnce, false);
    QCOMPARE(unstealthOnce, sampleRules);
    QCOMPARE(SysHelper::rewriteUfwBeforeRules(unstealthOnce, false), sampleRules);

    QCOMPARE(SysHelper::ufwDefaultIncomingArgs(true),
             (QStringList{QStringLiteral("default"), QStringLiteral("deny"), QStringLiteral("incoming")}));
    QCOMPARE(SysHelper::ufwDefaultIncomingArgs(false),
             (QStringList{QStringLiteral("default"), QStringLiteral("allow"), QStringLiteral("incoming")}));

    QCOMPARE(SysHelper::firewalldDefaultZoneArgs(true),
             (QStringList{QStringLiteral("--set-default-zone=drop")}));
    QCOMPARE(SysHelper::firewalldDefaultZoneArgs(false),
             (QStringList{QStringLiteral("--set-default-zone=public")}));
    QCOMPARE(SysHelper::firewalldLogDeniedArgs(true),
             (QStringList{QStringLiteral("--set-log-denied=all")}));
    QCOMPARE(SysHelper::firewalldLogDeniedArgs(false),
             (QStringList{QStringLiteral("--set-log-denied=off")}));
    QCOMPARE(SysHelper::firewalldIcmpBlockArgs(true),
             (QStringList{QStringLiteral("--permanent"), QStringLiteral("--add-icmp-block=echo-request")}));
    QCOMPARE(SysHelper::firewalldIcmpBlockArgs(false),
             (QStringList{QStringLiteral("--permanent"), QStringLiteral("--remove-icmp-block=echo-request")}));

    {
        ScopedEnvVar envBus("LERP_SYSHELPER_BUS", "session");
        QCOMPARE(SysHelper::defaultBus().name(), QDBusConnection::sessionBus().name());
    }

    if (!QDBusConnection::sessionBus().isConnected())
        QSKIP("session D-Bus is unavailable");

    qDBusRegisterMetaType<QMap<QString, QString>>();
    qDBusRegisterMetaType<TestPolkitSubject>();
    qDBusRegisterMetaType<TestPolkitAuthResult>();

    // 3. Real SysHelper + mock org.freedesktop.PolicyKit1 on dedicated session-bus threads
    {
        struct MockPolkitThread : QThread
        {
            QString connName;
            QMutex readyMutex;
            QWaitCondition readyCond;
            bool initialized = false;
            bool ready = false;
            MockPolkitAuthority *authority = nullptr;

            void run() override
            {
                QDBusConnection bus =
                    QDBusConnection::connectToBus(QDBusConnection::SessionBus, connName);
                MockPolkitAuthority mock;
                authority = &mock;

                const QString svc = QStringLiteral("org.freedesktop.PolicyKit1");
                const QString path = QStringLiteral("/org/freedesktop/PolicyKit1/Authority");

                bool objReg = false;
                bool svcReg = false;
                auto cleanup = qScopeGuard([&]() {
                    if (bus.isConnected()) {
                        if (svcReg)
                            bus.unregisterService(svc);
                        if (objReg)
                            bus.unregisterObject(path);
                    }
                    authority = nullptr;
                    bus = QDBusConnection(QString());
                    QDBusConnection::disconnectFromBus(connName);
                });

                const bool ok = bus.isConnected()
                    && (objReg = bus.registerObject(path, &mock, QDBusConnection::ExportAllSlots))
                    && (svcReg = bus.registerService(svc));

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

        struct RealSysHelperThread : QThread
        {
            QString connName;
            QMutex readyMutex;
            QWaitCondition readyCond;
            bool initialized = false;
            bool ready = false;

            void run() override
            {
                QDBusConnection bus =
                    QDBusConnection::connectToBus(QDBusConnection::SessionBus, connName);
                SysHelper helper(bus);
                helper.setIdleTimeoutMs(0);

                const QString svc = QString::fromLatin1(SysHelper::kServiceName);
                const QString path = QString::fromLatin1(SysHelper::kObjectPath);

                bool objReg = false;
                bool svcReg = false;
                auto cleanup = qScopeGuard([&]() {
                    if (bus.isConnected()) {
                        if (svcReg)
                            bus.unregisterService(svc);
                        if (objReg)
                            bus.unregisterObject(path);
                    }
                    bus = QDBusConnection(QString());
                    QDBusConnection::disconnectFromBus(connName);
                });

                const bool ok = bus.isConnected()
                    && (objReg = bus.registerObject(path, &helper,
                                                    QDBusConnection::ExportScriptableSlots))
                    && (svcReg = bus.registerService(svc));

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

        MockPolkitThread polkitThread;
        polkitThread.connName =
            QStringLiteral("lerp-mock-polkit-p%1").arg(QCoreApplication::applicationPid());
        polkitThread.start();
        auto stopPolkit = qScopeGuard([&]() {
            polkitThread.quit();
            polkitThread.wait(3000);
        });
        {
            QMutexLocker lock(&polkitThread.readyMutex);
            while (!polkitThread.initialized)
                polkitThread.readyCond.wait(&polkitThread.readyMutex, 3000);
        }
        QVERIFY(polkitThread.ready);

        RealSysHelperThread helperThread;
        helperThread.connName =
            QStringLiteral("lerp-real-syshelper-p%1").arg(QCoreApplication::applicationPid());
        helperThread.start();
        auto stopHelper = qScopeGuard([&]() {
            helperThread.quit();
            helperThread.wait(3000);
        });
        {
            QMutexLocker lock(&helperThread.readyMutex);
            while (!helperThread.initialized)
                helperThread.readyCond.wait(&helperThread.readyMutex, 3000);
        }
        QVERIFY(helperThread.ready);

        auto onPolkit = [&](auto fn) {
            QMetaObject::invokeMethod(polkitThread.authority, std::move(fn),
                                      Qt::BlockingQueuedConnection);
        };

        auto callHelper = [](const QString &method, const QVariantList &args) -> QDBusMessage {
            QDBusMessage msg = QDBusMessage::createMethodCall(
                QString::fromLatin1(SysHelper::kServiceName),
                QString::fromLatin1(SysHelper::kObjectPath),
                QString::fromLatin1(SysHelper::kInterfaceName),
                method);
            msg.setArguments(args);
            return QDBusConnection::sessionBus().call(msg, QDBus::Block, 5000);
        };

        // Polkit denies -> AccessDenied for all privileged methods
        onPolkit([&]() { polkitThread.authority->authorizeNext = false; });

        const QDBusMessage deniedCharge =
            callHelper(QStringLiteral("SetChargeThreshold"), {QStringLiteral("BAT0"), 80u});
        QCOMPARE(deniedCharge.type(), QDBusMessage::ErrorMessage);
        QCOMPARE(deniedCharge.errorName(), QStringLiteral("org.freedesktop.DBus.Error.AccessDenied"));

        int polkitCalls = 0;
        QString actionId;
        QString subjectKind;
        QString callerName;
        quint32 flags = 0;
        onPolkit([&]() {
            polkitCalls = polkitThread.authority->callCount;
            actionId = polkitThread.authority->lastActionId;
            subjectKind = polkitThread.authority->lastSubjectKind;
            callerName = polkitThread.authority->lastCallerName;
            flags = polkitThread.authority->lastFlags;
        });
        QCOMPARE(polkitCalls, 1);
        QCOMPARE(actionId, QString::fromLatin1(SysHelper::kActionChargeThreshold));
        QCOMPARE(subjectKind, QStringLiteral("system-bus-name"));
        QVERIFY(!callerName.isEmpty());
        QCOMPARE(flags, 1u);

        const QDBusMessage deniedUfw =
            callHelper(QStringLiteral("SetUfwEnabled"), {true});
        QCOMPARE(deniedUfw.type(), QDBusMessage::ErrorMessage);
        QCOMPARE(deniedUfw.errorName(), QStringLiteral("org.freedesktop.DBus.Error.AccessDenied"));
        onPolkit([&]() { actionId = polkitThread.authority->lastActionId; });
        QCOMPARE(actionId, QString::fromLatin1(SysHelper::kActionFirewall));

        const QDBusMessage deniedOpts =
            callHelper(QStringLiteral("SetUfwOptions"), {true, true, true});
        QCOMPARE(deniedOpts.type(), QDBusMessage::ErrorMessage);
        QCOMPARE(deniedOpts.errorName(), QStringLiteral("org.freedesktop.DBus.Error.AccessDenied"));

        // Polkit approves -> invalid battery name and invalid thresholds rejected cleanly
        onPolkit([&]() { polkitThread.authority->authorizeNext = true; });

        const QDBusMessage badBat = callHelper(
            QStringLiteral("SetChargeThreshold"), {QStringLiteral("../etc/passwd"), 80u});
        QCOMPARE(badBat.type(), QDBusMessage::ErrorMessage);
        QCOMPARE(badBat.errorName(), QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"));

        const QDBusMessage badSlashBat = callHelper(
            QStringLiteral("SetChargeThreshold"), {QStringLiteral("BAT/0"), 80u});
        QCOMPARE(badSlashBat.type(), QDBusMessage::ErrorMessage);
        QCOMPARE(badSlashBat.errorName(), QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"));

        const QDBusMessage tooHigh = callHelper(
            QStringLiteral("SetChargeThreshold"), {QStringLiteral("BAT0"), 150u});
        QCOMPARE(tooHigh.type(), QDBusMessage::ErrorMessage);
        QCOMPARE(tooHigh.errorName(), QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"));

        const QDBusMessage tooLow = callHelper(
            QStringLiteral("SetChargeThreshold"), {QStringLiteral("BAT0"), 0u});
        QCOMPARE(tooLow.type(), QDBusMessage::ErrorMessage);
        QCOMPARE(tooLow.errorName(), QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"));

        // Valid args pass Polkit and argument validation and reach sysfs open (never AccessDenied/InvalidArgs)
        const QDBusMessage validCharge = callHelper(
            QStringLiteral("SetChargeThreshold"), {QStringLiteral("BAT0"), 80u});
        if (validCharge.type() == QDBusMessage::ErrorMessage) {
            QVERIFY(validCharge.errorName()
                    != QStringLiteral("org.freedesktop.DBus.Error.AccessDenied"));
            QVERIFY(validCharge.errorName()
                    != QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"));
        }
    }

    // 4. Bridges calling mock org.lerp.SysHelper on session bus never spawn pkexec on AccessDenied or success
    {
        QTemporaryDir binDir;
        QVERIFY(binDir.isValid());
        const QString canaryPath = binDir.filePath(QStringLiteral("pkexec-invoked"));
        const QString fakePkexec = binDir.filePath(QStringLiteral("pkexec"));
        QVERIFY(writeBytes(
            fakePkexec,
            QByteArrayLiteral("#!/bin/sh\necho invoked > \"") + canaryPath.toUtf8()
                + QByteArrayLiteral("\"\nexit 1\n")));
        QCOMPARE(::chmod(QFile::encodeName(fakePkexec).constData(), 0755), 0);

        struct MockSysHelperThread : QThread
        {
            QString connName;
            QMutex readyMutex;
            QWaitCondition readyCond;
            bool initialized = false;
            bool ready = false;
            MockSysHelper *helper = nullptr;

            void run() override
            {
                QDBusConnection bus =
                    QDBusConnection::connectToBus(QDBusConnection::SessionBus, connName);
                MockSysHelper mock;
                helper = &mock;

                const QString svc = QString::fromLatin1(SysHelper::kServiceName);
                const QString path = QString::fromLatin1(SysHelper::kObjectPath);

                bool objReg = false;
                bool svcReg = false;
                auto cleanup = qScopeGuard([&]() {
                    if (bus.isConnected()) {
                        if (svcReg)
                            bus.unregisterService(svc);
                        if (objReg)
                            bus.unregisterObject(path);
                    }
                    helper = nullptr;
                    bus = QDBusConnection(QString());
                    QDBusConnection::disconnectFromBus(connName);
                });

                const bool ok = bus.isConnected()
                    && (objReg = bus.registerObject(path, &mock,
                                                    QDBusConnection::ExportScriptableSlots))
                    && (svcReg = bus.registerService(svc));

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

        MockSysHelperThread server;
        server.connName =
            QStringLiteral("lerp-mock-syshelper-p%1").arg(QCoreApplication::applicationPid());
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

        auto onHelper = [&](auto fn) {
            QMetaObject::invokeMethod(server.helper, std::move(fn), Qt::BlockingQueuedConnection);
        };

        ScopedEnvVar envPath("PATH", binDir.path().toUtf8());
        ScopedEnvVar envSecBus("LERP_SECURITY_BUS", "session");
        ScopedEnvVar envPowerBus("LERP_POWER_BUS", "session");

        // FirewallBridge::setFirewallEnabled / setFirewallOptions -> AccessDenied does not fall back to pkexec
        FirewallBridge secBridge;
        QSignalSpy secOpSpy(&secBridge, &FirewallBridge::operationFinished);
        QSignalSpy fwChangedSpy(&secBridge, &FirewallBridge::firewallChanged);

        onHelper([&]() { server.helper->denyNext = true; });
        secBridge.setFirewallEnabled(QStringLiteral("ufw"), true);
        QTRY_COMPARE_WITH_TIMEOUT(secOpSpy.count(), 1, 2000);
        QCOMPARE(secOpSpy.at(0).at(0).toString(), QStringLiteral("setFirewallEnabled"));
        QCOMPARE(secOpSpy.at(0).at(1).toBool(), false);
        QCOMPARE(secOpSpy.at(0).at(2).toString(), QStringLiteral("Authentication was cancelled."));
        QCOMPARE(fwChangedSpy.count(), 0);
        QVERIFY(!QFileInfo::exists(canaryPath));

        int ufwEnabledCalls = 0;
        bool lastUfwEnabled = false;
        bool lastPolkit = false;
        onHelper([&]() {
            ufwEnabledCalls = server.helper->ufwEnabledCalls;
            lastUfwEnabled = server.helper->lastUfwEnabled;
            lastPolkit = server.helper->lastPolkit;
        });
        QCOMPARE(ufwEnabledCalls, 1);
        QCOMPARE(lastUfwEnabled, true);
        QCOMPARE(lastPolkit, true);

        // FirewallBridge::setFirewallEnabled -> success emits operationFinished(true, "") without pkexec
        secOpSpy.clear();
        onHelper([&]() { server.helper->denyNext = false; });
        secBridge.setFirewallEnabled(QStringLiteral("ufw"), false);
        QTRY_COMPARE_WITH_TIMEOUT(secOpSpy.count(), 1, 2000);
        QCOMPARE(secOpSpy.at(0).at(0).toString(), QStringLiteral("setFirewallEnabled"));
        QCOMPARE(secOpSpy.at(0).at(1).toBool(), true);
        QCOMPARE(secOpSpy.at(0).at(2).toString(), QString());
        QCOMPARE(fwChangedSpy.count(), 1);
        QVERIFY(!QFileInfo::exists(canaryPath));

        // FirewallBridge::setFirewallOptions -> AccessDenied and success without pkexec
        secOpSpy.clear();
        onHelper([&]() { server.helper->denyNext = true; });
        secBridge.setFirewallOptions(QStringLiteral("ufw"), true, true, false);
        QTRY_COMPARE_WITH_TIMEOUT(secOpSpy.count(), 1, 2000);
        QCOMPARE(secOpSpy.at(0).at(0).toString(), QStringLiteral("setFirewallOptions"));
        QCOMPARE(secOpSpy.at(0).at(1).toBool(), false);
        QCOMPARE(secOpSpy.at(0).at(2).toString(), QStringLiteral("Authentication was cancelled."));
        QVERIFY(!QFileInfo::exists(canaryPath));

        secOpSpy.clear();
        onHelper([&]() { server.helper->denyNext = false; });
        secBridge.setFirewallOptions(QStringLiteral("ufw"), true, false, true);
        QTRY_COMPARE_WITH_TIMEOUT(secOpSpy.count(), 1, 2000);
        QCOMPARE(secOpSpy.at(0).at(0).toString(), QStringLiteral("setFirewallOptions"));
        QCOMPARE(secOpSpy.at(0).at(1).toBool(), true);
        QCOMPARE(secOpSpy.at(0).at(2).toString(), QString());
        QVERIFY(!QFileInfo::exists(canaryPath));

        secOpSpy.clear();
        onHelper([&]() { server.helper->denyNext = false; });
        secBridge.setFirewallOptions(QStringLiteral("ufw"), false, false, false);
        QTRY_COMPARE_WITH_TIMEOUT(secOpSpy.count(), 1, 2000);
        QCOMPARE(secOpSpy.at(0).at(0).toString(), QStringLiteral("setFirewallOptions"));
        QCOMPARE(secOpSpy.at(0).at(1).toBool(), true);
        QCOMPARE(secOpSpy.at(0).at(2).toString(), QString());
        bool lastBlockAll = true;
        onHelper([&]() { lastBlockAll = server.helper->lastBlockAll; });
        QCOMPARE(lastBlockAll, false);
        QVERIFY(!QFileInfo::exists(canaryPath));

        // PowerBridge::setChargeThreshold rejects env-overridden sysfs paths before SysHelper/pkexec
        QTemporaryDir fakeSysfs;
        QVERIFY(fakeSysfs.isValid());
        QVERIFY(makeDevice(fakeSysfs.path(), QStringLiteral("BAT0")));
        QVERIFY(writeAttribute(fakeSysfs.path(), QStringLiteral("BAT0"), QStringLiteral("type"), "Battery\n"));
        QVERIFY(writeAttribute(fakeSysfs.path(), QStringLiteral("BAT0"), QStringLiteral("present"), "1\n"));
        QVERIFY(writeAttribute(fakeSysfs.path(), QStringLiteral("BAT0"), QStringLiteral("capacity"), "70\n"));
        QVERIFY(writeAttribute(fakeSysfs.path(), QStringLiteral("BAT0"),
                               QStringLiteral("charge_control_end_threshold"), "80\n"));
        ScopedEnvVar envPowerRoot("LERP_POWER_SUPPLY_ROOT", fakeSysfs.path().toUtf8());

        PowerBridge powerBridge;
        QSignalSpy powerOpSpy(&powerBridge, &PowerBridge::operationFinished);
        powerBridge.setChargeThreshold(75);
        QCOMPARE(powerOpSpy.count(), 1);
        QCOMPARE(powerOpSpy.at(0).at(0).toString(), QStringLiteral("setChargeThreshold"));
        QCOMPARE(powerOpSpy.at(0).at(1).toBool(), false);
        int chargeCalls = 0;
        onHelper([&]() { chargeCalls = server.helper->chargeThresholdCalls; });
        QCOMPARE(chargeCalls, 0);
        QVERIFY(!QFileInfo::exists(canaryPath));
    }
}

void TestSystem::liveDbusSignalSubscriptions()
{
    if (!QDBusConnection::sessionBus().isConnected())
        QSKIP("session D-Bus is unavailable");

    const QString permSvc =
        QStringLiteral("org.lerp.test.permissionstore.p%1").arg(QCoreApplication::applicationPid());
    const QString firewallSvc =
        QStringLiteral("org.lerp.test.firewalld.p%1").arg(QCoreApplication::applicationPid());
    ScopedEnvVar envPermStoreSvc("LERP_PERMISSION_STORE_SERVICE", permSvc.toUtf8());
    ScopedEnvVar envFirewallSvc("LERP_FIREWALLD_SERVICE", firewallSvc.toUtf8());

    qDBusRegisterMetaType<TestPermissionMap>();

    struct LiveSignalServerThread : QThread
    {
        QString connName;
        QMutex readyMutex;
        QWaitCondition readyCond;
        bool initialized = false;
        bool ready = false;
        MockSignalEmitter *emitter = nullptr;
        QStringList registeredServices;

        void run() override
        {
            QDBusConnection bus =
                QDBusConnection::connectToBus(QDBusConnection::SessionBus, connName);
            MockSignalEmitter localEmitter;
            emitter = &localEmitter;

            const QStringList services = {
                QStringLiteral("org.freedesktop.UPower"),
                qEnvironmentVariable("LERP_PERMISSION_STORE_SERVICE",
                                     QStringLiteral("org.freedesktop.impl.portal.PermissionStore")),
                qEnvironmentVariable("LERP_FIREWALLD_SERVICE",
                                     QStringLiteral("org.fedoraproject.FirewallD1")),
            };

            auto cleanup = qScopeGuard([&]() {
                if (bus.isConnected()) {
                    for (const QString &svc : registeredServices)
                        bus.unregisterService(svc);
                }
                emitter = nullptr;
                bus = QDBusConnection(QString());
                QDBusConnection::disconnectFromBus(connName);
            });

            bool ok = bus.isConnected();
            if (ok) {
                for (const QString &svc : services) {
                    if (!bus.registerService(svc)) {
                        ok = false;
                        break;
                    }
                    registeredServices.append(svc);
                }
            }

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

    LiveSignalServerThread server;
    server.connName =
        QStringLiteral("lerp-live-signals-p%1").arg(QCoreApplication::applicationPid());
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

    auto sendFromServer = [&](const QDBusMessage &msg) {
        QMetaObject::invokeMethod(
            server.emitter,
            [connName = server.connName, msg]() { QDBusConnection(connName).send(msg); },
            Qt::BlockingQueuedConnection);
    };

    // 1. PowerBridge::subscribe() reacts to UPower DeviceAdded, DeviceRemoved, and Device PropertiesChanged
    {
        ScopedEnvVar envPowerBus("LERP_POWER_BUS", "session");

        PowerBridge powerBridge;
        powerBridge.subscribe();
        powerBridge.subscribe();

        QSignalSpy batterySpy(&powerBridge, &PowerBridge::batteryChanged);
        const QDBusObjectPath devPath(QStringLiteral("/org/freedesktop/UPower/devices/battery_BAT0"));

        QDBusMessage addedSig = QDBusMessage::createSignal(
            QStringLiteral("/org/freedesktop/UPower"),
            QStringLiteral("org.freedesktop.UPower"),
            QStringLiteral("DeviceAdded"));
        addedSig << QVariant::fromValue(devPath);
        sendFromServer(addedSig);
        QTRY_COMPARE_WITH_TIMEOUT(batterySpy.count(), 1, 2000);

        QDBusMessage removedSig = QDBusMessage::createSignal(
            QStringLiteral("/org/freedesktop/UPower"),
            QStringLiteral("org.freedesktop.UPower"),
            QStringLiteral("DeviceRemoved"));
        removedSig << QVariant::fromValue(devPath);
        sendFromServer(removedSig);
        QTRY_COMPARE_WITH_TIMEOUT(batterySpy.count(), 2, 2000);

        QDBusMessage propSig = QDBusMessage::createSignal(
            devPath.path(),
            QStringLiteral("org.freedesktop.DBus.Properties"),
            QStringLiteral("PropertiesChanged"));
        propSig << QStringLiteral("org.freedesktop.UPower.Device")
                << QVariantMap{{QStringLiteral("Percentage"), 75.0}}
                << QStringList{};
        sendFromServer(propSig);
        QTRY_COMPARE_WITH_TIMEOUT(batterySpy.count(), 3, 2000);

        // Unrelated interface or empty change set should not trigger batteryChanged()
        QDBusMessage ignoredPropSig = QDBusMessage::createSignal(
            devPath.path(),
            QStringLiteral("org.freedesktop.DBus.Properties"),
            QStringLiteral("PropertiesChanged"));
        ignoredPropSig << QStringLiteral("org.freedesktop.UPower")
                       << QVariantMap{{QStringLiteral("OnBattery"), true}}
                       << QStringList{};
        sendFromServer(ignoredPropSig);
        QTest::qWait(50);
        QCOMPARE(batterySpy.count(), 3);
    }

    // 2. SecurityBridge privacy + FirewallBridge firewalld signal subscriptions
    {
        ScopedEnvVar envSecBus("LERP_SECURITY_BUS", "session");

        SecurityBridge secBridge;
        FirewallBridge fwBridge;
        secBridge.subscribe();
        secBridge.subscribe();
        fwBridge.subscribe();
        fwBridge.subscribe();

        QSignalSpy privacySpy(&secBridge, &SecurityBridge::privacyChanged);
        QSignalSpy firewallSpy(&fwBridge, &FirewallBridge::firewallChanged);

        QDBusMessage permSig = QDBusMessage::createSignal(
            QStringLiteral("/org/freedesktop/impl/portal/PermissionStore"),
            QStringLiteral("org.freedesktop.impl.portal.PermissionStore"),
            QStringLiteral("Changed"));
        permSig << QStringLiteral("devices")
                << QStringLiteral("camera")
                << false
                << QVariant::fromValue(QDBusVariant(QString()))
                << QVariant::fromValue(TestPermissionMap{});
        sendFromServer(permSig);
        QTRY_COMPARE_WITH_TIMEOUT(privacySpy.count(), 1, 2000);
        QCOMPARE(firewallSpy.count(), 0);

        QDBusMessage reloadedSig = QDBusMessage::createSignal(
            QStringLiteral("/org/fedoraproject/FirewallD1"),
            QStringLiteral("org.fedoraproject.FirewallD1"),
            QStringLiteral("Reloaded"));
        sendFromServer(reloadedSig);
        QTRY_COMPARE_WITH_TIMEOUT(firewallSpy.count(), 1, 2000);

        QDBusMessage zoneSig = QDBusMessage::createSignal(
            QStringLiteral("/org/fedoraproject/FirewallD1"),
            QStringLiteral("org.fedoraproject.FirewallD1"),
            QStringLiteral("DefaultZoneChanged"));
        zoneSig << QStringLiteral("drop");
        sendFromServer(zoneSig);
        QTRY_COMPARE_WITH_TIMEOUT(firewallSpy.count(), 2, 2000);

        // Empty table or empty zone signals are ignored cleanly
        QDBusMessage emptyPermSig = QDBusMessage::createSignal(
            QStringLiteral("/org/freedesktop/impl/portal/PermissionStore"),
            QStringLiteral("org.freedesktop.impl.portal.PermissionStore"),
            QStringLiteral("Changed"));
        emptyPermSig << QString();
        sendFromServer(emptyPermSig);

        QDBusMessage emptyZoneSig = QDBusMessage::createSignal(
            QStringLiteral("/org/fedoraproject/FirewallD1"),
            QStringLiteral("org.fedoraproject.FirewallD1"),
            QStringLiteral("DefaultZoneChanged"));
        emptyZoneSig << QString();
        sendFromServer(emptyZoneSig);

        QTest::qWait(50);
        QCOMPARE(privacySpy.count(), 1);
        QCOMPARE(firewallSpy.count(), 2);
    }
}

void TestSystem::clipboardBridgeHelpersAndPersistence()
{
    QVERIFY(ClipboardBridge::shouldIgnoreMimeTypes({QStringLiteral("x-kde-passwordManagerHint")}));
    QVERIFY(ClipboardBridge::shouldIgnoreMimeTypes(
        {QStringLiteral("text/plain"), QStringLiteral("X-KDE-PASSWORDMANAGERHINT;charset=utf-8")}));
    QVERIFY(ClipboardBridge::shouldIgnoreMimeTypes(
        {QStringLiteral("application/x-password-manager")}));
    QVERIFY(ClipboardBridge::shouldIgnoreMimeTypes(
        {QStringLiteral("APPLICATION/X-PASSWORD-MANAGER; foo=bar")}));
    QVERIFY(ClipboardBridge::shouldIgnoreMimeTypes(
        {QStringLiteral("x-special/gnome-copied-password")}));
    QVERIFY(ClipboardBridge::shouldIgnoreMimeTypes(
        {QStringLiteral(" X-SPECIAL/GNOME-COPIED-PASSWORD ; param=1 ")}));
    QVERIFY(ClipboardBridge::shouldIgnoreMimeTypes(
        {QStringLiteral("sensitive/plain")}));
    QVERIFY(ClipboardBridge::shouldIgnoreMimeTypes(
        {QStringLiteral("SENSITIVE/PLAIN; charset=utf-8")}));
    QVERIFY(ClipboardBridge::shouldIgnoreMimeTypes(
        {QStringLiteral("x-kde-clipboard-ignored")}));
    QVERIFY(ClipboardBridge::shouldIgnoreMimeTypes(
        {QStringLiteral("application/x-copyq-hidden")}));
    QVERIFY(ClipboardBridge::shouldIgnoreMimeTypes(
        {QStringLiteral("application/x-nspasteboard-concealed-type")}));
    QVERIFY(!ClipboardBridge::shouldIgnoreMimeTypes(
        {QStringLiteral("text/plain;charset=utf-8"), QStringLiteral("image/png")}));
    QVERIFY(!ClipboardBridge::shouldIgnoreMimeTypes({}));

    QCOMPARE(ClipboardBridge::makeTextPreview(QStringLiteral("  hello\t\n  world \r\n ")),
             QStringLiteral("hello world"));
    QCOMPARE(ClipboardBridge::makeTextPreview(QStringLiteral("ab\x01\x07\x1F") + QStringLiteral("cd")),
             QStringLiteral("abcd"));

    const QString emojiUnit = QStringLiteral("\U0001F600");
    QCOMPARE(emojiUnit.size(), 2);
    const QString longEmoji = emojiUnit.repeated(210);
    const QString preview = ClipboardBridge::makeTextPreview(longEmoji);
    QVERIFY(preview.size() <= 200);
    QVERIFY(preview.endsWith(QChar(0x2026)));
    for (qsizetype i = 0; i < preview.size(); ++i) {
        if (preview.at(i).isHighSurrogate()) {
            QVERIFY(i + 1 < preview.size());
            QVERIFY(preview.at(i + 1).isLowSurrogate());
            ++i;
        } else {
            QVERIFY(!preview.at(i).isLowSurrogate());
        }
    }
    QCOMPARE(preview.left(preview.size() - 1), emojiUnit.repeated(99));

    const QString plainEmojiTest = QStringLiteral(
        "# group: Smileys & Emotion\n"
        "# subgroup: face-smiling\n"
        "1F600 ; fully-qualified # \U0001F600 E1.0 grinning face\n"
        "1F44B 1F3FB ; fully-qualified # \U0001F44B\U0001F3FB E1.0 waving hand: light skin tone\n"
        "1F603 ; unqualified # \U0001F603 E0.6 grinning face with big eyes\n"
        "# group: Animals & Nature\n"
        "1F436 ; fully-qualified # \U0001F436 E0.6 dog face\n");
    const QVariantList plainParsed = ClipboardBridge::parseEmojiFile(plainEmojiTest);
    QCOMPARE(plainParsed.size(), 2);
    const QVariantList plainRow0 = plainParsed.at(0).toList();
    QCOMPARE(plainRow0.size(), 5);
    QCOMPARE(plainRow0.at(0).toString(), QStringLiteral("\U0001F600"));
    QCOMPARE(plainRow0.at(1).toString(), QStringLiteral("grinning face"));
    QCOMPARE(plainRow0.at(2).toString(), QString());
    QCOMPARE(plainRow0.at(3).toInt(), 0);
    QCOMPARE(plainRow0.at(4).toString(), QStringLiteral("grinning face"));

    const QVariantList plainRow1 = plainParsed.at(1).toList();
    QCOMPARE(plainRow1.at(0).toString(), QStringLiteral("\U0001F436"));
    QCOMPARE(plainRow1.at(1).toString(), QStringLiteral("dog face"));
    QCOMPARE(plainRow1.at(3).toInt(), 2);

    const QString combinedEmoji = QStringLiteral(
        "@@TEST@@\n"
        "# group: Smileys & Emotion\n"
        "1F600 ; fully-qualified # \U0001F600 E1.0 grinning face\n"
        "2764 FE0F ; fully-qualified # \u2764\uFE0F E0.6 red heart\n"
        "@@CLDR@@\n"
        "<annotation cp=\"\U0001F600\">face | grin</annotation>\n"
        "<annotation cp=\"\U0001F600\" type=\"tts\">grinning face</annotation>\n"
        "<annotation cp=\"\u2764\">heart &amp; love</annotation>\n");
    const QVariantList combinedParsed = ClipboardBridge::parseEmojiFile(combinedEmoji);
    QCOMPARE(combinedParsed.size(), 2);
    const QVariantList combRow0 = combinedParsed.at(0).toList();
    QCOMPARE(combRow0.at(0).toString(), QStringLiteral("\U0001F600"));
    QCOMPARE(combRow0.at(2).toString(), QStringLiteral("face grin"));
    QCOMPARE(combRow0.at(4).toString(), QStringLiteral("grinning face face grin"));
    const QVariantList combRow1 = combinedParsed.at(1).toList();
    QCOMPARE(combRow1.at(0).toString(), QStringLiteral("\u2764\uFE0F"));
    QCOMPARE(combRow1.at(2).toString(), QStringLiteral("heart & love"));
    QCOMPARE(combRow1.at(4).toString(), QStringLiteral("red heart heart & love"));

    QVERIFY(ClipboardBridge::parseEmojiFile(QString()).isEmpty());
    QVERIFY(ClipboardBridge::parseEmojiFile(QStringLiteral("@@CLDR@@\n@@TEST@@\n")).isEmpty());

    ScopedEnvVar envWayland("WAYLAND_DISPLAY", "lerp-nonexistent-wayland-test");
    ScopedEnvVar envWaylandSock("WAYLAND_SOCKET", QByteArray());

    ClipboardBridge bridge;
    const QVariantMap fontInfo = bridge.emojiFontInfo();
    QVERIFY(fontInfo.contains(QStringLiteral("family")));
    QVERIFY(fontInfo.contains(QStringLiteral("color")));
    QCOMPARE(fontInfo.value(QStringLiteral("family")).typeId(), QMetaType::QString);
    QCOMPARE(fontInfo.value(QStringLiteral("color")).typeId(), QMetaType::Bool);

    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString clipDir = temp.filePath(QStringLiteral("clip"));
    QVERIFY(QDir().mkpath(clipDir));

    auto writeTinyPng = [](const QString &path) {
        QImage img(4, 4, QImage::Format_RGB32);
        img.fill(Qt::blue);
        QVERIFY(img.save(path, "PNG"));
    };

    const QString img1Path = clipDir + QStringLiteral("/1.png");
    const QString img2Path = clipDir + QStringLiteral("/2.png");
    writeTinyPng(img1Path);
    writeTinyPng(img2Path);

    const QJsonObject histRoot{
        {QStringLiteral("version"), 1},
        {QStringLiteral("nextId"), 3},
        {QStringLiteral("entries"),
         QJsonArray{
             QJsonObject{
                 {QStringLiteral("id"), 3},
                 {QStringLiteral("ts"), 1700000300},
                 {QStringLiteral("kind"), QStringLiteral("text")},
                 {QStringLiteral("text"), QStringLiteral("Newest note")},
                 {QStringLiteral("mime"), QStringLiteral("text/plain;charset=utf-8")},
             },
             QJsonObject{
                 {QStringLiteral("id"), 2},
                 {QStringLiteral("ts"), 1700000200},
                 {QStringLiteral("kind"), QStringLiteral("image")},
                 {QStringLiteral("ext"), QStringLiteral("png")},
                 {QStringLiteral("mime"), QStringLiteral("image/png")},
                 {QStringLiteral("dims"), QStringLiteral("4x4")},
             },
             QJsonObject{
                 {QStringLiteral("id"), 1},
                 {QStringLiteral("ts"), 1700000100},
                 {QStringLiteral("kind"), QStringLiteral("image")},
                 {QStringLiteral("ext"), QStringLiteral("png")},
                 {QStringLiteral("mime"), QStringLiteral("image/png")},
                 {QStringLiteral("dims"), QStringLiteral("4x4")},
             },
         }},
    };
    const QString historyFile = temp.filePath(QStringLiteral("clip-history.json"));
    writeFile(historyFile, QJsonDocument(histRoot).toJson(QJsonDocument::Compact));

    QSignalSpy entriesSpy(&bridge, &ClipboardBridge::entriesChanged);
    bridge.start(QStringLiteral("relative/dir"));
    QCOMPARE(bridge.active(), false);
    QCOMPARE(bridge.count(), 0);
    bridge.start(QStringLiteral("/"));
    QCOMPARE(bridge.active(), false);
    QCOMPARE(bridge.count(), 0);

    bridge.start(temp.path());
    auto stopBridge = qScopeGuard([&]() { bridge.stop(); });

    QCOMPARE(bridge.count(), 3);
    bridge.start(QStringLiteral("relative/dir"));
    bridge.start(QStringLiteral("/"));
    QCOMPARE(bridge.count(), 3);

    const QString matPath = bridge.materializeText(3);
    QCOMPARE(matPath, QDir::cleanPath(temp.path()) + QStringLiteral("/open-3.txt"));
    struct stat matSt{};
    QCOMPARE(::lstat(QFile::encodeName(matPath).constData(), &matSt), 0);
    QVERIFY(S_ISREG(matSt.st_mode));
    QCOMPARE(static_cast<int>(matSt.st_mode & 0777), 0600);
    QFile matFile(matPath);
    QVERIFY(matFile.open(QIODevice::ReadOnly));
    QCOMPARE(matFile.readAll(), QByteArrayLiteral("Newest note"));
    matFile.close();
    QCOMPARE(bridge.materializeText(2), QString());
    QCOMPARE(bridge.materializeText(0), QString());
    QCOMPARE(bridge.materializeText(999), QString());
    QCOMPARE(bridge.entries().size(), 3);
    QCOMPARE(bridge.entries().at(0).toMap().value(QStringLiteral("id")).toLongLong(), 3LL);
    QCOMPARE(bridge.entries().at(0).toMap().value(QStringLiteral("text")).toString(),
             QStringLiteral("Newest note"));
    QCOMPARE(bridge.entries().at(1).toMap().value(QStringLiteral("path")).toString(),
             QDir::cleanPath(img2Path));
    QCOMPARE(bridge.entries().at(2).toMap().value(QStringLiteral("path")).toString(),
             QDir::cleanPath(img1Path));
    QVERIFY(entriesSpy.count() >= 1);

    bridge.setMaxEntries(1);
    QCOMPARE(bridge.count(), 1);
    QCOMPARE(bridge.entries().at(0).toMap().value(QStringLiteral("id")).toLongLong(), 3LL);
    QVERIFY(!QFileInfo::exists(img1Path));
    QVERIFY(!QFileInfo::exists(img2Path));

    bridge.stop();
    bridge.setMaxEntries(50);

    const QString img11Path = clipDir + QStringLiteral("/11.png");
    const QString img12Path = clipDir + QStringLiteral("/12.png");
    writeTinyPng(img11Path);
    writeTinyPng(img12Path);

    const QJsonObject histRoot2{
        {QStringLiteral("version"), 1},
        {QStringLiteral("nextId"), 12},
        {QStringLiteral("entries"),
         QJsonArray{
             QJsonObject{
                 {QStringLiteral("id"), 12},
                 {QStringLiteral("ts"), 1700001200},
                 {QStringLiteral("kind"), QStringLiteral("image")},
                 {QStringLiteral("ext"), QStringLiteral("png")},
                 {QStringLiteral("mime"), QStringLiteral("image/png")},
                 {QStringLiteral("dims"), QStringLiteral("4x4")},
             },
             QJsonObject{
                 {QStringLiteral("id"), 11},
                 {QStringLiteral("ts"), 1700001100},
                 {QStringLiteral("kind"), QStringLiteral("image")},
                 {QStringLiteral("ext"), QStringLiteral("png")},
                 {QStringLiteral("mime"), QStringLiteral("image/png")},
                 {QStringLiteral("dims"), QStringLiteral("4x4")},
             },
         }},
    };
    writeFile(historyFile, QJsonDocument(histRoot2).toJson(QJsonDocument::Compact));

    bridge.start(temp.path());
    QCOMPARE(bridge.count(), 2);
    QVERIFY(bridge.removeEntry(11));
    QCOMPARE(bridge.count(), 1);
    QVERIFY(!QFileInfo::exists(img11Path));
    QVERIFY(QFileInfo::exists(img12Path));
    QCOMPARE(bridge.removeEntry(999), false);

    QVERIFY(QFileInfo::exists(matPath));
    bridge.wipe();
    QCOMPARE(bridge.count(), 0);
    QVERIFY(!QFileInfo::exists(img12Path));
    QVERIFY(!QFileInfo::exists(historyFile));
    QVERIFY(!QFileInfo::exists(matPath));
}

void TestSystem::powerBridgeHelpersAndMockDBus()
{
    // isValidPowerProfile
    QVERIFY(PowerBridge::isValidPowerProfile(QStringLiteral("power-saver")));
    QVERIFY(PowerBridge::isValidPowerProfile(QStringLiteral("balanced")));
    QVERIFY(PowerBridge::isValidPowerProfile(QStringLiteral("performance")));
    QVERIFY(!PowerBridge::isValidPowerProfile(QString()));
    QVERIFY(!PowerBridge::isValidPowerProfile(QStringLiteral("turbo")));
    QVERIFY(!PowerBridge::isValidPowerProfile(QStringLiteral("Balanced")));
    QVERIFY(!PowerBridge::isValidPowerProfile(QStringLiteral("power-saver\n")));

    // parseSysfsBattery: empty dir
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QVariantMap info = PowerBridge::parseSysfsBattery(root.path());
        QCOMPARE(info.value(QStringLiteral("present")).toBool(), false);
        QCOMPARE(info.value(QStringLiteral("ac")).toBool(), false);
        QVERIFY(info.value(QStringLiteral("history")).toList().isEmpty());
    }

    // parseSysfsBattery: AC-only + scope=Device skipped + present=0 skipped
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());

        QVERIFY(makeDevice(root.path(), QStringLiteral("AC0")));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("AC0"), QStringLiteral("type"), "Mains\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("AC0"), QStringLiteral("online"), "1\n"));

        QVERIFY(makeDevice(root.path(), QStringLiteral("BAT0_absent")));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT0_absent"), QStringLiteral("type"), "Battery\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT0_absent"), QStringLiteral("present"), "0\n"));

        QVERIFY(makeDevice(root.path(), QStringLiteral("hidpp_battery_0")));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("hidpp_battery_0"), QStringLiteral("type"), "Battery\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("hidpp_battery_0"), QStringLiteral("scope"), "Device\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("hidpp_battery_0"), QStringLiteral("present"), "1\n"));

        const QVariantMap info = PowerBridge::parseSysfsBattery(root.path());
        QCOMPARE(info.value(QStringLiteral("present")).toBool(), false);
        QCOMPARE(info.value(QStringLiteral("ac")).toBool(), true);
    }

    // parseSysfsBattery: energy_full/energy_full_design health math + charge_control_end_threshold
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());

        QVERIFY(makeDevice(root.path(), QStringLiteral("AC")));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("AC"), QStringLiteral("type"), "Mains\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("AC"), QStringLiteral("online"), "0\n"));

        QVERIFY(makeDevice(root.path(), QStringLiteral("BAT0")));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT0"), QStringLiteral("type"), "Battery\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT0"), QStringLiteral("present"), "1\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT0"), QStringLiteral("capacity"), "67\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT0"), QStringLiteral("status"), "Discharging\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT0"), QStringLiteral("technology"), "Li-ion\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT0"), QStringLiteral("cycle_count"), "142\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT0"), QStringLiteral("energy_full"), "40000000\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT0"), QStringLiteral("energy_full_design"), "50000000\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT0"),
                               QStringLiteral("charge_control_end_threshold"), "80\n"));

        const QVariantMap info = PowerBridge::parseSysfsBattery(root.path());
        QCOMPARE(info.value(QStringLiteral("present")).toBool(), true);
        QCOMPARE(info.value(QStringLiteral("ac")).toBool(), false);
        QCOMPARE(info.value(QStringLiteral("name")).toString(), QStringLiteral("BAT0"));
        QCOMPARE(info.value(QStringLiteral("device")).toString(),
                 QStringLiteral("/org/freedesktop/UPower/devices/battery_BAT0"));
        QCOMPARE(info.value(QStringLiteral("percent")).toInt(), 67);
        QCOMPARE(info.value(QStringLiteral("status")).toString(), QStringLiteral("Discharging"));
        QCOMPARE(info.value(QStringLiteral("technology")).toString(), QStringLiteral("Li-ion"));
        QCOMPARE(info.value(QStringLiteral("cycles")).toString(), QStringLiteral("142"));
        QCOMPARE(info.value(QStringLiteral("health")).toInt(), 80);
        QCOMPARE(info.value(QStringLiteral("limit")).toInt(), 80);
        QCOMPARE(info.value(QStringLiteral("limitPath")).toString(),
                 QDir::cleanPath(root.path()) + QStringLiteral("/BAT0/charge_control_end_threshold"));
    }

    // parseSysfsBattery: charge_full/charge_full_design fallback
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(makeDevice(root.path(), QStringLiteral("BAT1")));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT1"), QStringLiteral("type"), "Battery\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT1"), QStringLiteral("present"), "1\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT1"), QStringLiteral("capacity"), "95\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT1"), QStringLiteral("status"), "Charging\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT1"), QStringLiteral("charge_full"), "4500000\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT1"), QStringLiteral("charge_full_design"), "5000000\n"));

        const QVariantMap info = PowerBridge::parseSysfsBattery(root.path());
        QCOMPARE(info.value(QStringLiteral("present")).toBool(), true);
        QCOMPARE(info.value(QStringLiteral("name")).toString(), QStringLiteral("BAT1"));
        QCOMPARE(info.value(QStringLiteral("health")).toInt(), 90);
        QCOMPARE(info.value(QStringLiteral("limit")).toInt(), -1);
        QCOMPARE(info.value(QStringLiteral("limitPath")).toString(), QString());
    }

    // isValidChargeLimitPath: accepts valid regular file under test root, rejects symlinks,
    // traversal, and wrong filenames
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        ScopedEnvVar envRoot("LERP_POWER_SUPPLY_ROOT", root.path().toUtf8());

        QVERIFY(makeDevice(root.path(), QStringLiteral("BAT0")));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT0"),
                               QStringLiteral("charge_control_end_threshold"), "80\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT0"),
                               QStringLiteral("charge_stop_threshold"), "80\n"));
        QVERIFY(writeAttribute(root.path(), QStringLiteral("BAT0"),
                               QStringLiteral("capacity"), "67\n"));

        const QString cleanRoot = QDir::cleanPath(root.path());
        const QString validEnd = cleanRoot + QStringLiteral("/BAT0/charge_control_end_threshold");
        const QString validStop = cleanRoot + QStringLiteral("/BAT0/charge_stop_threshold");
        QVERIFY(PowerBridge::isValidChargeLimitPath(validEnd));
        QVERIFY(PowerBridge::isValidChargeLimitPath(validStop));

        // Wrong filenames
        QVERIFY(!PowerBridge::isValidChargeLimitPath(cleanRoot + QStringLiteral("/BAT0/capacity")));
        QVERIFY(!PowerBridge::isValidChargeLimitPath(
            cleanRoot + QStringLiteral("/BAT0/charge_control_start_threshold")));

        // Traversal and non-clean / relative paths
        QVERIFY(!PowerBridge::isValidChargeLimitPath(
            cleanRoot + QStringLiteral("/BAT0/../BAT0/charge_control_end_threshold")));
        QVERIFY(!PowerBridge::isValidChargeLimitPath(
            cleanRoot + QStringLiteral("/../charge_control_end_threshold")));
        QVERIFY(!PowerBridge::isValidChargeLimitPath(
            QStringLiteral("BAT0/charge_control_end_threshold")));
        QVERIFY(!PowerBridge::isValidChargeLimitPath(QString()));

        // Symlink rejected (lstat checks S_ISREG)
        QVERIFY(makeDevice(root.path(), QStringLiteral("BAT1")));
        const QString symlinkPath = cleanRoot + QStringLiteral("/BAT1/charge_control_end_threshold");
        QCOMPARE(::symlink(QFile::encodeName(validEnd).constData(),
                           QFile::encodeName(symlinkPath).constData()),
                 0);
        QVERIFY(!PowerBridge::isValidChargeLimitPath(symlinkPath));

        // Missing file rejected
        QVERIFY(!PowerBridge::isValidChargeLimitPath(
            cleanRoot + QStringLiteral("/BAT1/charge_stop_threshold")));
    }

    // Mock session-bus D-Bus test for UPower.PowerProfiles + UPower.Device.GetHistory
    if (!QDBusConnection::sessionBus().isConnected())
        QSKIP("session D-Bus is unavailable");

    qDBusRegisterMetaType<TestPowerProfileList>();
    qDBusRegisterMetaType<TestUPowerHistoryItem>();
    qDBusRegisterMetaType<QList<TestUPowerHistoryItem>>();

    struct MockPowerServerThread : QThread
    {
        QString connName;
        QList<TestUPowerHistoryItem> history;

        QMutex readyMutex;
        QWaitCondition readyCond;
        bool initialized = false;
        bool ready = false;

        MockPowerProfiles *profiles = nullptr;
        MockUPowerDevice *device = nullptr;

        void run() override
        {
            QDBusConnection bus =
                QDBusConnection::connectToBus(QDBusConnection::SessionBus, connName);
            MockPowerProfiles mockProfiles;
            MockUPowerDevice mockDevice;
            mockDevice.historyItems = history;

            profiles = &mockProfiles;
            device = &mockDevice;

            const QString profilesSvc = QStringLiteral("org.freedesktop.UPower.PowerProfiles");
            const QString profilesPath = QStringLiteral("/org/freedesktop/UPower/PowerProfiles");
            const QString upowerSvc = QStringLiteral("org.freedesktop.UPower");
            const QString batPath = QStringLiteral("/org/freedesktop/UPower/devices/battery_BAT0");

            QStringList regObjects;
            QStringList regServices;
            auto cleanup = qScopeGuard([&]() {
                if (bus.isConnected()) {
                    for (const QString &s : regServices)
                        bus.unregisterService(s);
                    for (const QString &p : regObjects)
                        bus.unregisterObject(p);
                }
                profiles = nullptr;
                device = nullptr;
                bus = QDBusConnection(QString());
                QDBusConnection::disconnectFromBus(connName);
            });

            auto regObj = [&](const QString &p, QObject *obj,
                              QDBusConnection::RegisterOptions opts) -> bool {
                if (!bus.registerObject(p, obj, opts))
                    return false;
                regObjects.append(p);
                return true;
            };
            auto regSvc = [&](const QString &s) -> bool {
                if (!bus.registerService(s))
                    return false;
                regServices.append(s);
                return true;
            };

            const bool ok = bus.isConnected()
                && regObj(profilesPath, &mockProfiles, QDBusConnection::ExportAllProperties)
                && regObj(batPath, &mockDevice,
                          QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllProperties)
                && regSvc(profilesSvc)
                && regSvc(upowerSvc);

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

    MockPowerServerThread server;
    server.connName =
        QStringLiteral("lerp-mock-power-p%1").arg(QCoreApplication::applicationPid());
    server.history = {
        {300U, 82.5, 2U},
        {100U, 91.0, 2U},
        {200U, 86.25, 1U},
    };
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
        QMetaObject::invokeMethod(server.profiles, std::move(fn), Qt::BlockingQueuedConnection);
    };

    QTemporaryDir sysfsRoot;
    QVERIFY(sysfsRoot.isValid());
    QVERIFY(makeDevice(sysfsRoot.path(), QStringLiteral("BAT0")));
    QVERIFY(writeAttribute(sysfsRoot.path(), QStringLiteral("BAT0"), QStringLiteral("type"), "Battery\n"));
    QVERIFY(writeAttribute(sysfsRoot.path(), QStringLiteral("BAT0"), QStringLiteral("present"), "1\n"));
    QVERIFY(writeAttribute(sysfsRoot.path(), QStringLiteral("BAT0"), QStringLiteral("capacity"), "82\n"));
    QVERIFY(writeAttribute(sysfsRoot.path(), QStringLiteral("BAT0"), QStringLiteral("status"), "Discharging\n"));

    ScopedEnvVar envPowerBus("LERP_POWER_BUS", "session");
    ScopedEnvVar envPowerRoot("LERP_POWER_SUPPLY_ROOT", sysfsRoot.path().toUtf8());

    PowerBridge bridge;

    // powerProfileStatus()
    const QVariantMap status = bridge.powerProfileStatus();
    QCOMPARE(status.value(QStringLiteral("available")).toBool(), true);
    QCOMPARE(status.value(QStringLiteral("activeProfile")).toString(), QStringLiteral("balanced"));
    QCOMPARE(status.value(QStringLiteral("profiles")).toStringList(),
             QStringList({QStringLiteral("power-saver"),
                          QStringLiteral("balanced"),
                          QStringLiteral("performance")}));
    QCOMPARE(status.value(QStringLiteral("error")).toString(), QString());

    // setPowerProfile() invalid rejected synchronously
    QSignalSpy opSpy(&bridge, &PowerBridge::operationFinished);
    QSignalSpy profSpy(&bridge, &PowerBridge::powerProfileChanged);
    bridge.setPowerProfile(QStringLiteral("invalid-mode"));
    QCOMPARE(opSpy.count(), 1);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("setPowerProfile"));
    QCOMPARE(opSpy.at(0).at(1).toBool(), false);
    opSpy.clear();

    // setPowerProfile("power-saver") async D-Bus call
    bridge.setPowerProfile(QStringLiteral("power-saver"));
    QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("setPowerProfile"));
    QCOMPARE(opSpy.at(0).at(1).toBool(), true);
    QCOMPARE(opSpy.at(0).at(2).toString(), QString());
    QVERIFY(profSpy.count() >= 1);

    int setCalls = 0;
    QString lastProfile;
    bool lastPolkit = false;
    bool lastCalledFromDBus = false;
    readOnServer([&]() {
        setCalls = server.profiles->setCalls;
        lastProfile = server.profiles->lastSetProfile;
        lastPolkit = server.profiles->lastSetPolkit;
        lastCalledFromDBus = server.profiles->lastSetCalledFromDBus;
    });
    QCOMPARE(setCalls, 1);
    QCOMPARE(lastProfile, QStringLiteral("power-saver"));
    // Qt 6.4 does not set QDBusContext::calledFromDBus() inside Q_PROPERTY setters
    // invoked via org.freedesktop.DBus.Properties.Set; verify when populated (Qt 6.5+).
    if (lastCalledFromDBus)
        QCOMPARE(lastPolkit, true);
    QCOMPARE(bridge.powerProfileStatus().value(QStringLiteral("activeProfile")).toString(),
             QStringLiteral("power-saver"));

    // batteryInfo() demarshals UPower.Device.GetHistory a(udu) sorted ascending by ts
    const QVariantMap bat = bridge.batteryInfo();
    QCOMPARE(bat.value(QStringLiteral("present")).toBool(), true);
    const QVariantList hist = bat.value(QStringLiteral("history")).toList();
    QCOMPARE(hist.size(), 3);
    QCOMPARE(hist.at(0).toMap().value(QStringLiteral("ts")).toUInt(), 100U);
    QCOMPARE(hist.at(0).toMap().value(QStringLiteral("pct")).toDouble(), 91.0);
    QCOMPARE(hist.at(0).toMap().value(QStringLiteral("state")).toUInt(), 2U);
    QCOMPARE(hist.at(1).toMap().value(QStringLiteral("ts")).toUInt(), 200U);
    QCOMPARE(hist.at(1).toMap().value(QStringLiteral("pct")).toDouble(), 86.25);
    QCOMPARE(hist.at(1).toMap().value(QStringLiteral("state")).toUInt(), 1U);
    QCOMPARE(hist.at(2).toMap().value(QStringLiteral("ts")).toUInt(), 300U);
    QCOMPARE(hist.at(2).toMap().value(QStringLiteral("pct")).toDouble(), 82.5);
    QCOMPARE(hist.at(2).toMap().value(QStringLiteral("state")).toUInt(), 2U);

    int histCalls = 0;
    QString histType;
    readOnServer([&]() {
        histCalls = server.device->getHistoryCalls;
        histType = server.device->lastType;
    });
    QCOMPARE(histCalls, 1);
    QCOMPARE(histType, QStringLiteral("charge"));

    // batteryInfo() exposes UPower.Device ChargeThreshold properties
    QCOMPARE(bat.value(QStringLiteral("chargeThresholdSupported")).toBool(), true);
    QCOMPARE(bat.value(QStringLiteral("chargeThresholdEnabled")).toBool(), false);
    QCOMPARE(bat.value(QStringLiteral("chargeStartThreshold")).toInt(), 75);
    QCOMPARE(bat.value(QStringLiteral("chargeEndThreshold")).toInt(), 80);

    // setChargeThreshold(30) rejects out-of-range percentage synchronously
    QSignalSpy batSpy(&bridge, &PowerBridge::batteryChanged);
    opSpy.clear();
    bridge.setChargeThreshold(30);
    QCOMPARE(opSpy.count(), 1);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("setChargeThreshold"));
    QCOMPARE(opSpy.at(0).at(1).toBool(), false);
    QVERIFY(!opSpy.at(0).at(2).toString().isEmpty());
    QCOMPARE(batSpy.count(), 0);

    // setChargeThreshold(80) invokes EnableChargeThreshold(true) with interactive auth
    opSpy.clear();
    batSpy.clear();
    bridge.setChargeThreshold(80);
    QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("setChargeThreshold"));
    QCOMPARE(opSpy.at(0).at(1).toBool(), true);
    QCOMPARE(opSpy.at(0).at(2).toString(), QString());
    QCOMPARE(batSpy.count(), 1);

    int enableCalls = 0;
    bool lastEnable = false;
    bool lastEnablePolkit = false;
    readOnServer([&]() {
        enableCalls = server.device->enableThresholdCalls;
        lastEnable = server.device->lastEnableThreshold;
        lastEnablePolkit = server.device->lastEnableThresholdPolkit;
    });
    QCOMPARE(enableCalls, 1);
    QCOMPARE(lastEnable, true);
    QCOMPARE(lastEnablePolkit, true);
    QCOMPARE(bridge.batteryInfo().value(QStringLiteral("chargeThresholdEnabled")).toBool(), true);

    // setChargeThreshold(100) invokes EnableChargeThreshold(false) with interactive auth
    opSpy.clear();
    batSpy.clear();
    bridge.setChargeThreshold(100);
    QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
    QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("setChargeThreshold"));
    QCOMPARE(opSpy.at(0).at(1).toBool(), true);
    QCOMPARE(opSpy.at(0).at(2).toString(), QString());
    QCOMPARE(batSpy.count(), 1);

    readOnServer([&]() {
        enableCalls = server.device->enableThresholdCalls;
        lastEnable = server.device->lastEnableThreshold;
        lastEnablePolkit = server.device->lastEnableThresholdPolkit;
    });
    QCOMPARE(enableCalls, 2);
    QCOMPARE(lastEnable, false);
    QCOMPARE(lastEnablePolkit, true);
    QCOMPARE(bridge.batteryInfo().value(QStringLiteral("chargeThresholdEnabled")).toBool(), false);
}

class MockFirewallDMainAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.fedoraproject.FirewallD1")

public:
    explicit MockFirewallDMainAdaptor(QObject *parent) : QDBusAbstractAdaptor(parent) {}

    int defaultZoneCalls = 0;
    int logDeniedCalls = 0;
    QString defaultZone = QStringLiteral("public");
    QString logDenied = QStringLiteral("all");

public slots:
    QString getDefaultZone()
    {
        ++defaultZoneCalls;
        return defaultZone;
    }

    QString getLogDenied()
    {
        ++logDeniedCalls;
        return logDenied;
    }
};

class MockFirewallDZoneAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.fedoraproject.FirewallD1.zone")

public:
    explicit MockFirewallDZoneAdaptor(QObject *parent) : QDBusAbstractAdaptor(parent) {}

    int icmpBlockCalls = 0;
    bool icmpBlocked = true;

public slots:
    bool queryIcmpBlock(const QString &, const QString &)
    {
        ++icmpBlockCalls;
        return icmpBlocked;
    }
};

class MockPerActionPolkitAuthority : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.PolicyKit1.Authority")

public:
    QSet<QString> allowedActions;
    QStringList checkedActions;
    QList<quint32> seenFlags;
    QString lastSubjectKind;
    QString lastSubjectName;

public slots:
    TestPolkitAuthResult CheckAuthorization(const TestPolkitSubject &subject,
                                            const QString &actionId,
                                            const QMap<QString, QString> &,
                                            quint32 flags,
                                            const QString &)
    {
        lastSubjectKind = subject.kind;
        lastSubjectName = subject.details.value(QStringLiteral("name")).toString();
        checkedActions.append(actionId);
        seenFlags.append(flags);
        const bool ok = allowedActions.contains(actionId);
        return TestPolkitAuthResult{ok, !ok, {}};
    }
};

void TestSystem::firewalldPolkitPrecheckAvoidsInteractivePrompt()
{
    if (!QDBusConnection::sessionBus().isConnected())
        QSKIP("session D-Bus is unavailable");

    qDBusRegisterMetaType<TestPolkitSubject>();
    qDBusRegisterMetaType<QMap<QString, QString>>();
    qDBusRegisterMetaType<TestPolkitAuthResult>();

    const QString fwdSvc =
        QStringLiteral("org.lerp.test.fwpolkit.fwd.p%1").arg(QCoreApplication::applicationPid());
    const QString pkSvc =
        QStringLiteral("org.lerp.test.fwpolkit.pk.p%1").arg(QCoreApplication::applicationPid());

    ScopedEnvVar envSecBus("LERP_SECURITY_BUS", "session");
    ScopedEnvVar envFwdSvc("LERP_FIREWALLD_SERVICE", fwdSvc.toUtf8());
    ScopedEnvVar envPkSvc("LERP_POLKIT_SERVICE", pkSvc.toUtf8());
    QTemporaryDir emptyEtc;
    QVERIFY(emptyEtc.isValid());
    ScopedEnvVar envEtc("LERP_ETC_ROOT", emptyEtc.path().toUtf8());

    struct ServerThread : QThread
    {
        QString connName;
        QString fwdSvc;
        QString pkSvc;
        QMutex readyMutex;
        QWaitCondition readyCond;
        bool initialized = false;
        bool ready = false;
        QObject *fwdObj = nullptr;
        MockFirewallDMainAdaptor *fwdMain = nullptr;
        MockFirewallDZoneAdaptor *fwdZone = nullptr;
        MockPerActionPolkitAuthority *polkit = nullptr;

        void run() override
        {
            QDBusConnection bus =
                QDBusConnection::connectToBus(QDBusConnection::SessionBus, connName);
            QObject localFwdObj;
            MockFirewallDMainAdaptor localFwdMain(&localFwdObj);
            MockFirewallDZoneAdaptor localFwdZone(&localFwdObj);
            MockPerActionPolkitAuthority localPolkit;
            fwdObj = &localFwdObj;
            fwdMain = &localFwdMain;
            fwdZone = &localFwdZone;
            polkit = &localPolkit;

            auto cleanup = qScopeGuard([&]() {
                if (bus.isConnected()) {
                    bus.unregisterObject(QStringLiteral("/org/fedoraproject/FirewallD1"));
                    bus.unregisterObject(QStringLiteral("/org/freedesktop/PolicyKit1/Authority"));
                    bus.unregisterService(fwdSvc);
                    bus.unregisterService(pkSvc);
                }
                fwdObj = nullptr;
                fwdMain = nullptr;
                fwdZone = nullptr;
                polkit = nullptr;
                bus = QDBusConnection(QString());
                QDBusConnection::disconnectFromBus(connName);
            });

            bool ok = bus.isConnected()
                && bus.registerService(fwdSvc)
                && bus.registerService(pkSvc)
                && bus.registerObject(QStringLiteral("/org/fedoraproject/FirewallD1"),
                                      &localFwdObj, QDBusConnection::ExportAdaptors)
                && bus.registerObject(QStringLiteral("/org/freedesktop/PolicyKit1/Authority"),
                                      &localPolkit, QDBusConnection::ExportAllSlots);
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

    ServerThread server;
    server.connName =
        QStringLiteral("lerp-fwpolkit-srv-p%1").arg(QCoreApplication::applicationPid());
    server.fwdSvc = fwdSvc;
    server.pkSvc = pkSvc;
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

    auto onServer = [&](auto fn) {
        QMetaObject::invokeMethod(server.polkit, std::move(fn), Qt::BlockingQueuedConnection);
    };

    FirewallBridge bridge;

    // 1. openSUSE default policy: FirewallD1.info allowed, FirewallD1.config.info requires auth_admin_keep.
    // Must never call getLogDenied or queryIcmpBlock, and must always pass flags=0 to polkit.
    onServer([&]() {
        server.polkit->allowedActions = {QStringLiteral("org.fedoraproject.FirewallD1.info")};
        server.polkit->checkedActions.clear();
        server.polkit->seenFlags.clear();
        server.fwdMain->defaultZoneCalls = 0;
        server.fwdMain->logDeniedCalls = 0;
        server.fwdZone->icmpBlockCalls = 0;
    });

    const QVariantMap openSuseStatus = bridge.firewallStatus();
    QCOMPARE(openSuseStatus.value(QStringLiteral("backend")).toString(), QStringLiteral("firewalld"));
    QCOMPARE(openSuseStatus.value(QStringLiteral("active")).toBool(), true);
    QCOMPARE(openSuseStatus.value(QStringLiteral("zone")).toString(), QStringLiteral("public"));
    QCOMPARE(openSuseStatus.value(QStringLiteral("logging")).toBool(), false);
    QCOMPARE(openSuseStatus.value(QStringLiteral("stealth")).toBool(), false);

    int zoneCalls = 0, logCalls = 0, icmpCalls = 0;
    QList<quint32> flags;
    QString subjKind, subjName;
    onServer([&]() {
        zoneCalls = server.fwdMain->defaultZoneCalls;
        logCalls = server.fwdMain->logDeniedCalls;
        icmpCalls = server.fwdZone->icmpBlockCalls;
        flags = server.polkit->seenFlags;
        subjKind = server.polkit->lastSubjectKind;
        subjName = server.polkit->lastSubjectName;
    });
    QCOMPARE(zoneCalls, 1);
    QCOMPARE(logCalls, 0);
    QCOMPARE(icmpCalls, 0);
    QCOMPARE(subjKind, QStringLiteral("system-bus-name"));
    QVERIFY(!subjName.isEmpty());
    QCOMPARE(flags.size(), 2);
    for (quint32 f : flags)
        QCOMPARE(f, 0U);

    // 2. Desktop policy where both info and config.info are allowed without auth: reads full details.
    onServer([&]() {
        server.polkit->allowedActions = {
            QStringLiteral("org.fedoraproject.FirewallD1.info"),
            QStringLiteral("org.fedoraproject.FirewallD1.config.info"),
        };
        server.polkit->seenFlags.clear();
        server.fwdMain->defaultZoneCalls = 0;
        server.fwdMain->logDeniedCalls = 0;
        server.fwdZone->icmpBlockCalls = 0;
    });

    const QVariantMap desktopStatus = bridge.firewallStatus();
    QCOMPARE(desktopStatus.value(QStringLiteral("backend")).toString(), QStringLiteral("firewalld"));
    QCOMPARE(desktopStatus.value(QStringLiteral("active")).toBool(), true);
    QCOMPARE(desktopStatus.value(QStringLiteral("zone")).toString(), QStringLiteral("public"));
    QCOMPARE(desktopStatus.value(QStringLiteral("logging")).toBool(), true);
    QCOMPARE(desktopStatus.value(QStringLiteral("loggingLevel")).toString(), QStringLiteral("all"));
    QCOMPARE(desktopStatus.value(QStringLiteral("stealth")).toBool(), true);

    onServer([&]() {
        zoneCalls = server.fwdMain->defaultZoneCalls;
        logCalls = server.fwdMain->logDeniedCalls;
        icmpCalls = server.fwdZone->icmpBlockCalls;
        flags = server.polkit->seenFlags;
    });
    QCOMPARE(zoneCalls, 1);
    QCOMPARE(logCalls, 1);
    QCOMPARE(icmpCalls, 1);
    for (quint32 f : flags)
        QCOMPARE(f, 0U);

    // 3. Strict server/remote policy where neither action is authorized: skips all firewalld calls.
    onServer([&]() {
        server.polkit->allowedActions.clear();
        server.fwdMain->defaultZoneCalls = 0;
        server.fwdMain->logDeniedCalls = 0;
        server.fwdZone->icmpBlockCalls = 0;
    });

    const QVariantMap strictStatus = bridge.firewallStatus();
    QCOMPARE(strictStatus.value(QStringLiteral("backend")).toString(), QStringLiteral("firewalld"));
    QCOMPARE(strictStatus.value(QStringLiteral("active")).toBool(), true);
    QCOMPARE(strictStatus.value(QStringLiteral("zone")).toString(), QString());

    onServer([&]() {
        zoneCalls = server.fwdMain->defaultZoneCalls;
        logCalls = server.fwdMain->logDeniedCalls;
        icmpCalls = server.fwdZone->icmpBlockCalls;
    });
    QCOMPARE(zoneCalls, 0);
    QCOMPARE(logCalls, 0);
    QCOMPARE(icmpCalls, 0);
}

QTEST_MAIN(TestSystem)
#include "tst_system_security.moc"
