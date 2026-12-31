#include "SecurityBridge.h"
#include "SecurityInternal.h"
#include "DBusHelpers.h"
#include "PosixHelpers.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QMap>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <optional>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>


using namespace SecurityInternal;

using SecurityInterfaceMap = QMap<QString, QVariantMap>;
using SecurityManagedObjectsMap = QMap<QDBusObjectPath, SecurityInterfaceMap>;
using SecurityPermissionMap = QMap<QString, QStringList>;

namespace {

constexpr int kMaxPamScanDepth = 2;
constexpr qsizetype kMaxPamFileBytes = 1024 * 1024;
constexpr qsizetype kMaxDocumentPortalLookups = 100;


constexpr auto kPermissionStoreService = "org.freedesktop.impl.portal.PermissionStore";
constexpr auto kPermissionStorePath = "/org/freedesktop/impl/portal/PermissionStore";
constexpr auto kPermissionStoreInterface = "org.freedesktop.impl.portal.PermissionStore";

constexpr auto kUDisksService = "org.freedesktop.UDisks2";
constexpr auto kUDisksPath = "/org/freedesktop/UDisks2";
constexpr auto kUDisksBlockInterface = "org.freedesktop.UDisks2.Block";

constexpr auto kAccountsService = "org.freedesktop.Accounts";
constexpr auto kAccountsPath = "/org/freedesktop/Accounts";
constexpr auto kAccountsInterface = "org.freedesktop.Accounts";
constexpr auto kAccountsUserInterface = "org.freedesktop.Accounts.User";

constexpr auto kFprintService = "net.reactivated.Fprint";
constexpr auto kFprintManagerPath = "/net/reactivated/Fprint/Manager";
constexpr auto kFprintManagerInterface = "net.reactivated.Fprint.Manager";
constexpr auto kFprintDeviceInterface = "net.reactivated.Fprint.Device";




void ensureMetaTypesRegistered()
{
    static std::once_flag once;
    std::call_once(once, []() {
        qDBusRegisterMetaType<SecurityInterfaceMap>();
        qDBusRegisterMetaType<SecurityManagedObjectsMap>();
        qDBusRegisterMetaType<SecurityPermissionMap>();
    });
}

QString permissionStoreServiceName()
{
    const QString override = qEnvironmentVariable("LERP_PERMISSION_STORE_SERVICE").trimmed();
    return override.isEmpty() ? QString::fromLatin1(kPermissionStoreService) : override;
}

QString currentUserName()
{
    if (const struct passwd *pw = ::getpwuid(::geteuid())) {
        if (pw->pw_name && pw->pw_name[0] != '\0')
            return QString::fromLocal8Bit(pw->pw_name);
    }
    return qEnvironmentVariable("USER");
}

QStringList extractObjectPathList(const QVariant &raw)
{
    QStringList out;
    const QVariant unwrapped = lerp::core::dbus::unwrapVariant(raw);
    if (unwrapped.userType() == qMetaTypeId<QList<QDBusObjectPath>>()) {
        for (const QDBusObjectPath &p : unwrapped.value<QList<QDBusObjectPath>>()) {
            if (!p.path().isEmpty())
                out.append(p.path());
        }
        return out;
    }
    if (unwrapped.userType() == qMetaTypeId<QDBusArgument>()) {
        const QDBusArgument arg = unwrapped.value<QDBusArgument>();
        if (arg.currentType() == QDBusArgument::ArrayType) {
            arg.beginArray();
            while (!arg.atEnd()) {
                QDBusObjectPath p;
                arg >> p;
                if (!p.path().isEmpty())
                    out.append(p.path());
            }
            arg.endArray();
        }
        return out;
    }
    if (unwrapped.typeId() == QMetaType::QStringList)
        return unwrapped.toStringList();
    return out;
}

QByteArray extractByteArray(const QVariant &value)
{
    const QVariant unwrapped = lerp::core::dbus::unwrapVariant(value);
    if (unwrapped.typeId() == QMetaType::QByteArray)
        return unwrapped.toByteArray();
    if (unwrapped.userType() == qMetaTypeId<QDBusArgument>()) {
        const QDBusArgument arg = unwrapped.value<QDBusArgument>();
        if (arg.currentSignature() == QLatin1String("ay")) {
            QByteArray bytes;
            arg >> bytes;
            return bytes;
        }
    }
    if (unwrapped.typeId() == QMetaType::QString)
        return unwrapped.toString().toUtf8();
    return {};
}

QString decodeCStringBytes(const QByteArray &raw)
{
    if (raw.isEmpty())
        return {};
    const qsizetype nulIdx = raw.indexOf('\0');
    const QByteArray trimmed = nulIdx >= 0 ? raw.left(nulIdx) : raw;
    return QString::fromUtf8(trimmed);
}

SecurityPermissionMap demarshalPermissionMap(const QVariant &raw)
{
    SecurityPermissionMap out;
    const QVariant unwrapped = lerp::core::dbus::unwrapVariant(raw);
    if (unwrapped.userType() == qMetaTypeId<SecurityPermissionMap>())
        return unwrapped.value<SecurityPermissionMap>();
    if (unwrapped.userType() == qMetaTypeId<QDBusArgument>()) {
        const QDBusArgument arg = unwrapped.value<QDBusArgument>();
        if (arg.currentType() == QDBusArgument::MapType) {
            arg.beginMap();
            while (!arg.atEnd()) {
                QString appId;
                QStringList perms;
                arg.beginMapEntry();
                arg >> appId >> perms;
                arg.endMapEntry();
                if (!appId.isEmpty())
                    out.insert(appId, perms);
            }
            arg.endMap();
        }
        return out;
    }
    if (unwrapped.canConvert<QVariantMap>()) {
        const QVariantMap map = unwrapped.toMap();
        for (auto it = map.cbegin(); it != map.cend(); ++it) {
            if (!it.key().isEmpty())
                out.insert(it.key(), lerp::core::dbus::variantToStringList(it.value()));
        }
    }
    return out;
}

SecurityManagedObjectsMap demarshalManagedObjects(const QVariant &raw)
{
    ensureMetaTypesRegistered();
    SecurityManagedObjectsMap out;
    const QVariant unwrapped = lerp::core::dbus::unwrapVariant(raw);
    if (unwrapped.userType() == qMetaTypeId<SecurityManagedObjectsMap>()) {
        out = unwrapped.value<SecurityManagedObjectsMap>();
    } else if (unwrapped.userType() == qMetaTypeId<QDBusArgument>()) {
        unwrapped.value<QDBusArgument>() >> out;
    }
    for (auto objIt = out.begin(); objIt != out.end(); ++objIt) {
        for (auto ifaceIt = objIt.value().begin(); ifaceIt != objIt.value().end(); ++ifaceIt) {
            ifaceIt.value() = lerp::core::dbus::unpackVariantMap(QVariant::fromValue(ifaceIt.value()));
        }
    }
    return out;
}


QByteArray readFdBounded(int fd, qsizetype maxBytes)
{
    QByteArray content;
    char chunk[4096];
    while (content.size() < maxBytes) {
        const std::size_t toRead = static_cast<std::size_t>(
            std::min<qsizetype>(maxBytes - content.size(), static_cast<qsizetype>(sizeof(chunk))));
        const ssize_t n = ::read(fd, chunk, toRead);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (n == 0)
            break;
        content.append(chunk, static_cast<qsizetype>(n));
    }
    return content;
}

QString readSecureBootState(const QString &efiVarsRoot)
{
    const QByteArray rootNative = QFile::encodeName(efiVarsRoot);
    int dirFd = -1;
    do {
        dirFd = ::open(rootNative.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    } while (dirFd < 0 && errno == EINTR);
    if (dirFd < 0)
        return QStringLiteral("unknown");

    DIR *dir = ::fdopendir(dirFd);
    if (!dir) {
        ::close(dirFd);
        return QStringLiteral("unknown");
    }

    QList<QByteArray> candidates;
    while (struct dirent *ent = ::readdir(dir)) {
        if (std::strncmp(ent->d_name, "SecureBoot-", 11) == 0)
            candidates.append(QByteArray(ent->d_name));
    }
    std::sort(candidates.begin(), candidates.end());

    const int fd = ::dirfd(dir);
    QString state = QStringLiteral("unknown");
    for (const QByteArray &name : candidates) {
        int varFd = -1;
        do {
            varFd = ::openat(fd, name.constData(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        } while (varFd < 0 && errno == EINTR);
        if (varFd < 0)
            continue;

        struct stat st{};
        const bool isReg = (::fstat(varFd, &st) == 0 && S_ISREG(st.st_mode));
        const QByteArray data = isReg ? readFdBounded(varFd, 5) : QByteArray();
        ::close(varFd);

        if (data.size() >= 5) {
            state = SecurityBridge::parseSecureBootBytes(data);
            break;
        }
    }

    ::closedir(dir);
    return state;
}

bool scanPamDirFd(int dirFd, int depth)
{
    DIR *dir = ::fdopendir(dirFd);
    if (!dir) {
        ::close(dirFd);
        return false;
    }

    const int fd = ::dirfd(dir);
    bool found = false;

    while (!found) {
        struct dirent *ent = ::readdir(dir);
        if (!ent)
            break;
        const char *name = ent->d_name;
        if (name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))
            continue;

        struct stat st{};
        if (::fstatat(fd, name, &st, AT_SYMLINK_NOFOLLOW) != 0)
            continue;

        if (S_ISDIR(st.st_mode)) {
            if (depth < kMaxPamScanDepth) {
                const int subFd = lerp::core::posix::openDirNoFollow(fd, name);
                if (subFd >= 0 && scanPamDirFd(subFd, depth + 1)) {
                    found = true;
                    break;
                }
            }
            continue;
        }

        if (!S_ISREG(st.st_mode))
            continue;

        int fileFd = -1;
        do {
            fileFd = ::openat(fd, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        } while (fileFd < 0 && errno == EINTR);
        if (fileFd < 0)
            continue;

        struct stat fst{};
        const bool isReg = (::fstat(fileFd, &fst) == 0 && S_ISREG(fst.st_mode));
        const QByteArray content = isReg ? readFdBounded(fileFd, kMaxPamFileBytes) : QByteArray();
        ::close(fileFd);
        if (!isReg)
            continue;

        for (const QByteArray &rawLine : content.split('\n')) {
            const QByteArray trimmed = rawLine.trimmed();
            if (trimmed.isEmpty() || trimmed.startsWith('#'))
                continue;
            const qsizetype hashPos = trimmed.indexOf('#');
            const QByteArray codePart = hashPos >= 0 ? trimmed.left(hashPos) : trimmed;
            if (codePart.contains("pam_fprintd.so")) {
                found = true;
                break;
            }
        }
    }

    ::closedir(dir);
    return found;
}

QVariantMap queryPrivacyInfo(const QDBusConnection &sessionBus,
                             const QDBusConnection &sysBus,
                             const QString &etcRoot,
                             const QString &efiVarsRoot,
                             const QStringList &pathDirs)
{
    ensureMetaTypesRegistered();

    bool portalAvailable = false;
    QVariantList permissions;
    {
        const QString svc = permissionStoreServiceName();
        const QString path = QString::fromLatin1(kPermissionStorePath);
        const QString iface = QString::fromLatin1(kPermissionStoreInterface);
        portalAvailable = lerp::core::dbus::isServiceKnown(sessionBus, svc, kBusCheckTimeoutMs);
        if (portalAvailable) {
            static const QStringList kTables = {
                QStringLiteral("location"),
                QStringLiteral("devices"),
                QStringLiteral("screencast"),
                QStringLiteral("documents"),
                QStringLiteral("background"),
                QStringLiteral("notifications"),
            };

            for (const QString &table : kTables) {
                const auto listReply = callBlocking(
                    sessionBus, svc, path, iface, QStringLiteral("List"), {table});
                if (!listReply)
                    continue;

                const QStringList ids = lerp::core::dbus::variantToStringList(*listReply);
                // The documents table can hold thousands of per-file grants; cap synchronous lookups.
                const qsizetype limit = (table == QLatin1String("documents"))
                    ? std::min<qsizetype>(ids.size(), kMaxDocumentPortalLookups)
                    : ids.size();
                for (qsizetype i = 0; i < limit; ++i) {
                    const QString &permId = ids.at(i);
                    const QString category = SecurityBridge::mapPortalCategory(table, permId);
                    if (category.isEmpty())
                        continue;

                    const auto lookupReply = callBlocking(
                        sessionBus, svc, path, iface, QStringLiteral("Lookup"), {table, permId});
                    if (!lookupReply)
                        continue;

                    const SecurityPermissionMap appPerms = demarshalPermissionMap(*lookupReply);
                    for (auto it = appPerms.cbegin(); it != appPerms.cend(); ++it) {
                        permissions.append(QVariantMap{
                            {QStringLiteral("category"), category},
                            {QStringLiteral("table"), table},
                            {QStringLiteral("permId"), permId},
                            {QStringLiteral("appId"), it.key()},
                            {QStringLiteral("perms"), it.value().join(QStringLiteral(", "))},
                        });
                    }
                }
            }
        }
    }

    bool hasLuks = false;
    QStringList luksDevsList;
    if (const auto managed = callBlocking(
            sysBus, QString::fromLatin1(kUDisksService),
            QString::fromLatin1(kUDisksPath), QString::fromLatin1(kObjectManagerInterface),
            QStringLiteral("GetManagedObjects"))) {
        const SecurityManagedObjectsMap objects = demarshalManagedObjects(*managed);
        QSet<QString> seen;
        const QString blockIface = QString::fromLatin1(kUDisksBlockInterface);
        for (auto it = objects.cbegin(); it != objects.cend(); ++it) {
            if (!it.value().contains(blockIface))
                continue;
            const QVariantMap blockProps = it.value().value(blockIface);
            if (blockProps.value(QStringLiteral("IdType")).toString() != QLatin1String("crypto_LUKS"))
                continue;
            hasLuks = true;
            QString dev = decodeCStringBytes(
                extractByteArray(blockProps.value(QStringLiteral("Device"))));
            if (dev.isEmpty()) {
                dev = decodeCStringBytes(
                    extractByteArray(blockProps.value(QStringLiteral("PreferredDevice"))));
            }
            if (!dev.isEmpty() && !seen.contains(dev)) {
                seen.insert(dev);
                luksDevsList.append(dev);
            }
        }
    }
    std::sort(luksDevsList.begin(), luksDevsList.end());

    const QVariantMap fw = queryFirewallStatus(sysBus, etcRoot, pathDirs, false);
    QString fwBackend = fw.value(QStringLiteral("backend")).toString();
    bool fwActive = fw.value(QStringLiteral("active")).toBool();
    if (fwBackend == QLatin1String("none")
        && !QStandardPaths::findExecutable(QStringLiteral("nft"), pathDirs).isEmpty()
        && isSystemdUnitActive(sysBus, QStringLiteral("nftables.service"))) {
        fwBackend = QStringLiteral("nftables");
        fwActive = true;
    }

    return QVariantMap{
        {QStringLiteral("portalAvailable"), portalAvailable},
        {QStringLiteral("permissions"), permissions},
        {QStringLiteral("luks"), hasLuks || !luksDevsList.isEmpty()},
        {QStringLiteral("luksDevs"), luksDevsList.join(QLatin1Char(','))},
        {QStringLiteral("fwBackend"), fwBackend},
        {QStringLiteral("fwActive"), fwActive},
        {QStringLiteral("sbState"), readSecureBootState(efiVarsRoot)},
    };
}

QVariantMap queryFingerprintInfo(const QDBusConnection &bus,
                                 const QString &pamDir,
                                 const QString &userName,
                                 const QStringList &pathDirs)
{
    QString passwdStatus = QStringLiteral("set");
    const QString acctSvc = QString::fromLatin1(kAccountsService);
    if (const auto userObj = callBlocking(
            bus, acctSvc, QString::fromLatin1(kAccountsPath),
            QString::fromLatin1(kAccountsInterface), QStringLiteral("FindUserById"),
            {static_cast<qlonglong>(::geteuid())})) {
        const QString userPath = extractObjectPath(*userObj);
        if (!userPath.isEmpty()) {
            const QString userIface = QString::fromLatin1(kAccountsUserInterface);
            auto resolveStatus = [&](bool locked, int pwMode) {
                if (locked)
                    passwdStatus = QStringLiteral("locked");
                else if (pwMode == 2)
                    passwdStatus = QStringLiteral("none");
                else
                    passwdStatus = QStringLiteral("set");
            };

            if (const auto props = lerp::core::dbus::getAllProperties(
                    bus, acctSvc, userPath, userIface, kQueryTimeoutMs)) {
                resolveStatus(props->value(QStringLiteral("Locked")).toBool(),
                              props->value(QStringLiteral("PasswordMode")).toInt());
            } else {
                const auto lockedOpt = lerp::core::dbus::getProperty(
                    bus, acctSvc, userPath, userIface, QStringLiteral("Locked"), kQueryTimeoutMs);
                const auto modeOpt = lerp::core::dbus::getProperty(
                    bus, acctSvc, userPath, userIface, QStringLiteral("PasswordMode"), kQueryTimeoutMs);
                if (lockedOpt || modeOpt)
                    resolveStatus(lockedOpt && lockedOpt->toBool(), modeOpt ? modeOpt->toInt() : 0);
            }
        }
    }

    const bool pamEnabled = SecurityBridge::scanPamForFprintd(pamDir);

    bool installed = false;
    bool hasReader = false;
    QString reader;
    QStringList fingers;

    const QString fprintSvc = QString::fromLatin1(kFprintService);
    if (lerp::core::dbus::isServiceKnown(bus, fprintSvc, kBusCheckTimeoutMs)) {
        installed = true;
        if (const auto devReply = callBlocking(
                bus, fprintSvc, QString::fromLatin1(kFprintManagerPath),
                QString::fromLatin1(kFprintManagerInterface), QStringLiteral("GetDevices"))) {
            const QStringList devices = extractObjectPathList(*devReply);
            if (!devices.isEmpty()) {
                const QString devicePath = devices.first();
                const QString deviceIface = QString::fromLatin1(kFprintDeviceInterface);
                hasReader = true;

                if (const auto nameProp = lerp::core::dbus::getProperty(
                        bus, fprintSvc, devicePath, deviceIface, QStringLiteral("name"),
                        kQueryTimeoutMs)) {
                    reader = nameProp->toString();
                }

                if (const auto listReply = callBlocking(
                        bus, fprintSvc, devicePath, deviceIface,
                        QStringLiteral("ListEnrolledFingers"), {userName})) {
                    for (const QString &f : lerp::core::dbus::variantToStringList(*listReply)) {
                        const QString trimmed = f.trimmed();
                        if (!trimmed.isEmpty())
                            fingers.append(trimmed);
                    }
                }
            }
        }
    } else if (!bus.isConnected()) {
        installed = !QStandardPaths::findExecutable(QStringLiteral("fprintd-list"), pathDirs).isEmpty();
    }

    return QVariantMap{
        {QStringLiteral("passwdStatus"), passwdStatus},
        {QStringLiteral("pamEnabled"), pamEnabled},
        {QStringLiteral("installed"), installed},
        {QStringLiteral("hasReader"), hasReader},
        {QStringLiteral("reader"), reader},
        {QStringLiteral("fingers"), fingers},
    };
}

} // namespace

void SecurityBridge::onPermissionStoreChanged(const QDBusMessage &msg)
{
    const QVariantList args = msg.arguments();
    if (!args.isEmpty() && args.at(0).toString().trimmed().isEmpty())
        return;
    emit privacyChanged();
}

QString SecurityBridge::parseSecureBootBytes(const QByteArray &data)
{
    if (data.size() < 5)
        return QStringLiteral("unknown");
    const unsigned char val = static_cast<unsigned char>(data.at(4));
    if (val == 1u)
        return QStringLiteral("enabled");
    if (val == 0u)
        return QStringLiteral("disabled");
    return QStringLiteral("unknown");
}

bool SecurityBridge::scanPamForFprintd(const QString &pamDir)
{
    if (pamDir.isEmpty() || pamDir.contains(QChar::Null))
        return false;
    const QByteArray rootNative = QFile::encodeName(QDir::cleanPath(pamDir));
    int dirFd = -1;
    do {
        dirFd = ::open(rootNative.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    } while (dirFd < 0 && errno == EINTR);
    if (dirFd < 0)
        return false;
    return scanPamDirFd(dirFd, 0);
}

QString SecurityBridge::mapPortalCategory(const QString &table, const QString &permId)
{
    if (table == QLatin1String("location"))
        return QStringLiteral("location");
    if (table == QLatin1String("devices")) {
        if (permId == QLatin1String("camera"))
            return QStringLiteral("camera");
        if (permId == QLatin1String("microphone") || permId == QLatin1String("audio"))
            return QStringLiteral("microphone");
        return {};
    }
    if (table == QLatin1String("screencast"))
        return QStringLiteral("screencast");
    if (table == QLatin1String("documents"))
        return QStringLiteral("files");
    if (table == QLatin1String("background"))
        return QStringLiteral("background");
    if (table == QLatin1String("notifications"))
        return QStringLiteral("notifications");
    return {};
}

QVariantMap SecurityBridge::privacyInfo() const
{
    return queryPrivacyInfo(
        QDBusConnection::sessionBus(),
        securitySystemBus(),
        envPathOr("LERP_ETC_ROOT", QLatin1String("/etc")),
        envPathOr("LERP_EFIVARS_ROOT", QLatin1String("/sys/firmware/efi/efivars")),
        capturePathDirs());
}

void SecurityBridge::refreshPrivacy()
{
    ensureEventsSubscribed();
    const QDBusConnection::BusType sysBusType = securitySystemBusType();
    const QString etcRoot = envPathOr("LERP_ETC_ROOT", QLatin1String("/etc"));
    const QString efiVarsRoot = envPathOr("LERP_EFIVARS_ROOT", QLatin1String("/sys/firmware/efi/efivars"));
    const QStringList pathDirs = capturePathDirs();

    m_async.run(
        QStringLiteral("privacy"),
        [sysBusType, etcRoot, efiVarsRoot, pathDirs]() {
            lerp::core::dbus::ScopedConnection scopedSession(QDBusConnection::SessionBus, "lerp-sec-priv-sess");
            if (sysBusType == QDBusConnection::SessionBus) {
                return queryPrivacyInfo(
                    scopedSession.connection(), scopedSession.connection(),
                    etcRoot, efiVarsRoot, pathDirs);
            }
            lerp::core::dbus::ScopedConnection scopedSys(sysBusType, "lerp-sec-priv-sys");
            return queryPrivacyInfo(
                scopedSession.connection(), scopedSys.connection(),
                etcRoot, efiVarsRoot, pathDirs);
        },
        [this](QVariantMap info) { emit privacyReady(info); });
}

void SecurityBridge::revokePortalPermission(const QString &table,
                                            const QString &permId,
                                            const QString &appId)
{
    ensureEventsSubscribed();
    const QString op = QStringLiteral("revokePortalPermission");
    if (table.isEmpty() || permId.isEmpty() || appId.isEmpty()
        || lerp::core::dbus::hasControlChars(table) || lerp::core::dbus::hasControlChars(permId)
        || lerp::core::dbus::hasControlChars(appId)) {
        emit operationFinished(op, false, QStringLiteral("Invalid permission parameters."));
        return;
    }

    QDBusConnection sbus = QDBusConnection::sessionBus();
    if (!sbus.isConnected()) {
        emit operationFinished(op, false, QStringLiteral("Session D-Bus is not available."));
        return;
    }

    QDBusMessage msg = QDBusMessage::createMethodCall(
        permissionStoreServiceName(),
        QString::fromLatin1(kPermissionStorePath),
        QString::fromLatin1(kPermissionStoreInterface),
        QStringLiteral("DeletePermission"));
    msg << table << permId << appId;

    auto *watcher = new QDBusPendingCallWatcher(sbus.asyncCall(msg, kQueryTimeoutMs * 4), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, op](QDBusPendingCallWatcher *w) {
                w->deleteLater();
                const QDBusMessage reply = w->reply();
                if (reply.type() != QDBusMessage::ReplyMessage) {
                    const QString err = lerp::core::dbus::formatError(
                        QDBusError(reply), QStringLiteral("Could not revoke permission."));
                    qCInfo(lcSecurityBridge) << op << "failed:" << err;
                    emit operationFinished(op, false, err);
                    return;
                }
                emit privacyChanged();
                emit operationFinished(op, true, QString());
            });
}

QVariantMap SecurityBridge::fingerprintInfo() const
{
    return queryFingerprintInfo(
        securitySystemBus(),
        envPathOr("LERP_PAM_DIR", QLatin1String("/etc/pam.d")),
        currentUserName(),
        capturePathDirs());
}

void SecurityBridge::refreshFingerprint()
{
    const QDBusConnection::BusType busType = securitySystemBusType();
    const QString pamDir = envPathOr("LERP_PAM_DIR", QLatin1String("/etc/pam.d"));
    const QString userName = currentUserName();
    const QStringList pathDirs = capturePathDirs();

    m_async.run(
        QStringLiteral("fingerprint"),
        [busType, pamDir, userName, pathDirs]() {
            lerp::core::dbus::ScopedConnection scoped(busType, "lerp-sec-fp");
            return queryFingerprintInfo(scoped.connection(), pamDir, userName, pathDirs);
        },
        [this](QVariantMap info) { emit fingerprintReady(info); });
}

void SecurityBridge::withFirstFprintDevice(const QString &op,
                                           std::function<void(const QString &devicePath)> onDevice)
{
    QDBusConnection bus = securitySystemBus();
    if (!bus.isConnected()) {
        emit operationFinished(op, false, QStringLiteral("System D-Bus is not available."));
        return;
    }

    const QString fprintSvc = QString::fromLatin1(kFprintService);
    QDBusMessage devMsg = QDBusMessage::createMethodCall(
        fprintSvc, QString::fromLatin1(kFprintManagerPath),
        QString::fromLatin1(kFprintManagerInterface), QStringLiteral("GetDevices"));

    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(devMsg, kQueryTimeoutMs * 2), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, op, onDevice = std::move(onDevice)](QDBusPendingCallWatcher *w) {
                w->deleteLater();
                const QDBusMessage reply = w->reply();
                if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
                    const QString err = lerp::core::dbus::formatError(
                        QDBusError(reply), QStringLiteral("Could not access fingerprint reader."));
                    qCInfo(lcSecurityBridge) << op << "GetDevices failed:" << err;
                    emit operationFinished(op, false, err);
                    return;
                }

                const QStringList devices = extractObjectPathList(reply.arguments().at(0));
                if (devices.isEmpty()) {
                    emit operationFinished(op, false,
                                           QStringLiteral("No fingerprint reader detected."));
                    return;
                }
                if (onDevice)
                    onDevice(devices.first());
            });
}

void SecurityBridge::deleteFingerprints(const QString &user)
{
    const QString op = QStringLiteral("deleteFingerprints");
    const QString targetUser = user.trimmed().isEmpty() ? currentUserName() : user.trimmed();
    if (lerp::core::dbus::hasControlChars(user) || lerp::core::dbus::hasControlChars(targetUser)) {
        emit operationFinished(op, false, QStringLiteral("Invalid user name."));
        return;
    }

    const QString fprintSvc = QString::fromLatin1(kFprintService);
    const QString deviceIface = QString::fromLatin1(kFprintDeviceInterface);

    withFirstFprintDevice(op, [this, op, fprintSvc, deviceIface, targetUser](const QString &devicePath) {
        auto releaseAndFinish = [this, op, fprintSvc, devicePath, deviceIface](
                                    bool ok, const QString &err) {
            auto finish = [this, op, ok, err]() {
                if (ok)
                    emit fingerprintChanged();
                emit operationFinished(op, ok, err);
            };

            QDBusConnection releaseBus = securitySystemBus();
            if (!releaseBus.isConnected()) {
                finish();
                return;
            }
            QDBusMessage releaseMsg = QDBusMessage::createMethodCall(
                fprintSvc, devicePath, deviceIface, QStringLiteral("Release"));
            auto *releaseWatcher = new QDBusPendingCallWatcher(
                releaseBus.asyncCall(releaseMsg, kQueryTimeoutMs * 2), this);
            connect(releaseWatcher, &QDBusPendingCallWatcher::finished, this,
                    [finish](QDBusPendingCallWatcher *rw) {
                        rw->deleteLater();
                        finish();
                    });
        };

        SecurityInternal::sendInteractiveSystemCall(
            this, fprintSvc, devicePath, deviceIface, QStringLiteral("Claim"), {targetUser}, op,
            QStringLiteral("Could not claim fingerprint reader."),
            [this, op, fprintSvc, devicePath, deviceIface, releaseAndFinish](const QDBusMessage &) {
                SecurityInternal::sendInteractiveSystemCall(
                    this, fprintSvc, devicePath, deviceIface,
                    QStringLiteral("DeleteEnrolledFingers2"), {}, op,
                    QStringLiteral("Could not remove enrolled fingerprints."),
                    [releaseAndFinish](const QDBusMessage &) { releaseAndFinish(true, QString()); },
                    [releaseAndFinish](const QDBusError &, const QString &formatted) {
                        releaseAndFinish(false, formatted);
                    });
            });
    });
}

void SecurityBridge::enrollFingerprint(const QString &user, const QString &finger)
{
    const QString op = QStringLiteral("enrollFingerprint");
    const QString targetUser = user.trimmed().isEmpty() ? currentUserName() : user.trimmed();
    const QString targetFinger = finger.trimmed().isEmpty()
        ? QStringLiteral("right-index-finger")
        : finger.trimmed();
    if (lerp::core::dbus::hasControlChars(user) || lerp::core::dbus::hasControlChars(targetUser)
        || lerp::core::dbus::hasControlChars(targetFinger)) {
        emit operationFinished(op, false, QStringLiteral("Invalid fingerprint enrollment arguments."));
        return;
    }

    cancelFingerprintEnroll();
    const quint64 gen = ++m_enrollGen;
    const QString fprintSvc = QString::fromLatin1(kFprintService);
    const QString deviceIface = QString::fromLatin1(kFprintDeviceInterface);

    withFirstFprintDevice(op, [this, op, fprintSvc, deviceIface, targetUser, targetFinger, gen](
                                  const QString &devicePath) {
        if (gen != m_enrollGen)
            return;
        m_enrollDevicePath = devicePath;

        SecurityInternal::sendInteractiveSystemCall(
            this, fprintSvc, devicePath, deviceIface, QStringLiteral("Claim"),
            {targetUser}, op, QStringLiteral("Could not claim fingerprint reader."),
            [this, op, fprintSvc, devicePath, deviceIface, targetFinger, gen](const QDBusMessage &) {
                if (gen != m_enrollGen)
                    return;
                m_enrollClaimed = true;
                QDBusConnection sbus = securitySystemBus();
                sbus.connect(fprintSvc, devicePath, deviceIface,
                             QStringLiteral("EnrollStatus"), this,
                             SLOT(onFprintEnrollStatus(QString, bool)));

                SecurityInternal::sendInteractiveSystemCall(
                    this, fprintSvc, devicePath, deviceIface, QStringLiteral("EnrollStart"),
                    {targetFinger}, op, QStringLiteral("Could not start fingerprint enrollment."),
                    [this, gen](const QDBusMessage &) {
                        if (gen != m_enrollGen)
                            return;
                        m_enrollStarted = true;
                        emit fingerprintEnrollProgress(
                            QStringLiteral("Place your finger on the sensor"), false);
                    },
                    [this, gen](const QDBusError &, const QString &formatted) {
                        if (gen != m_enrollGen)
                            return;
                        finishFingerprintEnroll(false, formatted, true);
                    });
            },
            [this, gen](const QDBusError &, const QString &formatted) {
                if (gen != m_enrollGen)
                    return;
                m_enrollDevicePath.clear();
                emit operationFinished(QStringLiteral("enrollFingerprint"), false, formatted);
            });
    });
}

void SecurityBridge::cancelFingerprintEnroll()
{
    ++m_enrollGen;
    finishFingerprintEnroll(false, QString(), false);
}

void SecurityBridge::onFprintEnrollStatus(const QString &result, bool done)
{
    if (m_enrollDevicePath.isEmpty())
        return;

    emit fingerprintEnrollProgress(result, done);
    if (!done)
        return;

    const bool ok = (result == QLatin1String("enroll-completed"));
    const QString err = ok ? QString()
                           : (result.isEmpty() ? QStringLiteral("Fingerprint enrollment failed.") : result);
    finishFingerprintEnroll(ok, err, true);
}

void SecurityBridge::finishFingerprintEnroll(bool ok, const QString &error, bool emitResult)
{
    const QString devicePath = std::exchange(m_enrollDevicePath, {});
    const bool wasClaimed = std::exchange(m_enrollClaimed, false);
    const bool wasStarted = std::exchange(m_enrollStarted, false);

    if (!devicePath.isEmpty()) {
        const QString fprintSvc = QString::fromLatin1(kFprintService);
        const QString deviceIface = QString::fromLatin1(kFprintDeviceInterface);
        QDBusConnection bus = securitySystemBus();
        if (bus.isConnected()) {
            bus.disconnect(fprintSvc, devicePath, deviceIface,
                           QStringLiteral("EnrollStatus"), this,
                           SLOT(onFprintEnrollStatus(QString, bool)));
            if (wasStarted) {
                QDBusMessage stopMsg = QDBusMessage::createMethodCall(
                    fprintSvc, devicePath, deviceIface, QStringLiteral("EnrollStop"));
                bus.asyncCall(stopMsg, kQueryTimeoutMs * 2);
            }
            if (wasClaimed) {
                QDBusMessage releaseMsg = QDBusMessage::createMethodCall(
                    fprintSvc, devicePath, deviceIface, QStringLiteral("Release"));
                bus.asyncCall(releaseMsg, kQueryTimeoutMs * 2);
            }
        }
    }

    if (emitResult) {
        if (ok)
            emit fingerprintChanged();
        emit operationFinished(QStringLiteral("enrollFingerprint"), ok, error);
    }
}

SecurityBridge::SecurityBridge(QObject *parent)
    : QObject(parent)
{
}

SecurityBridge::~SecurityBridge()
{
    cancelFingerprintEnroll();
    m_async.cancelAll();
}

void SecurityBridge::subscribe()
{
    ensureEventsSubscribed();
}

void SecurityBridge::ensureEventsSubscribed()
{
    if (m_eventsSubscribed)
        return;

    QDBusConnection sbus = QDBusConnection::sessionBus();
    if (!sbus.isConnected())
        return;

    m_eventsSubscribed = true;
    sbus.connect(
        permissionStoreServiceName(),
        QString::fromLatin1(kPermissionStorePath),
        QString::fromLatin1(kPermissionStoreInterface),
        QStringLiteral("Changed"),
        this,
        SLOT(onPermissionStoreChanged(QDBusMessage)));
}

void SecurityBridge::cancelPending()
{
    m_async.cancelAll();
}
