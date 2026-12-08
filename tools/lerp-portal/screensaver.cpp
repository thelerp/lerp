#include "screensaver.h"
#include "stores.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QStandardPaths>

#include <chrono>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr qsizetype kMaxSocket2BufBytes = 256 * 1024;
constexpr qsizetype kSocket2ReadChunkBytes = 32 * 1024;

QString lockScriptPath()
{
    return PortalStores::configDir() + QStringLiteral("/quickshell/LerpLock/lock-via-ipc.sh");
}

} // namespace

void ScreenSaverService::closeFd(int &fd)
{
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }
}

double ScreenSaverService::monotonicSec()
{
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return std::chrono::duration<double>(now).count();
}

bool ScreenSaverService::probeLockActive(int timeoutMs)
{
    const QString status = PortalStores::hyprRequest(QStringLiteral("locked"), timeoutMs);
    if (status == QLatin1String("true"))
        return true;
    if (status == QLatin1String("false"))
        return false;

    if (QFileInfo::exists(PortalStores::runtimeDir() + QStringLiteral("/lerp-lock/locked")))
        return true;

    const uid_t uid = ::getuid();
    const QDir procDir(QStringLiteral("/proc"));
    const QStringList entries = procDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &name : entries) {
        bool isPid = false;
        name.toUInt(&isPid);
        if (!isPid)
            continue;
        const QString pidPath = QStringLiteral("/proc/") + name;
        struct stat st {};
        if (::stat(pidPath.toUtf8().constData(), &st) != 0 || st.st_uid != uid)
            continue;
        QFile f(pidPath + QStringLiteral("/cmdline"));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QByteArray raw = f.readAll();
        const QList<QByteArray> parts = raw.split('\0');
        QStringList args;
        for (const QByteArray &p : parts) {
            if (!p.isEmpty())
                args.append(QString::fromUtf8(p));
        }
        if (args.isEmpty() || !args.contains(QStringLiteral("LerpLock")))
            continue;
        const QString exe = QFileInfo(args.first()).fileName();
        if (exe == QLatin1String("qs") || exe == QLatin1String("quickshell"))
            return true;
    }
    return false;
}

ScreenSaverService::ScreenSaverService(ScreenSaverTransport *transport,
                                       LogindBridge *logind,
                                       QObject *parent)
    : QObject(parent)
    , m_transport(transport)
    , m_logind(logind)
{
    if (m_transport) {
        m_transport->subscribeNameOwnerChanged(
            [this](const QString &name, const QString &oldOwner, const QString &newOwner) {
                onNameOwnerChanged(name, oldOwner, newOwner);
            });
    }

    if (m_logind) {
        m_logind->subscribePrepareForSleep([this](bool active) {
            onPrepareForSleep(active);
        });
        acquireSleepInhibit();
    }

    connectHyprSocket2();
    m_s2ReconnectTimer.setInterval(5000);
    connect(&m_s2ReconnectTimer, &QTimer::timeout, this, &ScreenSaverService::ensureSocket2Connected);
    m_s2ReconnectTimer.start();
}

ScreenSaverService::~ScreenSaverService()
{
    m_s2ReconnectTimer.stop();
    dropHyprSocket2();
    releaseSleepInhibit();
    for (auto it = m_inhibitors.begin(); it != m_inhibitors.end(); ++it)
        closeFd(it->fd);
    m_inhibitors.clear();
}

bool ScreenSaverService::connectHyprSocket2()
{
    if (m_s2Sock != nullptr)
        return true;

    const QStringList candidates = PortalStores::candidateHyprSockets(QStringLiteral(".socket2.sock"));
    for (const QString &sockPath : candidates) {
        auto *sock = new QLocalSocket(this);
        sock->connectToServer(sockPath);
        if (sock->state() != QLocalSocket::ConnectedState && !sock->waitForConnected(200)) {
            sock->deleteLater();
            continue;
        }
        if (!PortalStores::verifyPeerUid(static_cast<int>(sock->socketDescriptor()))) {
            sock->abort();
            sock->deleteLater();
            continue;
        }
        m_s2Sock = sock;
        m_s2Buf.clear();
        connect(m_s2Sock, &QLocalSocket::readyRead, this, &ScreenSaverService::onSocket2ReadyRead);
        connect(m_s2Sock, &QLocalSocket::disconnected, this, &ScreenSaverService::onSocket2Disconnected);
        connect(m_s2Sock, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError) {
            dropHyprSocket2();
        });
        return true;
    }
    return false;
}

void ScreenSaverService::ensureSocket2Connected()
{
    if (m_s2Sock == nullptr)
        connectHyprSocket2();
}

void ScreenSaverService::dropHyprSocket2()
{
    if (m_s2Sock != nullptr) {
        QLocalSocket *old = m_s2Sock;
        m_s2Sock = nullptr;
        old->disconnect(this);
        old->abort();
        old->deleteLater();
    }
    m_s2Buf.clear();
    m_s2HasState = false;
}

void ScreenSaverService::onSocket2ReadyRead()
{
    while (m_s2Sock != nullptr && m_s2Sock->bytesAvailable() > 0) {
        const QByteArray chunk = m_s2Sock->read(kSocket2ReadChunkBytes);
        if (chunk.isEmpty())
            break;
        m_s2Buf.append(chunk);
        while (m_s2Sock != nullptr) {
            const qsizetype nl = m_s2Buf.indexOf('\n');
            if (nl < 0)
                break;
            const QString text = QString::fromUtf8(m_s2Buf.left(nl)).trimmed();
            m_s2Buf.remove(0, nl + 1);
            const qsizetype sep = text.indexOf(QStringLiteral(">>"));
            if (sep < 0)
                continue;
            const QString event = text.left(sep);
            const QString data = text.mid(sep + 2).trimmed().toLower();
            if (event == QLatin1String("sessionlock")
                || event == QLatin1String("locked")
                || event == QLatin1String("lock")) {
                if (data == QLatin1String("1") || data == QLatin1String("true")) {
                    m_s2HasState = true;
                    setLockActive(true);
                } else if (data == QLatin1String("0") || data == QLatin1String("false")) {
                    m_s2HasState = true;
                    setLockActive(false);
                }
            }
        }
        if (m_s2Sock != nullptr && m_s2Buf.size() > kMaxSocket2BufBytes) {
            PortalStores::portalLog(QStringLiteral("Hyprland socket2 buffer exceeded 256 KiB without newline; reconnecting"));
            dropHyprSocket2();
            QTimer::singleShot(250, this, &ScreenSaverService::ensureSocket2Connected);
            return;
        }
    }
}

void ScreenSaverService::onSocket2Disconnected()
{
    dropHyprSocket2();
}

void ScreenSaverService::setLockActive(bool active)
{
    const double now = monotonicSec();
    m_lockActiveTs = now;
    if (active != m_lockActive) {
        m_lockActive = active;
        m_activeSince = active ? now : -1.0;
        if (m_transport)
            m_transport->emitActiveChanged(active);
    }
    if (active && m_sleepLockWaitCb) {
        auto cb = std::move(m_sleepLockWaitCb);
        m_sleepLockWaitCb = nullptr;
        cb(0);
    }
}

bool ScreenSaverService::getLockActive()
{
    const double now = monotonicSec();
    if ((m_s2Sock != nullptr && m_s2HasState)
        || (m_lockActiveTs > 0.0 && (now - m_lockActiveTs) < kCacheTtlSec)) {
        return m_lockActive;
    }
    setLockActive(probeLockActive(150));
    return m_lockActive;
}

void ScreenSaverService::acquireSleepInhibit()
{
    if (!m_logind || m_sleepInhibitFd >= 0 || m_sleepInhibitPending)
        return;
    m_sleepInhibitPending = true;
    QPointer<ScreenSaverService> guard(this);
    m_logind->inhibitAsync(
        QStringLiteral("sleep"),
        QStringLiteral("Lerp"),
        QStringLiteral("Lock screen before suspend"),
        QStringLiteral("delay"),
        [guard](int fd) {
            if (!guard) {
                if (fd >= 0)
                    ::close(fd);
                return;
            }
            guard->m_sleepInhibitPending = false;
            if (fd < 0)
                return;
            if (guard->m_sleepLockInFlight) {
                ::close(fd);
                return;
            }
            guard->releaseSleepInhibit();
            guard->m_sleepInhibitFd = fd;
        });
}

void ScreenSaverService::releaseSleepInhibit()
{
    closeFd(m_sleepInhibitFd);
}

void ScreenSaverService::lockBeforeSleep(int gen)
{
    auto done = std::make_shared<bool>(false);
    QPointer<ScreenSaverService> guard(this);

    auto finish = [guard, done, gen](int rc) {
        if (!guard || *done || gen != guard->m_sleepGen)
            return;
        *done = true;
        guard->m_sleepLockWaitCb = nullptr;
        guard->m_sleepLockInFlight = false;
        if (rc == 0)
            guard->setLockActive(true);
        guard->releaseSleepInhibit();
    };

    const QString script = lockScriptPath();
    if (QFileInfo(script).isFile()) {
        PortalStores::runAsync({QStringLiteral("sh"), script, QStringLiteral("--wait")},
                               kSleepLockTimeoutMs,
                               finish);
        return;
    }

    auto isLockedNow = [this]() -> bool {
        return (m_s2HasState && m_lockActive) || probeLockActive(100);
    };

    if (isLockedNow()) {
        finish(0);
        return;
    }

    if (PortalStores::hyprRequest(QStringLiteral("dispatch locksession"), 250) != QLatin1String("ok")
        && !QStandardPaths::findExecutable(QStringLiteral("qs")).isEmpty()) {
        PortalStores::runAsync({QStringLiteral("qs"), QStringLiteral("-c"), QStringLiteral("LerpLock")}, 0);
    }

    const double deadline = monotonicSec() + (kSleepLockTimeoutMs / 1000.0);
    m_sleepLockWaitCb = finish;

    auto *pollTimer = new QTimer(this);
    pollTimer->setInterval(kSleepLockPollMs);
    connect(pollTimer, &QTimer::timeout, this, [guard, done, gen, deadline, finish, pollTimer]() {
        if (!guard || *done || gen != guard->m_sleepGen) {
            pollTimer->stop();
            pollTimer->deleteLater();
            return;
        }
        const bool locked = (guard->m_s2HasState && guard->m_lockActive) || probeLockActive(100);
        if (locked) {
            pollTimer->stop();
            pollTimer->deleteLater();
            finish(0);
            return;
        }
        if (monotonicSec() >= deadline) {
            PortalStores::portalLog(
                QStringLiteral("fallback sleep lock timed out before lock surface activated"));
            pollTimer->stop();
            pollTimer->deleteLater();
            finish(1);
        }
    });
    pollTimer->start();
}

void ScreenSaverService::wakeDisplays()
{
    if (!QStandardPaths::findExecutable(QStringLiteral("hyprctl")).isEmpty()) {
        PortalStores::runAsync(
            {QStringLiteral("hyprctl"), QStringLiteral("dispatch"),
             QStringLiteral("hl.dsp.dpms({ action = \"on\" })")},
            2000);
    }
}

void ScreenSaverService::onPrepareForSleep(bool active)
{
    if (active) {
        if (m_sleepLockInFlight)
            return;
        ++m_sleepGen;
        m_sleepLockInFlight = true;
        lockBeforeSleep(m_sleepGen);
    } else {
        ++m_sleepGen;
        m_sleepLockWaitCb = nullptr;
        m_sleepLockInFlight = false;
        releaseSleepInhibit();
        acquireSleepInhibit();
        wakeDisplays();
    }
}

void ScreenSaverService::onNameOwnerChanged(const QString &name,
                                            const QString &,
                                            const QString &newOwner)
{
    if (!newOwner.isEmpty())
        return;
    const QList<quint32> cookies = m_inhibitors.keys();
    for (quint32 cookie : cookies) {
        const auto it = m_inhibitors.constFind(cookie);
        if (it != m_inhibitors.constEnd() && it->sender == name)
            releaseCookie(cookie);
    }
}

void ScreenSaverService::acquireIdleFdAsync(quint32 cookie,
                                            const QString &app,
                                            const QString &reason)
{
    if (!m_logind)
        return;
    QPointer<ScreenSaverService> guard(this);
    m_logind->inhibitAsync(
        QStringLiteral("idle"),
        app.isEmpty() ? QStringLiteral("Application") : app,
        reason.isEmpty() ? QStringLiteral("Inhibited") : reason,
        QStringLiteral("block"),
        [guard, cookie](int fd) {
            if (fd < 0)
                return;
            if (!guard) {
                ::close(fd);
                return;
            }
            auto it = guard->m_inhibitors.find(cookie);
            if (it == guard->m_inhibitors.end()) {
                ::close(fd);
                return;
            }
            closeFd(it->fd);
            it->fd = fd;
        });
}

void ScreenSaverService::releaseCookie(quint32 cookie)
{
    auto it = m_inhibitors.find(cookie);
    if (it == m_inhibitors.end())
        return;
    closeFd(it->fd);
    m_inhibitors.erase(it);
}

void ScreenSaverService::triggerLock()
{
    if (PortalStores::hyprRequest(QStringLiteral("dispatch locksession"), 250) == QLatin1String("ok")) {
        setLockActive(true);
        return;
    }
    const QString script = lockScriptPath();
    QPointer<ScreenSaverService> guard(this);
    if (QFileInfo(script).isFile()) {
        PortalStores::runAsync({QStringLiteral("sh"), script}, 0, [guard](int rc) {
            if (guard && rc == 0)
                guard->setLockActive(true);
        });
    } else if (!QStandardPaths::findExecutable(QStringLiteral("qs")).isEmpty()) {
        setLockActive(true);
        PortalStores::runAsync(
            {QStringLiteral("qs"), QStringLiteral("-c"), QStringLiteral("LerpLock")},
            0,
            [guard](int) {
                if (guard)
                    guard->setLockActive(false);
            });
    }
}

void ScreenSaverService::handleCall(const QString &sender,
                                    const QString &method,
                                    const QVariantList &args,
                                    const PortalInvocationPtr &inv)
{
    if (method == QLatin1String("Inhibit")) {
        if (args.size() < 2) {
            inv->returnError(QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"), method);
            return;
        }
        if (m_inhibitors.size() >= kMaxInhibitorsTotal) {
            inv->returnError(QStringLiteral("org.freedesktop.DBus.Error.LimitsExceeded"),
                             QStringLiteral("Maximum total ScreenSaver inhibitors reached"));
            return;
        }
        int senderCount = 0;
        for (auto it = m_inhibitors.constBegin(); it != m_inhibitors.constEnd(); ++it) {
            if (it->sender == sender)
                ++senderCount;
        }
        if (senderCount >= kMaxInhibitorsPerSender) {
            inv->returnError(QStringLiteral("org.freedesktop.DBus.Error.LimitsExceeded"),
                             QStringLiteral("Maximum ScreenSaver inhibitors per sender reached"));
            return;
        }
        const QString app = args.at(0).toString();
        const QString reason = args.at(1).toString();
        const quint32 cookie = m_nextCookie++;
        m_inhibitors.insert(cookie, {sender, -1});
        acquireIdleFdAsync(cookie, app, reason);
        inv->returnValue({QVariant::fromValue<quint32>(cookie)});
    } else if (method == QLatin1String("UnInhibit")) {
        if (args.isEmpty()) {
            inv->returnError(QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"), method);
            return;
        }
        const quint32 cookie = args.at(0).toUInt();
        const auto it = m_inhibitors.constFind(cookie);
        if (it != m_inhibitors.constEnd() && it->sender != sender) {
            inv->returnError(QStringLiteral("org.freedesktop.DBus.Error.AccessDenied"),
                             QStringLiteral("Cannot uninhibit cookie owned by another sender"));
            return;
        }
        if (it != m_inhibitors.constEnd())
            releaseCookie(cookie);
        inv->returnValue({});
    } else if (method == QLatin1String("GetActive")) {
        inv->returnValue({getLockActive()});
    } else if (method == QLatin1String("GetActiveTime")) {
        const bool active = getLockActive();
        quint32 secs = 0;
        if (active && m_activeSince >= 0.0) {
            const double diff = monotonicSec() - m_activeSince;
            secs = diff > 0.0 ? static_cast<quint32>(diff) : 0U;
        }
        inv->returnValue({QVariant::fromValue<quint32>(secs)});
    } else if (method == QLatin1String("SetActive")) {
        if (!args.isEmpty() && args.at(0).toBool())
            triggerLock();
        inv->returnValue({});
    } else if (method == QLatin1String("Lock")) {
        triggerLock();
        inv->returnValue({});
    } else if (method == QLatin1String("SimulateUserActivity")) {
        inv->returnValue({});
    } else {
        inv->returnError(QStringLiteral("org.freedesktop.DBus.Error.UnknownMethod"), method);
    }
}
