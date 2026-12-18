#include "FirewallBridge.h"
#include "SecurityInternal.h"
#include "DBusHelpers.h"
#include "PosixHelpers.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDir>
#include <QFileInfo>
#include <QMap>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <cstring>
#include <mutex>

using namespace SecurityInternal;

namespace LerpPolkitDBus {

struct Subject
{
    QString kind;
    QVariantMap details;
};

using StringMap = QMap<QString, QString>;

struct AuthResult
{
    bool isAuthorized = false;
    bool isChallenge = false;
    StringMap details;
};

QDBusArgument &operator<<(QDBusArgument &arg, const Subject &subject)
{
    arg.beginStructure();
    arg << subject.kind << subject.details;
    arg.endStructure();
    return arg;
}

const QDBusArgument &operator>>(const QDBusArgument &arg, Subject &subject)
{
    arg.beginStructure();
    arg >> subject.kind >> subject.details;
    arg.endStructure();
    return arg;
}

QDBusArgument &operator<<(QDBusArgument &arg, const AuthResult &result)
{
    arg.beginStructure();
    arg << result.isAuthorized << result.isChallenge << result.details;
    arg.endStructure();
    return arg;
}

const QDBusArgument &operator>>(const QDBusArgument &arg, AuthResult &result)
{
    arg.beginStructure();
    arg >> result.isAuthorized >> result.isChallenge >> result.details;
    arg.endStructure();
    return arg;
}

} // namespace LerpPolkitDBus

Q_DECLARE_METATYPE(LerpPolkitDBus::Subject)
Q_DECLARE_METATYPE(LerpPolkitDBus::StringMap)
Q_DECLARE_METATYPE(LerpPolkitDBus::AuthResult)

namespace {

constexpr int kSystemdJobTimeoutMs = 15000;
constexpr qsizetype kMaxConfigFileBytes = 256 * 1024;
constexpr qsizetype kMaxRecentCompletedJobs = 32;

constexpr auto kFirewallDService = "org.fedoraproject.FirewallD1";
constexpr auto kFirewallDPath = "/org/fedoraproject/FirewallD1";
constexpr auto kFirewallDInterface = "org.fedoraproject.FirewallD1";
constexpr auto kFirewallDZoneInterface = "org.fedoraproject.FirewallD1.zone";
constexpr auto kFirewallDConfigPath = "/org/fedoraproject/FirewallD1/config";
constexpr auto kFirewallDConfigInterface = "org.fedoraproject.FirewallD1.config";
constexpr auto kFirewallDConfigZoneInterface = "org.fedoraproject.FirewallD1.config.zone";

constexpr auto kSysHelperService = "org.lerp.SysHelper";
constexpr auto kSysHelperPath = "/org/lerp/SysHelper";
constexpr auto kSysHelperInterface = "org.lerp.SysHelper";

constexpr auto kPolkitService = "org.freedesktop.PolicyKit1";
constexpr auto kPolkitPath = "/org/freedesktop/PolicyKit1/Authority";
constexpr auto kPolkitInterface = "org.freedesktop.PolicyKit1.Authority";
constexpr auto kFirewallDInfoAction = "org.fedoraproject.FirewallD1.info";
constexpr auto kFirewallDConfigInfoAction = "org.fedoraproject.FirewallD1.config.info";

QString firewallDServiceName()
{
    const QString override = qEnvironmentVariable("LERP_FIREWALLD_SERVICE").trimmed();
    return override.isEmpty() ? QString::fromLatin1(kFirewallDService) : override;
}

QString polkitServiceName()
{
    const QString override = qEnvironmentVariable("LERP_POLKIT_SERVICE").trimmed();
    return override.isEmpty() ? QString::fromLatin1(kPolkitService) : override;
}

void ensurePolkitMetaTypes()
{
    static std::once_flag once;
    std::call_once(once, []() {
        qDBusRegisterMetaType<LerpPolkitDBus::Subject>();
        qDBusRegisterMetaType<LerpPolkitDBus::StringMap>();
        qDBusRegisterMetaType<LerpPolkitDBus::AuthResult>();
    });
}

QString stripInlineComment(const QString &value)
{
    const qsizetype hash = value.indexOf(QLatin1Char('#'));
    return (hash >= 0 ? value.left(hash) : value).trimmed();
}

QString stripQuotes(const QString &value)
{
    QString s = value.trimmed();
    if (s.size() >= 2
        && ((s.startsWith(QLatin1Char('"')) && s.endsWith(QLatin1Char('"')))
            || (s.startsWith(QLatin1Char('\'')) && s.endsWith(QLatin1Char('\''))))) {
        return s.mid(1, s.size() - 2).trimmed();
    }
    return s;
}

bool isBusNameOwned(const QDBusConnection &bus, const QString &service)
{
    const auto reply = callBlocking(
        bus, QString::fromLatin1(kDBusService), QString::fromLatin1(kDBusPath),
        QString::fromLatin1(kDBusInterface), QStringLiteral("NameHasOwner"),
        {service}, kBusCheckTimeoutMs);
    return reply && reply->toBool();
}

// Non-interactive PolicyKit pre-check (flags = 0: never AllowUserInteraction).
// firewalld's D-Bus decorators hardcode AllowUserInteraction=1 when calling
// CheckAuthorization, so invoking read-only firewalld methods whose policy is
// auth_admin_keep (e.g. org.fedoraproject.FirewallD1.config.info on openSUSE's
// default polkit profile) would otherwise pop up an admin password dialog just
// from viewing Settings.
bool isPolkitActionAuthorized(const QDBusConnection &bus, const QString &actionId)
{
    if (!bus.isConnected() || actionId.isEmpty())
        return false;

    const QString pkSvc = polkitServiceName();
    if (!isBusNameOwned(bus, pkSvc))
        return true;

    const QString sender = bus.baseService();
    if (sender.isEmpty())
        return false;

    ensurePolkitMetaTypes();

    const LerpPolkitDBus::Subject subject{
        QStringLiteral("system-bus-name"),
        QVariantMap{{QStringLiteral("name"), sender}},
    };
    QDBusMessage msg = QDBusMessage::createMethodCall(
        pkSvc, QString::fromLatin1(kPolkitPath),
        QString::fromLatin1(kPolkitInterface),
        QStringLiteral("CheckAuthorization"));
    msg << QVariant::fromValue(subject)
        << actionId
        << QVariant::fromValue(LerpPolkitDBus::StringMap{})
        << static_cast<quint32>(0)
        << QString();

    const QDBusMessage reply = bus.call(msg, QDBus::Block, kQueryTimeoutMs);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return false;

    const QVariant first = reply.arguments().constFirst();
    LerpPolkitDBus::AuthResult res;
    if (first.canConvert<QDBusArgument>()) {
        first.value<QDBusArgument>() >> res;
    } else if (first.canConvert<LerpPolkitDBus::AuthResult>()) {
        res = first.value<LerpPolkitDBus::AuthResult>();
    } else {
        return false;
    }
    return res.isAuthorized;
}

bool dbusErrorContains(const QDBusError &err, QLatin1String token)
{
    return err.name().contains(token, Qt::CaseInsensitive)
        || err.message().contains(token, Qt::CaseInsensitive);
}

} // namespace

namespace SecurityInternal {

QVariantMap queryFirewallStatus(const QDBusConnection &bus,
                                const QString &etcRoot,
                                const QStringList &pathDirs,
                                bool includeDetails)
{
    const QString ufwConfPath = etcRoot + QStringLiteral("/ufw/ufw.conf");
    const QString defaultUfwPath = etcRoot + QStringLiteral("/default/ufw");
    const QString beforeRulesPath = etcRoot + QStringLiteral("/ufw/before.rules");

    const QString fwdSvc = firewallDServiceName();
    const bool hasFirewalld = LerpDBus::isServiceKnown(bus, fwdSvc, kBusCheckTimeoutMs)
        || !QStandardPaths::findExecutable(QStringLiteral("firewall-cmd"), pathDirs).isEmpty();
    const bool hasUfw = QFileInfo::exists(ufwConfPath)
        || !QStandardPaths::findExecutable(QStringLiteral("ufw"), pathDirs).isEmpty();

    const bool fwdActive = hasFirewalld
        && (isSystemdUnitActive(bus, QStringLiteral("firewalld.service"))
            || isBusNameOwned(bus, fwdSvc));

    QString backend = QStringLiteral("none");
    if (hasFirewalld && (!hasUfw || fwdActive))
        backend = QStringLiteral("firewalld");
    else if (hasUfw)
        backend = QStringLiteral("ufw");

    bool active = false;
    bool blockAll = false;
    bool stealth = false;
    QString loggingLevel = QStringLiteral("off");
    bool logging = false;
    QString zone;

    if (backend == QLatin1String("firewalld")) {
        active = fwdActive;
        if (includeDetails && active && bus.isConnected()) {
            const QString fwdPath = QString::fromLatin1(kFirewallDPath);
            const QString fwdIface = QString::fromLatin1(kFirewallDInterface);

            if (isPolkitActionAuthorized(bus, QString::fromLatin1(kFirewallDInfoAction))) {
                if (const auto r = callBlocking(bus, fwdSvc, fwdPath, fwdIface,
                                                QStringLiteral("getDefaultZone"))) {
                    zone = r->toString().trimmed();
                }
            }
            if (isPolkitActionAuthorized(bus, QString::fromLatin1(kFirewallDConfigInfoAction))) {
                if (const auto r = callBlocking(bus, fwdSvc, fwdPath, fwdIface,
                                                QStringLiteral("getLogDenied"))) {
                    const QString lv = r->toString().trimmed();
                    if (!lv.isEmpty())
                        loggingLevel = lv;
                }
                if (const auto r = callBlocking(bus, fwdSvc, fwdPath,
                                                QString::fromLatin1(kFirewallDZoneInterface),
                                                QStringLiteral("queryIcmpBlock"),
                                                {zone, QStringLiteral("echo-request")})) {
                    stealth = r->toBool();
                }
            }

            blockAll = (zone == QLatin1String("drop") || zone == QLatin1String("block"));
            logging = !loggingLevel.isEmpty()
                && loggingLevel.compare(QLatin1String("off"), Qt::CaseInsensitive) != 0;
        }
    } else if (backend == QLatin1String("ufw")) {
        if (const auto confBytes = LerpPosix::readFileBoundedNoFollow(ufwConfPath, kMaxConfigFileBytes)) {
            const QVariantMap parsed = FirewallBridge::parseUfwConf(QString::fromUtf8(*confBytes));
            active = parsed.value(QStringLiteral("enabled")).toBool();
            loggingLevel = parsed.value(QStringLiteral("logLevel")).toString();
            logging = parsed.value(QStringLiteral("logging")).toBool();
        } else {
            active = isSystemdUnitActive(bus, QStringLiteral("ufw.service"));
        }

        const auto defaultBytes = LerpPosix::readFileBoundedNoFollow(defaultUfwPath, kMaxConfigFileBytes);
        blockAll = defaultBytes ? FirewallBridge::parseDefaultUfw(QString::fromUtf8(*defaultBytes)) : true;

        const auto rulesBytes = LerpPosix::readFileBoundedNoFollow(beforeRulesPath, kMaxConfigFileBytes);
        stealth = rulesBytes ? FirewallBridge::parseUfwBeforeRules(QString::fromUtf8(*rulesBytes)) : false;
    }

    return QVariantMap{
        {QStringLiteral("backend"), backend},
        {QStringLiteral("active"), active},
        {QStringLiteral("blockAll"), blockAll},
        {QStringLiteral("stealth"), stealth},
        {QStringLiteral("logging"), logging},
        {QStringLiteral("loggingLevel"), loggingLevel},
        {QStringLiteral("zone"), zone},
    };
}

} // namespace SecurityInternal

FirewallBridge::FirewallBridge(QObject *parent)
    : QObject(parent)
{
}

FirewallBridge::~FirewallBridge()
{
    m_async.cancelAll();
    for (auto it = m_pendingFirewallJobs.begin(); it != m_pendingFirewallJobs.end(); ++it) {
        if (it.value().timeout) {
            it.value().timeout->stop();
            delete it.value().timeout;
        }
    }
    m_pendingFirewallJobs.clear();
    m_recentCompletedJobs.clear();

    if (!m_systemdJobSubscribed)
        return;

    QDBusConnection bus = securitySystemBus();
    if (!bus.isConnected())
        return;

    bus.disconnect(
        QString::fromLatin1(kSystemdService), QString::fromLatin1(kSystemdPath),
        QString::fromLatin1(kSystemdManagerInterface), QStringLiteral("JobRemoved"),
        this, SLOT(onSystemdJobRemoved(uint, QDBusObjectPath, QString, QString)));

    QDBusMessage unsub = QDBusMessage::createMethodCall(
        QString::fromLatin1(kSystemdService), QString::fromLatin1(kSystemdPath),
        QString::fromLatin1(kSystemdManagerInterface), QStringLiteral("Unsubscribe"));
    bus.asyncCall(unsub);
}

void FirewallBridge::subscribe()
{
    ensureEventsSubscribed();
}

void FirewallBridge::ensureEventsSubscribed()
{
    if (m_eventsSubscribed)
        return;

    QDBusConnection bus = securitySystemBus();
    if (!bus.isConnected())
        return;

    m_eventsSubscribed = true;
    const QString fwdSvc = firewallDServiceName();
    const QString fwdPath = QString::fromLatin1(kFirewallDPath);
    const QString fwdIface = QString::fromLatin1(kFirewallDInterface);

    bus.connect(fwdSvc, fwdPath, fwdIface, QStringLiteral("Reloaded"),
                this, SLOT(onFirewallDReloaded(QDBusMessage)));
    bus.connect(fwdSvc, fwdPath, fwdIface, QStringLiteral("DefaultZoneChanged"),
                this, SLOT(onFirewallDDefaultZoneChanged(QDBusMessage)));
}

void FirewallBridge::cancelPending()
{
    m_async.cancelAll();
}

void FirewallBridge::onFirewallDReloaded(const QDBusMessage &msg)
{
    Q_UNUSED(msg)
    emit firewallChanged();
}

void FirewallBridge::onFirewallDDefaultZoneChanged(const QDBusMessage &msg)
{
    const QVariantList args = msg.arguments();
    if (!args.isEmpty() && args.at(0).toString().trimmed().isEmpty())
        return;
    emit firewallChanged();
}

void FirewallBridge::ensureSystemdJobSubscribed()
{
    if (m_systemdJobSubscribed)
        return;

    QDBusConnection bus = securitySystemBus();
    if (!bus.isConnected())
        return;

    m_systemdJobSubscribed = bus.connect(
        QString::fromLatin1(kSystemdService), QString::fromLatin1(kSystemdPath),
        QString::fromLatin1(kSystemdManagerInterface), QStringLiteral("JobRemoved"),
        this, SLOT(onSystemdJobRemoved(uint, QDBusObjectPath, QString, QString)));

    if (m_systemdJobSubscribed) {
        QDBusMessage sub = QDBusMessage::createMethodCall(
            QString::fromLatin1(kSystemdService), QString::fromLatin1(kSystemdPath),
            QString::fromLatin1(kSystemdManagerInterface), QStringLiteral("Subscribe"));
        bus.asyncCall(sub);
    }
}

void FirewallBridge::finishFirewallJob(const QString &op, const QString &result)
{
    emit firewallChanged();
    const bool ok = (result == QLatin1String("done"));
    const QString err = ok
        ? QString()
        : QStringLiteral("Systemd job for firewalld.service ended with result: %1")
              .arg(result.isEmpty() ? QStringLiteral("failed") : result);
    emit operationFinished(op, ok, err);
}

void FirewallBridge::onSystemdJobRemoved(uint id,
                                         const QDBusObjectPath &job,
                                         const QString &unit,
                                         const QString &result)
{
    Q_UNUSED(id)
    Q_UNUSED(unit)
    const QString jobPath = job.path();
    auto it = m_pendingFirewallJobs.find(jobPath);
    if (it != m_pendingFirewallJobs.end()) {
        PendingFirewallJob pending = it.value();
        m_pendingFirewallJobs.erase(it);
        if (pending.timeout) {
            pending.timeout->stop();
            pending.timeout->deleteLater();
        }
        finishFirewallJob(pending.op, result);
        return;
    }

    // Buffer completions in case JobRemoved arrives before the StartUnit/StopUnit reply.
    if (!jobPath.isEmpty()) {
        if (m_recentCompletedJobs.size() >= kMaxRecentCompletedJobs)
            m_recentCompletedJobs.removeFirst();
        m_recentCompletedJobs.append({jobPath, result});
    }
}

QVariantMap FirewallBridge::parseUfwConf(const QString &content)
{
    bool enabled = false;
    QString logLevel = QStringLiteral("off");

    const QStringList lines = content.split(QLatin1Char('\n'));
    for (const QString &rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;
        const qsizetype eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        const QString key = line.left(eq).trimmed();
        const QString val = stripQuotes(stripInlineComment(line.mid(eq + 1)));
        if (key == QLatin1String("ENABLED")) {
            enabled = (val.compare(QLatin1String("yes"), Qt::CaseInsensitive) == 0);
        } else if (key == QLatin1String("LOGLEVEL")) {
            if (!val.isEmpty())
                logLevel = val;
        }
    }

    const bool logging = !logLevel.isEmpty()
        && logLevel.compare(QLatin1String("off"), Qt::CaseInsensitive) != 0;

    return QVariantMap{
        {QStringLiteral("enabled"), enabled},
        {QStringLiteral("logLevel"), logLevel},
        {QStringLiteral("logging"), logging},
    };
}

bool FirewallBridge::parseDefaultUfw(const QString &content)
{
    bool blockAll = true;
    const QStringList lines = content.split(QLatin1Char('\n'));
    for (const QString &rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;
        const qsizetype eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        const QString key = line.left(eq).trimmed();
        if (key != QLatin1String("DEFAULT_INPUT_POLICY"))
            continue;
        const QString val = stripQuotes(stripInlineComment(line.mid(eq + 1)));
        if (val.compare(QLatin1String("ACCEPT"), Qt::CaseInsensitive) == 0) {
            blockAll = false;
        } else if (val.compare(QLatin1String("DROP"), Qt::CaseInsensitive) == 0
                   || val.compare(QLatin1String("REJECT"), Qt::CaseInsensitive) == 0) {
            blockAll = true;
        }
    }
    return blockAll;
}

bool FirewallBridge::parseUfwBeforeRules(const QString &content)
{
    static const QRegularExpression kEchoDropRe(QStringLiteral(
        "^\\s*-A\\s+ufw-before-input\\s+-p\\s+icmp\\s+--icmp-type\\s+echo-request\\s+-j\\s+DROP(?:\\s|$)"));

    const QStringList lines = content.split(QLatin1Char('\n'));
    for (const QString &rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;
        if (kEchoDropRe.match(line).hasMatch())
            return true;
    }
    return false;
}

QVariantMap FirewallBridge::firewallStatus() const
{
    return queryFirewallStatus(
        securitySystemBus(), envPathOr("LERP_ETC_ROOT", QLatin1String("/etc")), capturePathDirs());
}

void FirewallBridge::refreshFirewall()
{
    ensureEventsSubscribed();
    const QDBusConnection::BusType busType = securitySystemBusType();
    const QString etcRoot = envPathOr("LERP_ETC_ROOT", QLatin1String("/etc"));
    const QStringList pathDirs = capturePathDirs();

    m_async.run(
        QStringLiteral("firewall"),
        [busType, etcRoot, pathDirs]() {
            LerpDBus::ScopedConnection scoped(busType, "lerp-sec-fw");
            return queryFirewallStatus(scoped.connection(), etcRoot, pathDirs);
        },
        [this](QVariantMap info) { emit firewallReady(info); });
}

void FirewallBridge::runPkexec(const QStringList &args,
                               const QString &op,
                               const QString &fallbackError)
{
    const QString pkexecPath = QStandardPaths::findExecutable(QStringLiteral("pkexec"));
    if (pkexecPath.isEmpty()) {
        emit operationFinished(op, false, QStringLiteral("pkexec is not installed."));
        return;
    }

    auto *proc = new QProcess(this);
    auto completed = std::make_shared<bool>(false);

    connect(proc, &QProcess::errorOccurred, this,
            [this, proc, completed, op, fallbackError](QProcess::ProcessError procErr) {
                if (*completed)
                    return;
                if (procErr == QProcess::FailedToStart) {
                    *completed = true;
                    const QString err = proc->errorString().trimmed().isEmpty()
                        ? fallbackError
                        : proc->errorString().trimmed();
                    proc->deleteLater();
                    emit operationFinished(op, false, err);
                }
            });

    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, proc, completed, op, fallbackError](int exitCode, QProcess::ExitStatus status) {
                if (*completed)
                    return;
                *completed = true;
                const QString stderrText = QString::fromUtf8(proc->readAllStandardError());
                proc->deleteLater();

                if (status == QProcess::NormalExit && exitCode == 0) {
                    emit firewallChanged();
                    emit operationFinished(op, true, QString());
                    return;
                }

                const QString err = LerpDBus::formatPkexecError(exitCode, stderrText, fallbackError);
                qCInfo(lcSecurityBridge) << op << "pkexec failed:" << exitCode << err;
                emit operationFinished(op, false, err);
            });

    proc->start(pkexecPath, args);
}

void FirewallBridge::setFirewallEnabled(const QString &backend, bool enabled)
{
    ensureEventsSubscribed();
    const QString op = QStringLiteral("setFirewallEnabled");
    const QString be = backend.trimmed();
    const QString fallback = QStringLiteral("Could not update firewall state.");

    if (be == QLatin1String("firewalld")) {
        ensureSystemdJobSubscribed();

        const QString unit = QStringLiteral("firewalld.service");
        const QString enableMethod =
            enabled ? QStringLiteral("EnableUnitFiles") : QStringLiteral("DisableUnitFiles");
        const QVariantList enableArgs = enabled
            ? QVariantList{QStringList{unit}, false, true}
            : QVariantList{QStringList{unit}, false};
        const QString runMethod =
            enabled ? QStringLiteral("StartUnit") : QStringLiteral("StopUnit");

        SecurityInternal::sendInteractiveSystemCall(
            this, QString::fromLatin1(kSystemdService), QString::fromLatin1(kSystemdPath),
            QString::fromLatin1(kSystemdManagerInterface), enableMethod, enableArgs, op, fallback,
            [this, unit, runMethod, op, fallback](const QDBusMessage &) {
                ensureSystemdJobSubscribed();
                SecurityInternal::sendInteractiveSystemCall(
                    this, QString::fromLatin1(kSystemdService), QString::fromLatin1(kSystemdPath),
                    QString::fromLatin1(kSystemdManagerInterface), runMethod,
                    {unit, QStringLiteral("replace")}, op, fallback,
                    [this, op](const QDBusMessage &reply) {
                        const QString jobPath = reply.arguments().isEmpty()
                            ? QString()
                            : extractObjectPath(reply.arguments().at(0));
                        if (jobPath.isEmpty()) {
                            emit firewallChanged();
                            emit operationFinished(op, true, QString());
                            return;
                        }

                        for (qsizetype i = 0; i < m_recentCompletedJobs.size(); ++i) {
                            if (m_recentCompletedJobs.at(i).jobPath == jobPath) {
                                const CompletedFirewallJob completed =
                                    m_recentCompletedJobs.takeAt(i);
                                finishFirewallJob(op, completed.result);
                                return;
                            }
                        }

                        auto existing = m_pendingFirewallJobs.find(jobPath);
                        if (existing != m_pendingFirewallJobs.end()) {
                            if (existing.value().timeout) {
                                existing.value().timeout->stop();
                                existing.value().timeout->deleteLater();
                            }
                            m_pendingFirewallJobs.erase(existing);
                        }

                        auto *timer = new QTimer(this);
                        timer->setSingleShot(true);
                        timer->setInterval(kSystemdJobTimeoutMs);
                        connect(timer, &QTimer::timeout, this, [this, jobPath]() {
                            auto it = m_pendingFirewallJobs.find(jobPath);
                            if (it == m_pendingFirewallJobs.end())
                                return;
                            PendingFirewallJob pending = it.value();
                            m_pendingFirewallJobs.erase(it);
                            if (pending.timeout)
                                pending.timeout->deleteLater();
                            emit firewallChanged();
                            emit operationFinished(
                                pending.op, false,
                                QStringLiteral(
                                    "Timed out waiting for firewalld systemd job to complete."));
                        });

                        m_pendingFirewallJobs.insert(jobPath, PendingFirewallJob{op, timer});
                        timer->start();
                    },
                    [this, op](const QDBusError &, const QString &err) {
                        emit firewallChanged();
                        emit operationFinished(op, false, err);
                    });
            });
        return;
    }

    if (be == QLatin1String("ufw")) {
        SecurityInternal::sendInteractiveSystemCall(
            this, QString::fromLatin1(kSysHelperService),
            QString::fromLatin1(kSysHelperPath),
            QString::fromLatin1(kSysHelperInterface),
            QStringLiteral("SetUfwEnabled"),
            {enabled},
            op, fallback,
            [this, op](const QDBusMessage &) {
                emit firewallChanged();
                emit operationFinished(op, true, QString());
            },
            [this, enabled, op, fallback](const QDBusError &err, const QString &formatted) {
                if (LerpDBus::isServiceUnavailable(err)) {
                    if (enabled) {
                        runPkexec({QStringLiteral("/bin/sh"), QStringLiteral("-c"),
                                   QStringLiteral("ufw --force enable && (systemctl enable --now ufw 2>/dev/null || true)")},
                                  op, fallback);
                    } else {
                        runPkexec({QStringLiteral("ufw"), QStringLiteral("disable")}, op, fallback);
                    }
                    return;
                }
                emit operationFinished(op, false, formatted);
            });
        return;
    }

    emit operationFinished(op, false, QStringLiteral("No supported firewall backend."));
}

void FirewallBridge::setFirewallOptions(const QString &backend,
                                        bool blockAll,
                                        bool stealth,
                                        bool logging)
{
    ensureEventsSubscribed();
    const QString op = QStringLiteral("setFirewallOptions");
    const QString be = backend.trimmed();
    const QString fallback = QStringLiteral("Could not update firewall settings.");

    if (be == QLatin1String("firewalld")) {
        const QString svc = firewallDServiceName();
        const QString path = QString::fromLatin1(kFirewallDPath);
        const QString iface = QString::fromLatin1(kFirewallDInterface);
        const QString targetZone = blockAll ? QStringLiteral("drop") : QStringLiteral("public");
        const QString logValue = logging ? QStringLiteral("all") : QStringLiteral("off");
        const QString icmpMethod =
            stealth ? QStringLiteral("addIcmpBlock") : QStringLiteral("removeIcmpBlock");

        auto failAfterPartial = [this, op](const QDBusError &, const QString &err) {
            emit firewallChanged();
            emit operationFinished(op, false, err);
        };

        auto doReload = [this, svc, path, iface, op, fallback, failAfterPartial]() {
            SecurityInternal::sendInteractiveSystemCall(
                this, svc, path, iface, QStringLiteral("reload"), {}, op, fallback,
                [this, op](const QDBusMessage &) {
                    emit firewallChanged();
                    emit operationFinished(op, true, QString());
                },
                failAfterPartial);
        };

        auto doZoneIcmp = [this, svc, targetZone, icmpMethod, op, fallback, doReload,
                           failAfterPartial]() {
            SecurityInternal::sendInteractiveSystemCall(
                this, svc, QString::fromLatin1(kFirewallDConfigPath),
                QString::fromLatin1(kFirewallDConfigInterface), QStringLiteral("getZoneByName"),
                {targetZone}, op, fallback,
                [this, svc, icmpMethod, op, fallback, doReload,
                 failAfterPartial](const QDBusMessage &zoneReply) {
                    const QString zonePath = zoneReply.arguments().isEmpty()
                        ? QString()
                        : extractObjectPath(zoneReply.arguments().at(0));
                    if (zonePath.isEmpty()) {
                        doReload();
                        return;
                    }
                    SecurityInternal::sendInteractiveSystemCall(
                        this, svc, zonePath, QString::fromLatin1(kFirewallDConfigZoneInterface),
                        icmpMethod, {QStringLiteral("echo-request")}, op, fallback,
                        [doReload](const QDBusMessage &) { doReload(); },
                        [doReload, failAfterPartial](const QDBusError &err, const QString &formatted) {
                            if (dbusErrorContains(err, QLatin1String("ALREADY_ENABLED"))
                                || dbusErrorContains(err, QLatin1String("NOT_ENABLED"))) {
                                doReload();
                                return;
                            }
                            failAfterPartial(err, formatted);
                        });
                },
                failAfterPartial);
        };

        auto doLogDenied = [this, svc, path, iface, logValue, op, fallback, doZoneIcmp,
                            failAfterPartial]() {
            SecurityInternal::sendInteractiveSystemCall(
                this, svc, path, iface, QStringLiteral("setLogDenied"), {logValue}, op, fallback,
                [doZoneIcmp](const QDBusMessage &) { doZoneIcmp(); },
                [doZoneIcmp, failAfterPartial](const QDBusError &err, const QString &formatted) {
                    if (dbusErrorContains(err, QLatin1String("ALREADY_SET"))) {
                        doZoneIcmp();
                        return;
                    }
                    failAfterPartial(err, formatted);
                });
        };

        SecurityInternal::sendInteractiveSystemCall(
            this, svc, path, iface, QStringLiteral("setDefaultZone"), {targetZone}, op, fallback,
            [doLogDenied](const QDBusMessage &) { doLogDenied(); },
            [this, op, doLogDenied](const QDBusError &err, const QString &formatted) {
                if (dbusErrorContains(err, QLatin1String("ZONE_ALREADY_SET"))) {
                    doLogDenied();
                    return;
                }
                emit operationFinished(op, false, formatted);
            });
        return;
    }

    if (be == QLatin1String("ufw")) {
        SecurityInternal::sendInteractiveSystemCall(
            this, QString::fromLatin1(kSysHelperService),
            QString::fromLatin1(kSysHelperPath),
            QString::fromLatin1(kSysHelperInterface),
            QStringLiteral("SetUfwOptions"),
            {blockAll, stealth, logging},
            op, fallback,
            [this, op](const QDBusMessage &) {
                emit firewallChanged();
                emit operationFinished(op, true, QString());
            },
            [this, blockAll, stealth, logging, op, fallback](
                const QDBusError &err, const QString &formatted) {
                if (LerpDBus::isServiceUnavailable(err)) {
                    static const QString kUfwOptionsScript = QStringLiteral(
                        "set -e\n"
                        "if [ \"$1\" = \"1\" ]; then ufw default deny incoming; else ufw default allow incoming; fi\n"
                        "if [ \"$3\" = \"1\" ]; then ufw logging low; else ufw logging off; fi\n"
                        "if [ -w /etc/ufw/before.rules ]; then\n"
                        "  if [ \"$2\" = \"1\" ]; then\n"
                        "    sed -i '/-A ufw-before-input -p icmp --icmp-type echo-request -j/s/ACCEPT/DROP/' /etc/ufw/before.rules\n"
                        "  else\n"
                        "    sed -i '/-A ufw-before-input -p icmp --icmp-type echo-request -j/s/DROP/ACCEPT/' /etc/ufw/before.rules\n"
                        "  fi\n"
                        "fi\n"
                        "ufw reload\n");

                    runPkexec({QStringLiteral("/bin/sh"), QStringLiteral("-c"), kUfwOptionsScript,
                               QStringLiteral("ufw-opts"),
                               blockAll ? QStringLiteral("1") : QStringLiteral("0"),
                               stealth ? QStringLiteral("1") : QStringLiteral("0"),
                               logging ? QStringLiteral("1") : QStringLiteral("0")},
                              op, fallback);
                    return;
                }
                emit operationFinished(op, false, formatted);
            });
        return;
    }

    emit operationFinished(op, false, QStringLiteral("No supported firewall backend."));
}
