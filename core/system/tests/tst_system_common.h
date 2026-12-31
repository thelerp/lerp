#pragma once
// Shared mocks and fixtures for the split tst_system_* binaries.
#include "A11yBridge.h"
#include "AccountsBridge.h"
#include "AsyncTask.h"
#include "AudioBridge.h"
#include "BluetoothBridge.h"
#include "FirewallBridge.h"
#include "Brightness.h"
#include "CapsLock.h"
#include "ClipboardBridge.h"
#include "GSettingsBridge.h"
#include "HyprlandRequest.h"
#include "ImeBridge.h"
#include "NetworkBridge.h"
#include "NetworkHelpers.h"
#include "PortalDialogs.h"
#include "PortalSettings.h"
#include "PowerBridge.h"
#include "PrintersBridge.h"
#include "ProcessInfo.h"
#include "RecorderBridge.h"
#include "SecurityBridge.h"
#include "ShortcutsBridge.h"
#include "SysHelper.h"
#include "SystemInfo.h"
#include "SystemInhibitor.h"
#include "SystemdBridge.h"
#include "UDisks2Bridge.h"
#include "UpdatesBridge.h"

#include <QDBusAbstractAdaptor>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusUnixFileDescriptor>
#include <QDBusVariant>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMutex>
#include <QNetworkInterface>
#include <QProcess>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QThreadPool>
#include <QWaitCondition>
#include <QtTest>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <linux/capability.h>
#include <linux/rfkill.h>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

#include <vector>

struct FakeSessionEntry
{
    QString id;
    quint32 uid = 0;
    QString user;
    QString seat;
    QDBusObjectPath path;
};
Q_DECLARE_METATYPE(FakeSessionEntry)
Q_DECLARE_METATYPE(QList<FakeSessionEntry>)

inline QDBusArgument &operator<<(QDBusArgument &arg, const FakeSessionEntry &e)
{
    arg.beginStructure();
    arg << e.id << e.uid << e.user << e.seat << e.path;
    arg.endStructure();
    return arg;
}

inline const QDBusArgument &operator>>(const QDBusArgument &arg, FakeSessionEntry &e)
{
    arg.beginStructure();
    arg >> e.id >> e.uid >> e.user >> e.seat >> e.path;
    arg.endStructure();
    return arg;
}

class FakeLogin1 : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.login1.Manager")

public:
    QString what;
    QString who;
    QString why;
    QString mode;
    bool failNext = false;
    bool denySleep = false;
    QList<FakeSessionEntry> sessions;

public slots:
    QList<FakeSessionEntry> ListSessions() const
    {
        return sessions;
    }

    QDBusUnixFileDescriptor Inhibit(const QString &what, const QString &who,
                                    const QString &why, const QString &mode)
    {
        this->what = what;
        this->who = who;
        this->why = why;
        this->mode = mode;
        if (denySleep && what.contains(QLatin1String("sleep"))) {
            sendErrorReply(QStringLiteral("org.freedesktop.DBus.Error.AccessDenied"),
                           QStringLiteral("Permission denied"));
            return {};
        }
        if (failNext) {
            sendErrorReply(QStringLiteral("org.freedesktop.login1.TestFailure"),
                           QStringLiteral("inhibit refused"));
            return {};
        }
        int fds[2];
        if (::pipe(fds) != 0) {
            sendErrorReply(QStringLiteral("org.freedesktop.login1.TestFailure"),
                           QStringLiteral("pipe failed"));
            return {};
        }
        ::close(fds[1]);
        return QDBusUnixFileDescriptor(fds[0]);
    }
};

class FakeLogin1Session : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.login1.Session")

public:
    QString subsystem;
    QString name;
    quint32 brightness = 0;
    bool called = false;
    bool failNext = false;

public slots:
    void SetBrightness(const QString &subsystem, const QString &name, quint32 brightness)
    {
        this->subsystem = subsystem;
        this->name = name;
        this->brightness = brightness;
        this->called = true;
        if (failNext) {
            sendErrorReply(QStringLiteral("org.freedesktop.DBus.Error.AccessDenied"),
                           QStringLiteral("brightness denied"));
        }
    }
};

class FakeHyprSocket : public QThread
{
    Q_OBJECT

public:
    QString path;
    QString reply = QStringLiteral("ok");
    QString command;
    QMutex mutex;

    void run() override
    {
        QLocalServer server;
        QLocalServer::removeServer(path);
        if (!server.listen(path))
            return;
        connect(&server, &QLocalServer::newConnection, &server, [&] {
            while (QLocalSocket *socket = server.nextPendingConnection()) {
                connect(socket, &QLocalSocket::readyRead, socket, [&, socket] {
                    QMutexLocker lock(&mutex);
                    command += QString::fromUtf8(socket->readAll());
                    socket->write(reply.toUtf8());
                    socket->flush();
                    socket->disconnectFromServer();
                });
            }
        });
        exec();
    }
};

class FakeFileChooserPortal : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.portal.FileChooser")

public:
    QString lastParent;
    QString lastTitle;
    QVariantMap lastOptions;
    uint nextResponse = 0;
    QStringList nextUris;
    bool failNext = false;
    bool hangNext = false;

public slots:
    QDBusObjectPath OpenFile(const QString &parentWindow, const QString &title,
                             const QVariantMap &options)
    {
        lastParent = parentWindow;
        lastTitle = title;
        lastOptions = options;
        if (failNext) {
            sendErrorReply(QStringLiteral("org.freedesktop.DBus.Error.Failed"),
                           QStringLiteral("portal open failed"));
            return {};
        }

        const QString token = options.value(QStringLiteral("handle_token")).toString();
        const QString reqPath = QStringLiteral("/org/freedesktop/portal/desktop/request/test/%1")
            .arg(token.isEmpty() ? QStringLiteral("default") : token);
        if (hangNext) {
            hangNext = false;
            return QDBusObjectPath(reqPath);
        }
        const uint resp = nextResponse;
        const QStringList uris = nextUris;

        QTimer::singleShot(20, this, [reqPath, resp, uris]() {
            QVariantMap results;
            if (!uris.isEmpty())
                results.insert(QStringLiteral("uris"), uris);
            QDBusMessage sig = QDBusMessage::createSignal(
                reqPath,
                QStringLiteral("org.freedesktop.portal.Request"),
                QStringLiteral("Response"));
            sig << resp << results;
            QDBusConnection::sessionBus().send(sig);
        });
        return QDBusObjectPath(reqPath);
    }
};

class MockTimedate1 : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.timedate1")

public:
    QStringList timezones = {
        QStringLiteral("America/New_York"),
        QStringLiteral("Etc/UTC"),
        QStringLiteral("Europe/Berlin"),
        QStringLiteral("UTC"),
    };
    int listCalls = 0;
    int setTimezoneCalls = 0;
    QString lastTimezone;
    bool lastTimezoneInteractive = false;
    bool lastTimezonePolkit = false;
    int setNtpCalls = 0;
    bool lastNtp = false;
    bool lastNtpInteractive = false;
    bool lastNtpPolkit = false;

public slots:
    QStringList ListTimezones()
    {
        ++listCalls;
        return timezones;
    }

    void SetTimezone(const QString &tz, bool interactive)
    {
        ++setTimezoneCalls;
        lastTimezone = tz;
        lastTimezoneInteractive = interactive;
        lastTimezonePolkit = message().isInteractiveAuthorizationAllowed();
    }

    void SetNTP(bool enabled, bool interactive)
    {
        ++setNtpCalls;
        lastNtp = enabled;
        lastNtpInteractive = interactive;
        lastNtpPolkit = message().isInteractiveAuthorizationAllowed();
    }
};

class MockHostname1 : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.hostname1")

public:
    int setStaticCalls = 0;
    QString lastStatic;
    bool lastStaticInteractive = false;
    bool lastStaticPolkit = false;
    int setPrettyCalls = 0;
    QString lastPretty;
    bool lastPrettyInteractive = false;
    bool lastPrettyPolkit = false;

public slots:
    void SetStaticHostname(const QString &name, bool interactive)
    {
        ++setStaticCalls;
        lastStatic = name;
        lastStaticInteractive = interactive;
        lastStaticPolkit = message().isInteractiveAuthorizationAllowed();
    }

    void SetPrettyHostname(const QString &name, bool interactive)
    {
        ++setPrettyCalls;
        lastPretty = name;
        lastPrettyInteractive = interactive;
        lastPrettyPolkit = message().isInteractiveAuthorizationAllowed();
    }
};

class MockLocale1 : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.locale1")

public:
    int setLocaleCalls = 0;
    QStringList lastLocales;
    bool lastInteractive = false;
    bool lastPolkit = false;

public slots:
    void SetLocale(const QStringList &locales, bool interactive)
    {
        ++setLocaleCalls;
        lastLocales = locales;
        lastInteractive = interactive;
        lastPolkit = message().isInteractiveAuthorizationAllowed();
    }
};

class MockSystemd1 : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.systemd1.Manager")

public:
    QString busConnectionName;
    QStringList callOrder;
    QList<bool> polkitFlags;
    QStringList enabledFiles;
    bool enableRuntime = true;
    bool enableForce = false;
    QString startedUnit;
    QString startMode;

public slots:
    void Subscribe() {}
    void Unsubscribe() {}

    void EnableUnitFiles(const QStringList &files, bool runtime, bool force)
    {
        callOrder.append(QStringLiteral("EnableUnitFiles"));
        polkitFlags.append(message().isInteractiveAuthorizationAllowed());
        enabledFiles = files;
        enableRuntime = runtime;
        enableForce = force;
    }

    void Reload()
    {
        callOrder.append(QStringLiteral("Reload"));
        polkitFlags.append(message().isInteractiveAuthorizationAllowed());
    }

    QDBusObjectPath StartUnit(const QString &name, const QString &mode)
    {
        callOrder.append(QStringLiteral("StartUnit"));
        polkitFlags.append(message().isInteractiveAuthorizationAllowed());
        startedUnit = name;
        startMode = mode;

        const QDBusObjectPath jobPath(QStringLiteral("/org/freedesktop/systemd1/job/42"));
        const QString connName = busConnectionName;
        QTimer::singleShot(10, this, [connName, jobPath, name]() {
            QDBusMessage sig = QDBusMessage::createSignal(
                QStringLiteral("/org/freedesktop/systemd1"),
                QStringLiteral("org.freedesktop.systemd1.Manager"),
                QStringLiteral("JobRemoved"));
            sig << static_cast<uint>(42) << QVariant::fromValue(jobPath) << name
                << QStringLiteral("done");
            QDBusConnection(connName).send(sig);
        });
        return jobPath;
    }
};

class MockAccounts : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Accounts")

public:
    QString userObjectPath = QStringLiteral("/org/freedesktop/Accounts/User2001");

    int createCalls = 0;
    QString createdUsername;
    QString createdFullName;
    int createdAccountType = -1;
    bool createPolkit = false;
    QString createSignature;

    int deleteCalls = 0;
    qint64 deletedUid = -1;
    bool deletedRemoveFiles = false;
    bool deletePolkit = false;
    QString deleteSignature;

    int findCalls = 0;
    qint64 lastFoundUid = -1;
    QString findSignature;

public slots:
    QList<QDBusObjectPath> ListCachedUsers() const
    {
        return {};
    }

    QDBusObjectPath CreateUser(const QString &username, const QString &fullName, int accountType)
    {
        ++createCalls;
        createdUsername = username;
        createdFullName = fullName;
        createdAccountType = accountType;
        createPolkit = message().isInteractiveAuthorizationAllowed();
        createSignature = message().signature();
        return QDBusObjectPath(userObjectPath);
    }

    void DeleteUser(qint64 uid, bool removeFiles)
    {
        ++deleteCalls;
        deletedUid = uid;
        deletedRemoveFiles = removeFiles;
        deletePolkit = message().isInteractiveAuthorizationAllowed();
        deleteSignature = message().signature();
    }

    QDBusObjectPath FindUserById(qint64 uid)
    {
        ++findCalls;
        lastFoundUid = uid;
        findSignature = message().signature();
        return QDBusObjectPath(userObjectPath);
    }
};

class MockAccountsUser : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Accounts.User")

public:
    int setRealNameCalls = 0;
    QString lastRealName;
    bool lastRealNamePolkit = false;
    QString lastRealNameSignature;

    int setAccountTypeCalls = 0;
    int lastAccountType = -1;
    bool lastAccountTypePolkit = false;
    QString lastAccountTypeSignature;

    int setIconFileCalls = 0;
    QString lastIconFile;
    bool lastIconFilePolkit = false;
    QString lastIconFileSignature;

public slots:
    void SetRealName(const QString &name)
    {
        ++setRealNameCalls;
        lastRealName = name;
        lastRealNamePolkit = message().isInteractiveAuthorizationAllowed();
        lastRealNameSignature = message().signature();
    }

    void SetAccountType(int accountType)
    {
        ++setAccountTypeCalls;
        lastAccountType = accountType;
        lastAccountTypePolkit = message().isInteractiveAuthorizationAllowed();
        lastAccountTypeSignature = message().signature();
    }

    void SetIconFile(const QString &filename)
    {
        ++setIconFileCalls;
        lastIconFile = filename;
        lastIconFilePolkit = message().isInteractiveAuthorizationAllowed();
        lastIconFileSignature = message().signature();
    }
};

class MockNmSettings : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.NetworkManager.Settings")

public:
    QList<QDBusObjectPath> connections;

public slots:
    QList<QDBusObjectPath> ListConnections() const
    {
        return connections;
    }
};

class MockNmConnection : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.NetworkManager.Settings.Connection")

public:
    QMap<QString, QVariantMap> initialSettings;
    QMap<QString, QVariantMap> updatedSettings;
    int update2Calls = 0;
    quint32 lastFlags = 0;
    bool lastPolkit = false;

public slots:
    QMap<QString, QMap<QString, QVariant>> GetSettings() const
    {
        return initialSettings;
    }

    QVariantMap Update2(const QMap<QString, QMap<QString, QVariant>> &settings, quint32 flags,
                        const QVariantMap &args)
    {
        Q_UNUSED(args)
        ++update2Calls;
        updatedSettings = settings;
        lastFlags = flags;
        lastPolkit = message().isInteractiveAuthorizationAllowed();
        return {};
    }
};

using TestUDisksInterfaceMap = QMap<QString, QVariantMap>;
using TestUDisksManagedObjectsMap = QMap<QDBusObjectPath, TestUDisksInterfaceMap>;
Q_DECLARE_METATYPE(TestUDisksInterfaceMap)
Q_DECLARE_METATYPE(TestUDisksManagedObjectsMap)

class MockUDisksObjectManager : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.DBus.ObjectManager")

public:
    TestUDisksManagedObjectsMap objects;
    int getCalls = 0;

public slots:
    TestUDisksManagedObjectsMap GetManagedObjects()
    {
        ++getCalls;
        return objects;
    }
};

class MockUDisksFilesystem : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.UDisks2.Filesystem")

public:
    QString mountPointResult = QStringLiteral("/run/media/test/MyUSB");
    int mountCalls = 0;
    QVariantMap lastMountOptions;
    bool lastMountPolkit = false;

    int unmountCalls = 0;
    QVariantMap lastUnmountOptions;
    bool lastUnmountPolkit = false;

public slots:
    QString Mount(const QVariantMap &options)
    {
        ++mountCalls;
        lastMountOptions = options;
        lastMountPolkit = message().isInteractiveAuthorizationAllowed();
        return mountPointResult;
    }

    void Unmount(const QVariantMap &options)
    {
        ++unmountCalls;
        lastUnmountOptions = options;
        lastUnmountPolkit = message().isInteractiveAuthorizationAllowed();
    }
};

class MockUDisksEncrypted : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.UDisks2.Encrypted")

public:
    QString cleartextPath = QStringLiteral("/org/freedesktop/UDisks2/block_devices/dm_0");
    int unlockCalls = 0;
    QString lastPassphrase;
    bool lastUnlockPolkit = false;

    int lockCalls = 0;
    bool lastLockPolkit = false;

public slots:
    QDBusObjectPath Unlock(const QString &passphrase, const QVariantMap &options)
    {
        Q_UNUSED(options)
        ++unlockCalls;
        lastPassphrase = passphrase;
        lastUnlockPolkit = message().isInteractiveAuthorizationAllowed();
        return QDBusObjectPath(cleartextPath);
    }

    void Lock(const QVariantMap &options)
    {
        Q_UNUSED(options)
        ++lockCalls;
        lastLockPolkit = message().isInteractiveAuthorizationAllowed();
    }
};

class MockUDisksDrive : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.UDisks2.Drive")

public:
    int ejectCalls = 0;
    bool lastEjectPolkit = false;

    int powerOffCalls = 0;
    bool lastPowerOffPolkit = false;

public slots:
    void Eject(const QVariantMap &options)
    {
        Q_UNUSED(options)
        ++ejectCalls;
        lastEjectPolkit = message().isInteractiveAuthorizationAllowed();
    }

    void PowerOff(const QVariantMap &options)
    {
        Q_UNUSED(options)
        ++powerOffCalls;
        lastPowerOffPolkit = message().isInteractiveAuthorizationAllowed();
    }
};

class MockNmManager : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.NetworkManager")

public:
    QList<QDBusObjectPath> devices;
    QMap<QString, QString> permissions{
        {QStringLiteral("org.freedesktop.NetworkManager.settings.modify.system"), QStringLiteral("yes")},
        {QStringLiteral("org.freedesktop.NetworkManager.settings.modify.own"), QStringLiteral("yes")},
    };
    int addAndActivateCalls = 0;
    QMap<QString, QVariantMap> lastAddedSettings;
    QString lastDevicePath;
    QString lastSpecificObject;
    bool lastAddAndActivatePolkit = false;

public slots:
    QList<QDBusObjectPath> GetDevices() const
    {
        return devices;
    }

    QMap<QString, QString> GetPermissions() const
    {
        return permissions;
    }

    QDBusObjectPath AddAndActivateConnection(const QMap<QString, QMap<QString, QVariant>> &settings,
                                             const QDBusObjectPath &device,
                                             const QDBusObjectPath &specificObject)
    {
        ++addAndActivateCalls;
        lastAddedSettings = settings;
        lastDevicePath = device.path();
        lastSpecificObject = specificObject.path();
        lastAddAndActivatePolkit = message().isInteractiveAuthorizationAllowed();
        return QDBusObjectPath(QStringLiteral("/org/freedesktop/NetworkManager/ActiveConnection/9"));
    }
};

class MockNmWifiDevice : public QObject, protected QDBusContext
{
    Q_OBJECT

public:
    quint32 deviceType = 2u;
    QString iface = QStringLiteral("wlan0");
    QString hwAddress = QStringLiteral("AA:BB:CC:DD:EE:01");
    bool autoconnect = true;
    quint32 state = 100u;
    QDBusObjectPath activeConnection = QDBusObjectPath(QStringLiteral("/"));

    QString permHwAddress = QStringLiteral("AA:BB:CC:DD:EE:01");
    quint32 bitrate = 866000u;
    QDBusObjectPath activeAccessPoint = QDBusObjectPath(QStringLiteral("/"));
    QList<QDBusObjectPath> accessPoints;

    int scanCalls = 0;
    bool lastScanPolkit = false;
    QVariantMap lastScanOptions;
    QString scanErrorName;
    QString scanErrorMessage;

    bool currentCallPolkit() const
    {
        return message().isInteractiveAuthorizationAllowed();
    }

    void replyScanError(const QString &name, const QString &msg) const
    {
        sendErrorReply(name, msg);
    }
};

class MockNmDeviceAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.NetworkManager.Device")
    Q_PROPERTY(quint32 DeviceType READ deviceType)
    Q_PROPERTY(QString Interface READ interface)
    Q_PROPERTY(QString HwAddress READ hwAddress)
    Q_PROPERTY(bool Autoconnect READ autoconnect)
    Q_PROPERTY(quint32 State READ state)
    Q_PROPERTY(QDBusObjectPath ActiveConnection READ activeConnection)

public:
    explicit MockNmDeviceAdaptor(MockNmWifiDevice *parent)
        : QDBusAbstractAdaptor(parent)
        , m_dev(parent)
    {
    }

    quint32 deviceType() const { return m_dev->deviceType; }
    QString interface() const { return m_dev->iface; }
    QString hwAddress() const { return m_dev->hwAddress; }
    bool autoconnect() const { return m_dev->autoconnect; }
    quint32 state() const { return m_dev->state; }
    QDBusObjectPath activeConnection() const { return m_dev->activeConnection; }

private:
    MockNmWifiDevice *m_dev = nullptr;
};

class MockNmWirelessAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.NetworkManager.Device.Wireless")
    Q_PROPERTY(QString PermHwAddress READ permHwAddress)
    Q_PROPERTY(quint32 Bitrate READ bitrate)
    Q_PROPERTY(QDBusObjectPath ActiveAccessPoint READ activeAccessPoint)

public:
    explicit MockNmWirelessAdaptor(MockNmWifiDevice *parent)
        : QDBusAbstractAdaptor(parent)
        , m_dev(parent)
    {
    }

    QString permHwAddress() const { return m_dev->permHwAddress; }
    quint32 bitrate() const { return m_dev->bitrate; }
    QDBusObjectPath activeAccessPoint() const { return m_dev->activeAccessPoint; }

public slots:
    QList<QDBusObjectPath> GetAllAccessPoints() const
    {
        return m_dev->accessPoints;
    }

    void RequestScan(const QVariantMap &options)
    {
        ++m_dev->scanCalls;
        m_dev->lastScanOptions = options;
        m_dev->lastScanPolkit = m_dev->currentCallPolkit();
        if (!m_dev->scanErrorName.isEmpty())
            m_dev->replyScanError(m_dev->scanErrorName, m_dev->scanErrorMessage);
    }

private:
    MockNmWifiDevice *m_dev = nullptr;
};

class MockNmAccessPoint : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.NetworkManager.AccessPoint")
    Q_PROPERTY(QByteArray Ssid READ ssid)
    Q_PROPERTY(uchar Strength READ strength)
    Q_PROPERTY(quint32 Flags READ flags)
    Q_PROPERTY(quint32 WpaFlags READ wpaFlags)
    Q_PROPERTY(quint32 RsnFlags READ rsnFlags)
    Q_PROPERTY(QString HwAddress READ hwAddress)
    Q_PROPERTY(quint32 Frequency READ frequency)

public:
    QByteArray apSsid;
    uchar apStrength = 0;
    quint32 apFlags = 0;
    quint32 apWpaFlags = 0;
    quint32 apRsnFlags = 0;
    QString apHwAddress;
    quint32 apFrequency = 2412;

    QByteArray ssid() const { return apSsid; }
    uchar strength() const { return apStrength; }
    quint32 flags() const { return apFlags; }
    quint32 wpaFlags() const { return apWpaFlags; }
    quint32 rsnFlags() const { return apRsnFlags; }
    QString hwAddress() const { return apHwAddress; }
    quint32 frequency() const { return apFrequency; }
};

class MockFcitxController : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.fcitx.Fcitx.Controller1")

public:
    QString currentIm = QStringLiteral("keyboard-us");
    int currentCalls = 0;
    int toggleCalls = 0;
    int setCalls = 0;
    QString lastSetIm;

public slots:
    QString CurrentInputMethod()
    {
        ++currentCalls;
        return currentIm;
    }

    void Toggle()
    {
        ++toggleCalls;
        currentIm = (currentIm == QLatin1String("keyboard-us"))
            ? QStringLiteral("mozc")
            : QStringLiteral("keyboard-us");
    }

    void SetCurrentIM(const QString &im)
    {
        ++setCalls;
        lastSetIm = im;
        currentIm = im;
    }
};

using TestPermissionMap = QMap<QString, QStringList>;
Q_DECLARE_METATYPE(TestPermissionMap)

class MockPermissionStore : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.impl.portal.PermissionStore")

public:
    QMap<QString, QMap<QString, TestPermissionMap>> store;
    int listCalls = 0;
    int lookupCalls = 0;
    int deleteCalls = 0;
    QString lastDeletedTable;
    QString lastDeletedId;
    QString lastDeletedApp;

public slots:
    QStringList List(const QString &table)
    {
        ++listCalls;
        return store.value(table).keys();
    }

    TestPermissionMap Lookup(const QString &table, const QString &id, QDBusVariant &data)
    {
        ++lookupCalls;
        data = QDBusVariant(QVariant(QString()));
        return store.value(table).value(id);
    }

    void DeletePermission(const QString &table, const QString &id, const QString &app)
    {
        ++deleteCalls;
        lastDeletedTable = table;
        lastDeletedId = id;
        lastDeletedApp = app;
        if (store.contains(table) && store[table].contains(id)) {
            store[table][id].remove(app);
            if (store[table][id].isEmpty())
                store[table].remove(id);
        }
    }
};

using TestPowerProfileList = QList<QVariantMap>;
Q_DECLARE_METATYPE(TestPowerProfileList)

class MockPowerProfiles : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.UPower.PowerProfiles")
    Q_PROPERTY(QString ActiveProfile READ activeProfile WRITE setActiveProfile)
    Q_PROPERTY(TestPowerProfileList Profiles READ profiles)

public:
    QString currentProfile = QStringLiteral("balanced");
    TestPowerProfileList availableProfiles = {
        QVariantMap{{QStringLiteral("Profile"), QStringLiteral("power-saver")},
                    {QStringLiteral("Driver"), QStringLiteral("platform_profile")}},
        QVariantMap{{QStringLiteral("Profile"), QStringLiteral("balanced")},
                    {QStringLiteral("Driver"), QStringLiteral("platform_profile")}},
        QVariantMap{{QStringLiteral("Profile"), QStringLiteral("performance")},
                    {QStringLiteral("Driver"), QStringLiteral("platform_profile")}},
    };
    int setCalls = 0;
    QString lastSetProfile;
    bool lastSetPolkit = false;
    bool lastSetCalledFromDBus = false;

    QString activeProfile() const { return currentProfile; }
    void setActiveProfile(const QString &profile)
    {
        ++setCalls;
        lastSetProfile = profile;
        lastSetCalledFromDBus = calledFromDBus();
        if (lastSetCalledFromDBus)
            lastSetPolkit = message().isInteractiveAuthorizationAllowed();
        currentProfile = profile;
    }

    TestPowerProfileList profiles() const { return availableProfiles; }
};

struct TestUPowerHistoryItem
{
    quint32 ts = 0;
    double pct = 0.0;
    quint32 state = 0;
};
Q_DECLARE_METATYPE(TestUPowerHistoryItem)
Q_DECLARE_METATYPE(QList<TestUPowerHistoryItem>)

inline QDBusArgument &operator<<(QDBusArgument &arg, const TestUPowerHistoryItem &item)
{
    arg.beginStructure();
    arg << item.ts << item.pct << item.state;
    arg.endStructure();
    return arg;
}

inline const QDBusArgument &operator>>(const QDBusArgument &arg, TestUPowerHistoryItem &item)
{
    arg.beginStructure();
    arg >> item.ts >> item.pct >> item.state;
    arg.endStructure();
    return arg;
}

class MockUPowerDevice : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.UPower.Device")
    Q_PROPERTY(bool ChargeThresholdSupported READ chargeThresholdSupported)
    Q_PROPERTY(bool ChargeThresholdEnabled READ chargeThresholdEnabled)
    Q_PROPERTY(quint32 ChargeStartThreshold READ chargeStartThreshold)
    Q_PROPERTY(quint32 ChargeEndThreshold READ chargeEndThreshold)

public:
    QList<TestUPowerHistoryItem> historyItems;
    int getHistoryCalls = 0;
    QString lastType;
    quint32 lastTimespan = 0;
    quint32 lastResolution = 0;

    bool thresholdSupported = true;
    bool thresholdEnabled = false;
    quint32 startThreshold = 75U;
    quint32 endThreshold = 80U;
    int enableThresholdCalls = 0;
    bool lastEnableThreshold = false;
    bool lastEnableThresholdPolkit = false;

    bool chargeThresholdSupported() const { return thresholdSupported; }
    bool chargeThresholdEnabled() const { return thresholdEnabled; }
    quint32 chargeStartThreshold() const { return startThreshold; }
    quint32 chargeEndThreshold() const { return endThreshold; }

public slots:
    QList<TestUPowerHistoryItem> GetHistory(const QString &type,
                                            quint32 timespan,
                                            quint32 resolution)
    {
        ++getHistoryCalls;
        lastType = type;
        lastTimespan = timespan;
        lastResolution = resolution;
        return historyItems;
    }

    void EnableChargeThreshold(bool enabled)
    {
        ++enableThresholdCalls;
        lastEnableThreshold = enabled;
        if (calledFromDBus())
            lastEnableThresholdPolkit = message().isInteractiveAuthorizationAllowed();
        thresholdEnabled = enabled;
    }
};

class MockA11yHyprServer : public QThread
{
    Q_OBJECT

public:
    QString path;
    QHash<QString, QByteArray> replies;
    QByteArray defaultReply = QByteArrayLiteral("ok");
    QStringList receivedCommands;
    QMutex mutex;

    QMutex readyMutex;
    QWaitCondition readyCond;
    bool initialized = false;
    bool ready = false;

    void run() override
    {
        QLocalServer server;
        QLocalServer::removeServer(path);
        const bool ok = server.listen(path);

        if (ok) {
            connect(&server, &QLocalServer::newConnection, &server, [&]() {
                while (QLocalSocket *socket = server.nextPendingConnection()) {
                    connect(socket, &QLocalSocket::readyRead, socket, [&, socket]() {
                        const QString cmd = QString::fromUtf8(socket->readAll());
                        QByteArray resp;
                        {
                            QMutexLocker lock(&mutex);
                            receivedCommands.append(cmd);
                            resp = replies.value(cmd, defaultReply);
                        }
                        socket->write(resp);
                        socket->flush();
                        socket->disconnectFromServer();
                    });
                    connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
                }
            });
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

class MockSsipServer : public QThread
{
    Q_OBJECT

public:
    QString path;
    QStringList receivedCommands;
    QList<QByteArray> receivedData;
    QMutex mutex;

    QMutex readyMutex;
    QWaitCondition readyCond;
    bool initialized = false;
    bool ready = false;

    void run() override
    {
        QLocalServer server;
        QLocalServer::removeServer(path);
        const bool ok = server.listen(path);

        if (ok) {
            connect(&server, &QLocalServer::newConnection, &server, [&]() {
                while (QLocalSocket *socket = server.nextPendingConnection()) {
                    struct ConnState
                    {
                        QByteArray buffer;
                        bool inDataMode = false;
                        QByteArray dataAccum;
                    };
                    auto state = std::make_shared<ConnState>();
                    connect(socket, &QLocalSocket::readyRead, socket, [&, socket, state]() {
                        state->buffer.append(socket->readAll());
                        while (true) {
                            const qsizetype nl = state->buffer.indexOf('\n');
                            if (nl < 0)
                                break;
                            QByteArray line = state->buffer.left(nl);
                            state->buffer.remove(0, nl + 1);
                            if (line.endsWith('\r'))
                                line.chop(1);

                            if (state->inDataMode) {
                                if (line == ".") {
                                    {
                                        QMutexLocker lock(&mutex);
                                        receivedData.append(state->dataAccum);
                                    }
                                    state->dataAccum.clear();
                                    state->inDataMode = false;
                                    socket->write("225 OK\r\n");
                                    socket->flush();
                                } else {
                                    if (!state->dataAccum.isEmpty())
                                        state->dataAccum.append("\r\n");
                                    state->dataAccum.append(line);
                                }
                                continue;
                            }

                            {
                                QMutexLocker lock(&mutex);
                                receivedCommands.append(QString::fromUtf8(line));
                            }

                            if (line.startsWith("SET SELF CLIENT_NAME ")) {
                                socket->write("208 OK\r\n");
                            } else if (line == "LIST SYNTHESIS_VOICES") {
                                socket->write("249-en-us\ten\tnone\r\n"
                                              "249-en-gb\ten\tnone\r\n"
                                              "249 OK\r\n");
                            } else if (line.startsWith("SET SELF RATE ")) {
                                socket->write("203 OK\r\n");
                            } else if (line.startsWith("SET SELF SYNTHESIS_VOICE ")) {
                                socket->write("209 OK\r\n");
                            } else if (line == "SPEAK") {
                                state->inDataMode = true;
                                state->dataAccum.clear();
                                socket->write("230 OK\r\n");
                            } else if (line == "QUIT") {
                                socket->write("231 OK\r\n");
                            } else {
                                socket->write("300 ERR UNKNOWN\r\n");
                            }
                            socket->flush();
                        }
                    });
                    connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
                }
            });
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

struct TestPolkitSubject
{
    QString kind;
    QVariantMap details;
};
Q_DECLARE_METATYPE(TestPolkitSubject)

struct TestPolkitAuthResult
{
    bool isAuthorized = false;
    bool isChallenge = false;
    QMap<QString, QString> details;
};
Q_DECLARE_METATYPE(TestPolkitAuthResult)

inline QDBusArgument &operator<<(QDBusArgument &arg, const TestPolkitSubject &subject)
{
    arg.beginStructure();
    arg << subject.kind << subject.details;
    arg.endStructure();
    return arg;
}

inline const QDBusArgument &operator>>(const QDBusArgument &arg, TestPolkitSubject &subject)
{
    arg.beginStructure();
    arg >> subject.kind >> subject.details;
    arg.endStructure();
    return arg;
}

inline QDBusArgument &operator<<(QDBusArgument &arg, const TestPolkitAuthResult &result)
{
    arg.beginStructure();
    arg << result.isAuthorized << result.isChallenge << result.details;
    arg.endStructure();
    return arg;
}

inline const QDBusArgument &operator>>(const QDBusArgument &arg, TestPolkitAuthResult &result)
{
    arg.beginStructure();
    arg >> result.isAuthorized >> result.isChallenge >> result.details;
    arg.endStructure();
    return arg;
}

class MockPolkitAuthority : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.PolicyKit1.Authority")

public:
    bool authorizeNext = false;
    int callCount = 0;
    QString lastActionId;
    QString lastSubjectKind;
    QString lastCallerName;
    quint32 lastFlags = 0;

public slots:
    TestPolkitAuthResult CheckAuthorization(const TestPolkitSubject &subject,
                                            const QString &actionId,
                                            const QMap<QString, QString> &details,
                                            quint32 flags,
                                            const QString &cancellationId)
    {
        Q_UNUSED(details)
        Q_UNUSED(cancellationId)
        ++callCount;
        lastActionId = actionId;
        lastSubjectKind = subject.kind;
        lastCallerName = subject.details.value(QStringLiteral("name")).toString();
        lastFlags = flags;
        return TestPolkitAuthResult{authorizeNext, false, {}};
    }
};

class MockSysHelper : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.lerp.SysHelper")

public:
    bool denyNext = false;
    int chargeThresholdCalls = 0;
    QString lastBatteryName;
    uint lastLimitPercent = 0;
    int ufwEnabledCalls = 0;
    bool lastUfwEnabled = false;
    int ufwOptionsCalls = 0;
    bool lastBlockAll = false;
    bool lastStealth = false;
    bool lastLogging = false;
    bool lastPolkit = false;

public slots:
    Q_SCRIPTABLE void SetChargeThreshold(const QString &batteryName, uint limitPercent)
    {
        ++chargeThresholdCalls;
        lastBatteryName = batteryName;
        lastLimitPercent = limitPercent;
        if (calledFromDBus())
            lastPolkit = message().isInteractiveAuthorizationAllowed();
        if (denyNext) {
            sendErrorReply(QStringLiteral("org.freedesktop.DBus.Error.AccessDenied"),
                           QStringLiteral("Not authorized."));
        }
    }

    Q_SCRIPTABLE void SetUfwEnabled(bool enabled)
    {
        ++ufwEnabledCalls;
        lastUfwEnabled = enabled;
        if (calledFromDBus())
            lastPolkit = message().isInteractiveAuthorizationAllowed();
        if (denyNext) {
            sendErrorReply(QStringLiteral("org.freedesktop.DBus.Error.AccessDenied"),
                           QStringLiteral("Not authorized."));
        }
    }

    Q_SCRIPTABLE void SetUfwOptions(bool blockAll, bool stealth, bool logging)
    {
        ++ufwOptionsCalls;
        lastBlockAll = blockAll;
        lastStealth = stealth;
        lastLogging = logging;
        if (calledFromDBus())
            lastPolkit = message().isInteractiveAuthorizationAllowed();
        if (denyNext) {
            sendErrorReply(QStringLiteral("org.freedesktop.DBus.Error.AccessDenied"),
                           QStringLiteral("Not authorized."));
        }
    }
};

class MockRichNmManager : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.NetworkManager")
    Q_PROPERTY(QList<QDBusObjectPath> ActiveConnections READ activeConnections)

public:
    QList<QDBusObjectPath> devices;
    QList<QDBusObjectPath> activeCons;

    QList<QDBusObjectPath> activeConnections() const { return activeCons; }

public slots:
    QList<QDBusObjectPath> GetDevices() const { return devices; }
};

class MockRichAccounts : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Accounts")

public:
    QList<QDBusObjectPath> cachedUsers;

public slots:
    QList<QDBusObjectPath> ListCachedUsers() const { return cachedUsers; }
};

class MockRichAccountsUser : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Accounts.User")
    Q_PROPERTY(QString UserName READ userName)
    Q_PROPERTY(quint64 Uid READ uid)
    Q_PROPERTY(bool SystemAccount READ systemAccount)
    Q_PROPERTY(int AccountType READ accountType)
    Q_PROPERTY(QString RealName READ realName)
    Q_PROPERTY(QString HomeDirectory READ homeDirectory)
    Q_PROPERTY(QString Shell READ shell)
    Q_PROPERTY(QString IconFile READ iconFile)
    Q_PROPERTY(bool Locked READ locked)
    Q_PROPERTY(bool AutomaticLogin READ automaticLogin)

public:
    QString propUserName;
    quint64 propUid = 1000;
    bool propSystemAccount = false;
    int propAccountType = 0;
    QString propRealName;
    QString propHomeDirectory;
    QString propShell = QStringLiteral("/bin/bash");
    QString propIconFile;
    bool propLocked = false;
    bool propAutomaticLogin = false;

    QString userName() const { return propUserName; }
    quint64 uid() const { return propUid; }
    bool systemAccount() const { return propSystemAccount; }
    int accountType() const { return propAccountType; }
    QString realName() const { return propRealName; }
    QString homeDirectory() const { return propHomeDirectory; }
    QString shell() const { return propShell; }
    QString iconFile() const { return propIconFile; }
    bool locked() const { return propLocked; }
    bool automaticLogin() const { return propAutomaticLogin; }
};

class MockRichSystemd : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.systemd1.Manager")

public:
    QString unitFileState = QStringLiteral("enabled");
    QDBusObjectPath unitPath = QDBusObjectPath(QStringLiteral("/org/freedesktop/systemd1/unit/sshd_2eservice"));

public slots:
    void Subscribe() {}
    void Unsubscribe() {}

    QString GetUnitFileState(const QString &unit) const
    {
        Q_UNUSED(unit)
        return unitFileState;
    }

    QDBusObjectPath LoadUnit(const QString &unit) const
    {
        Q_UNUSED(unit)
        return unitPath;
    }
};

class MockRichSystemdUnit : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.systemd1.Unit")
    Q_PROPERTY(QString LoadState READ loadState)
    Q_PROPERTY(QString ActiveState READ activeState)
    Q_PROPERTY(QString SubState READ subState)
    Q_PROPERTY(QString UnitFileState READ unitFileState)

public:
    QString propLoadState = QStringLiteral("loaded");
    QString propActiveState = QStringLiteral("active");
    QString propSubState = QStringLiteral("running");
    QString propUnitFileState = QStringLiteral("enabled");

    QString loadState() const { return propLoadState; }
    QString activeState() const { return propActiveState; }
    QString subState() const { return propSubState; }
    QString unitFileState() const { return propUnitFileState; }
};

class MockSignalEmitter : public QObject
{
    Q_OBJECT
};




inline void writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(data);
}



namespace {

class ScopedBacklightRoot
{
public:
    explicit ScopedBacklightRoot(const QString &root)
    {
        qputenv("LERP_BACKLIGHT_ROOT", root.toUtf8());
    }

    ~ScopedBacklightRoot()
    {
        qunsetenv("LERP_BACKLIGHT_ROOT");
    }

    ScopedBacklightRoot(const ScopedBacklightRoot &) = delete;
    ScopedBacklightRoot &operator=(const ScopedBacklightRoot &) = delete;
};

bool writeBytes(const QString &path, const QByteArray &data)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return file.write(data) == data.size();
}

bool makeDevice(const QString &root, const QString &name)
{
    return QDir().mkpath(root + QLatin1Char('/') + name);
}

bool writeAttribute(const QString &root, const QString &name,
                    const QString &attribute, const QByteArray &data)
{
    return writeBytes(root + QLatin1Char('/') + name + QLatin1Char('/') + attribute, data);
}

struct FileSnapshot
{
    QByteArray contents;
    qint64 size = 0;
    qint64 modifiedSeconds = 0;
    qint64 modifiedNanoseconds = 0;
    quint64 inode = 0;
};

bool snapshotFile(const QString &path, FileSnapshot *snapshot)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    snapshot->contents = file.readAll();
    file.close();

    struct stat info = {};
    const QByteArray nativePath = QFile::encodeName(path);
    if (::stat(nativePath.constData(), &info) != 0)
        return false;

    snapshot->size = static_cast<qint64>(info.st_size);
    snapshot->modifiedSeconds = static_cast<qint64>(info.st_mtim.tv_sec);
    snapshot->modifiedNanoseconds = static_cast<qint64>(info.st_mtim.tv_nsec);
    snapshot->inode = static_cast<quint64>(info.st_ino);
    return true;
}

} // namespace

















namespace {

struct LogindFixture
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    FakeLogin1 fake;
    FakeLogin1Session fakeSession;
    bool object = false;
    bool sessionObject = false;
    bool service = false;

    LogindFixture()
    {
        if (!bus.isConnected())
            return;
        object = bus.registerObject(QStringLiteral("/org/freedesktop/login1"), &fake,
                                    QDBusConnection::ExportAllSlots);
        sessionObject = bus.registerObject(QStringLiteral("/org/freedesktop/login1/session/auto"),
                                           &fakeSession, QDBusConnection::ExportAllSlots);
        service = object && sessionObject
            && bus.registerService(QStringLiteral("org.freedesktop.login1"));
        qputenv("LERP_LOGIND_BUS", "session");
    }

    ~LogindFixture()
    {
        if (service)
            bus.unregisterService(QStringLiteral("org.freedesktop.login1"));
        if (sessionObject)
            bus.unregisterObject(QStringLiteral("/org/freedesktop/login1/session/auto"));
        if (object)
            bus.unregisterObject(QStringLiteral("/org/freedesktop/login1"));
        qunsetenv("LERP_LOGIND_BUS");
    }

    bool ready() const { return service; }
};

} // namespace














namespace {

class ScopedEnvVar
{
public:
    ScopedEnvVar(const char *name, const QByteArray &value)
        : m_name(name)
        , m_hadOld(qEnvironmentVariableIsSet(name))
        , m_old(qgetenv(name))
    {
        qputenv(m_name, value);
    }

    ~ScopedEnvVar()
    {
        if (m_hadOld)
            qputenv(m_name, m_old);
        else
            qunsetenv(m_name);
    }

private:
    const char *m_name;
    bool m_hadOld;
    QByteArray m_old;
};

QString readTextFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll());
}

} // namespace
