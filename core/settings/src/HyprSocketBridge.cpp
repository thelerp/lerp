#include "HyprSocketBridge.h"

#include "ConfigStore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QMetaObject>
#include <QSocketNotifier>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

Q_LOGGING_CATEGORY(lcHyprBridge, "settingscore.hyprbridge")

namespace SettingsCore {
namespace {

constexpr int kMaxLuaPayloadBytes = 64 * 1024;

QString resolveRuntimeHyprDir()
{
    QString runtimeDir = qEnvironmentVariable("XDG_RUNTIME_DIR").trimmed();
    if (runtimeDir.isEmpty())
        runtimeDir = QStringLiteral("/run/user/%1").arg(::geteuid());
    return runtimeDir + QStringLiteral("/hypr");
}

bool connectUnixNonBlocking(const QString &path, int *fdOut, int timeoutMs, QString *errOut)
{
    if (fdOut)
        *fdOut = -1;
    const QByteArray enc = QFile::encodeName(path);
    if (static_cast<size_t>(enc.size()) >= sizeof(sockaddr_un::sun_path)) {
        if (errOut)
            *errOut = QStringLiteral("socket path too long");
        return false;
    }

    int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        if (errOut)
            *errOut = QString::fromLocal8Bit(std::strerror(errno));
        return false;
    }

    struct sockaddr_un addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, enc.constData(), static_cast<size_t>(enc.size()));

    if (::connect(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0) {
        if (errno != EINPROGRESS) {
            if (errOut)
                *errOut = QString::fromLocal8Bit(std::strerror(errno));
            ::close(fd);
            return false;
        }
        struct pollfd pfd{fd, POLLOUT, 0};
        int rc = 0;
        do {
            rc = ::poll(&pfd, 1, timeoutMs);
        } while (rc < 0 && errno == EINTR);
        if (rc <= 0) {
            if (errOut)
                *errOut = QStringLiteral("connect timed out");
            ::close(fd);
            return false;
        }
        int soErr = 0;
        socklen_t soLen = sizeof(soErr);
        if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &soErr, &soLen) != 0 || soErr != 0) {
            if (errOut)
                *errOut = QString::fromLocal8Bit(std::strerror(soErr ? soErr : errno));
            ::close(fd);
            return false;
        }
    }

    if (fdOut)
        *fdOut = fd;
    else
        ::close(fd);
    return true;
}

void deepMergeJson(QJsonObject &dst, const QJsonObject &src)
{
    for (auto it = src.constBegin(); it != src.constEnd(); ++it) {
        if (it.value().isObject() && dst.value(it.key()).isObject()) {
            QJsonObject nested = dst.value(it.key()).toObject();
            deepMergeJson(nested, it.value().toObject());
            dst.insert(it.key(), nested);
        } else {
            dst.insert(it.key(), it.value());
        }
    }
}

QString socket1PathFor(const QString &runtimeHyprDir, const QString &sig)
{
    return runtimeHyprDir + QLatin1Char('/') + sig + QStringLiteral("/.socket.sock");
}

bool probeSocket1At(const QString &runtimeHyprDir, const QString &sig)
{
    if (sig.isEmpty())
        return false;
    int fd = -1;
    if (!connectUnixNonBlocking(socket1PathFor(runtimeHyprDir, sig), &fd, 150, nullptr))
        return false;
    ::close(fd);
    return true;
}

QString discoverLiveSignatureAt(const QString &runtimeHyprDir)
{
    const QString envSig = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE").trimmed();
    if (!envSig.isEmpty() && probeSocket1At(runtimeHyprDir, envSig))
        return envSig;

    QDir dir(runtimeHyprDir);
    if (!dir.exists())
        return {};

    const QFileInfoList entries =
        dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);
    for (const QFileInfo &entry : entries) {
        const QString candidate = entry.fileName();
        if (probeSocket1At(runtimeHyprDir, candidate))
            return candidate;
    }
    return {};
}

bool sendSocket1Blocking(const QString &runtimeHyprDir, const QString &signatureHint,
                         const QByteArray &command, QByteArray *replyOut,
                         QString *errorOut, int timeoutMs)
{
    if (replyOut)
        replyOut->clear();
    if (errorOut)
        errorOut->clear();

    QString sig = signatureHint;
    if (sig.isEmpty() || !probeSocket1At(runtimeHyprDir, sig)) {
        sig = discoverLiveSignatureAt(runtimeHyprDir);
        if (sig.isEmpty()) {
            if (errorOut)
                *errorOut = QStringLiteral("no live hyprlerp instance found");
            return false;
        }
    }

    int fd = -1;
    if (!connectUnixNonBlocking(socket1PathFor(runtimeHyprDir, sig), &fd,
                                std::min(timeoutMs, 500), errorOut)) {
        return false;
    }

    qsizetype sent = 0;
    while (sent < command.size()) {
        struct pollfd pfd{fd, POLLOUT, 0};
        int rc = 0;
        do {
            rc = ::poll(&pfd, 1, timeoutMs);
        } while (rc < 0 && errno == EINTR);
        if (rc <= 0) {
            if (errorOut)
                *errorOut = QStringLiteral("socket1 write timeout");
            ::close(fd);
            return false;
        }
        ssize_t n = ::send(fd, command.constData() + sent,
                           static_cast<size_t>(command.size() - sent), MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
                continue;
            if (errorOut)
                *errorOut = QString::fromLocal8Bit(std::strerror(errno));
            ::close(fd);
            return false;
        }
        sent += static_cast<qsizetype>(n);
    }

    (void)::shutdown(fd, SHUT_WR);

    QByteArray reply;
    char buf[8192];
    bool readComplete = false;
    while (reply.size() < 2 * 1024 * 1024) {
        struct pollfd pfd{fd, POLLIN, 0};
        int rc = 0;
        do {
            rc = ::poll(&pfd, 1, timeoutMs);
        } while (rc < 0 && errno == EINTR);
        if (rc == 0) {
            if (errorOut)
                *errorOut = QStringLiteral("socket1 read timeout");
            ::close(fd);
            return false;
        }
        if (rc < 0) {
            if (errorOut)
                *errorOut = QString::fromLocal8Bit(std::strerror(errno));
            ::close(fd);
            return false;
        }
        ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
                continue;
            if (errorOut)
                *errorOut = QString::fromLocal8Bit(std::strerror(errno));
            ::close(fd);
            return false;
        }
        if (n == 0) {
            readComplete = true;
            break;
        }
        reply.append(buf, static_cast<qsizetype>(n));
    }
    ::close(fd);

    if (!readComplete) {
        if (errorOut)
            *errorOut = QStringLiteral("socket1 reply exceeded 2 MiB limit");
        return false;
    }

    if (replyOut)
        *replyOut = std::move(reply);
    return true;
}

} // namespace

HyprSocketBridge::HyprSocketBridge(QObject *parent)
    : QObject(parent)
    , m_runtimeHyprDir(resolveRuntimeHyprDir())
{
    m_reconnectTimer.setSingleShot(true);
    m_reconnectTimer.setInterval(1000);
    connect(&m_reconnectTimer, &QTimer::timeout, this, &HyprSocketBridge::ensureConnected);

    m_coalesceTimer.setSingleShot(true);
    connect(&m_coalesceTimer, &QTimer::timeout, this, &HyprSocketBridge::flushPendingDeltas);
}

HyprSocketBridge::~HyprSocketBridge()
{
    stop();
}

void HyprSocketBridge::start()
{
    if (m_started)
        return;
    m_started = true;

    m_dirWatcher = new QFileSystemWatcher(this);
    if (QFileInfo::exists(m_runtimeHyprDir))
        m_dirWatcher->addPath(m_runtimeHyprDir);
    connect(m_dirWatcher, &QFileSystemWatcher::directoryChanged, this,
            &HyprSocketBridge::ensureConnected);

    ensureConnected();
}

void HyprSocketBridge::stop()
{
    m_started = false;
    m_reconnectTimer.stop();
    m_coalesceTimer.stop();
    m_pendingDeltas.clear();
    m_inFlightDomains.clear();
    stopWorker();
    disconnectSocket2();
    if (m_dirWatcher) {
        delete m_dirWatcher;
        m_dirWatcher = nullptr;
    }
}

QString HyprSocketBridge::activeSignature() const
{
    return m_signature;
}

bool HyprSocketBridge::isConnected() const
{
    return m_socket2Fd >= 0 && !m_signature.isEmpty();
}

QString HyprSocketBridge::quoteLuaLongBracket(const QString &payload)
{
    const QByteArray utf8 = payload.toUtf8();
    if (utf8.size() > kMaxLuaPayloadBytes || utf8.contains('\0'))
        return {};

    for (int eqCount = 1; eqCount <= 16; ++eqCount) {
        const QString eq(eqCount, QLatin1Char('='));
        const QString closing = QStringLiteral("]%1]").arg(eq);
        if (!payload.contains(closing)) {
            // Leading newline after '[' is stripped by Lua long-string rules;
            // JSON starts with '{' so it is never affected.
            return QStringLiteral("[%1[%2]%1]").arg(eq, payload);
        }
    }
    return {};
}

QString HyprSocketBridge::socket1Path(const QString &sig) const
{
    return socket1PathFor(m_runtimeHyprDir, sig);
}

QString HyprSocketBridge::socket2Path(const QString &sig) const
{
    return m_runtimeHyprDir + QLatin1Char('/') + sig + QStringLiteral("/.socket2.sock");
}

bool HyprSocketBridge::probeSocket1(const QString &sig) const
{
    return probeSocket1At(m_runtimeHyprDir, sig);
}

QString HyprSocketBridge::discoverLiveSignature() const
{
    return discoverLiveSignatureAt(m_runtimeHyprDir);
}

void HyprSocketBridge::ensureConnected()
{
    if (!m_started)
        return;

    if (m_dirWatcher && m_dirWatcher->directories().isEmpty()
        && QFileInfo::exists(m_runtimeHyprDir)) {
        m_dirWatcher->addPath(m_runtimeHyprDir);
    }

    if (m_socket2Fd >= 0 && !m_signature.isEmpty() && probeSocket1(m_signature)) {
        if (!m_pendingDeltas.isEmpty())
            flushPendingDeltas();
        return;
    }

    const QString sig = discoverLiveSignature();
    if (sig.isEmpty()) {
        disconnectSocket2();
        m_reconnectTimer.start();
        return;
    }

    if (sig == m_signature && m_socket2Fd >= 0) {
        if (!m_pendingDeltas.isEmpty())
            flushPendingDeltas();
        return;
    }

    disconnectSocket2();
    int fd = -1;
    if (!connectUnixNonBlocking(socket2Path(sig), &fd, 250, nullptr)) {
        m_reconnectTimer.start();
        return;
    }

    m_signature = sig;
    m_socket2Fd = fd;
    m_socket2Notifier = new QSocketNotifier(m_socket2Fd, QSocketNotifier::Read, this);
    connect(m_socket2Notifier, &QSocketNotifier::activated, this,
            &HyprSocketBridge::onSocket2Readable);
    emit compositorConnected(m_signature);
    if (!m_pendingDeltas.isEmpty())
        flushPendingDeltas();
}

void HyprSocketBridge::disconnectSocket2()
{
    const bool wasConnected = (m_socket2Fd >= 0);
    if (m_socket2Notifier) {
        m_socket2Notifier->setEnabled(false);
        m_socket2Notifier->deleteLater();
        m_socket2Notifier = nullptr;
    }
    if (m_socket2Fd >= 0) {
        ::close(m_socket2Fd);
        m_socket2Fd = -1;
    }
    m_signature.clear();
    if (wasConnected)
        emit compositorDisconnected();
}

void HyprSocketBridge::onSocket2Readable()
{
    if (m_socket2Fd < 0)
        return;

    char buf[4096];
    while (true) {
        ssize_t n = ::read(m_socket2Fd, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;
            disconnectSocket2();
            if (m_started)
                m_reconnectTimer.start();
            return;
        }
        if (n == 0) {
            disconnectSocket2();
            if (m_started)
                m_reconnectTimer.start();
            return;
        }
    }
}

void HyprSocketBridge::sendDomainDelta(const QString &domain, const QJsonObject &delta,
                                       int coalesceMs)
{
    if (!ConfigStore::isValidSafeId(domain) || delta.isEmpty()) {
        if (!domain.isEmpty() && !ConfigStore::isValidSafeId(domain))
            qCWarning(lcHyprBridge) << "rejecting unsafe domain identifier:" << domain;
        return;
    }

    QJsonObject merged = m_pendingDeltas.value(domain);
    deepMergeJson(merged, delta);
    m_pendingDeltas.insert(domain, merged);

    if (coalesceMs <= 0) {
        m_coalesceTimer.stop();
        flushPendingDeltas();
        return;
    }
    if (!m_coalesceTimer.isActive())
        m_coalesceTimer.start(coalesceMs);
}

void HyprSocketBridge::ensureWorkerStarted()
{
    std::lock_guard<std::mutex> lock(m_workerMutex);
    if (m_workerThread.joinable())
        return;
    m_workerStop = false;
    m_workerThread = std::thread([this]() { workerLoop(); });
}

void HyprSocketBridge::stopWorker()
{
    {
        std::lock_guard<std::mutex> lock(m_workerMutex);
        m_workerStop = true;
        m_workerQueue.clear();
    }
    m_workerCv.notify_all();
    if (m_workerThread.joinable())
        m_workerThread.join();
}

void HyprSocketBridge::workerLoop()
{
    while (true) {
        Socket1Job job;
        {
            std::unique_lock<std::mutex> lock(m_workerMutex);
            m_workerCv.wait(lock, [this]() { return m_workerStop || !m_workerQueue.empty(); });
            if (m_workerStop)
                return;
            job = std::move(m_workerQueue.front());
            m_workerQueue.pop_front();
        }

        QByteArray reply;
        QString err;
        const bool ok = sendSocket1Blocking(m_runtimeHyprDir, job.signatureHint,
                                            job.command, &reply, &err, job.timeoutMs);
        if (!job.domain.isEmpty()) {
            if (!ok)
                qCDebug(lcHyprBridge) << "async eval patch deferred for" << job.domain << ":" << err;
            const QString domain = job.domain;
            const QJsonObject delta = job.delta;
            QMetaObject::invokeMethod(
                this,
                [this, domain, delta, ok]() { onDeltaJobFinished(domain, delta, ok); },
                Qt::QueuedConnection);
        }
    }
}

void HyprSocketBridge::onDeltaJobFinished(const QString &domain, const QJsonObject &delta, bool ok)
{
    m_inFlightDomains.remove(domain);
    if (!m_started)
        return;

    if (!ok) {
        // Merge failed older delta UNDERNEATH any newer edits that arrived while in flight.
        QJsonObject requeued = delta;
        if (m_pendingDeltas.contains(domain))
            deepMergeJson(requeued, m_pendingDeltas.value(domain));
        m_pendingDeltas.insert(domain, requeued);
        if (!m_reconnectTimer.isActive())
            m_reconnectTimer.start();
        return;
    }

    if (m_pendingDeltas.contains(domain))
        flushPendingDeltas();
}

void HyprSocketBridge::sendSocket1Async(const QByteArray &command, int timeoutMs)
{
    if (command.isEmpty())
        return;
    ensureWorkerStarted();
    {
        std::lock_guard<std::mutex> lock(m_workerMutex);
        if (m_workerQueue.size() < 64) {
            m_workerQueue.push_back(Socket1Job{
                QString(), QJsonObject(), command, m_signature, timeoutMs});
        }
    }
    m_workerCv.notify_one();
}

void HyprSocketBridge::flushPendingDeltas()
{
    if (m_pendingDeltas.isEmpty())
        return;

    // Dispatch at most ONE in-flight delta job per domain so newer edits stay coalesced
    // in m_pendingDeltas and can never be inverted or reverted by an older failed job.
    QHash<QString, QJsonObject> ready;
    for (auto it = m_pendingDeltas.begin(); it != m_pendingDeltas.end(); ) {
        if (m_inFlightDomains.contains(it.key())) {
            ++it;
            continue;
        }
        ready.insert(it.key(), it.value());
        m_inFlightDomains.insert(it.key());
        it = m_pendingDeltas.erase(it);
    }
    if (ready.isEmpty())
        return;

    ensureWorkerStarted();
    bool enqueued = false;
    {
        std::lock_guard<std::mutex> lock(m_workerMutex);
        for (auto it = ready.constBegin(); it != ready.constEnd(); ++it) {
            if (!ConfigStore::isValidSafeId(it.key())) {
                qCWarning(lcHyprBridge) << "skipping unsafe domain identifier:" << it.key();
                m_inFlightDomains.remove(it.key());
                continue;
            }
            const QString json = QString::fromUtf8(
                QJsonDocument(it.value()).toJson(QJsonDocument::Compact));
            const QString quoted = quoteLuaLongBracket(json);
            if (quoted.isEmpty()) {
                qCWarning(lcHyprBridge) << "skipping oversized/invalid delta for" << it.key();
                m_inFlightDomains.remove(it.key());
                continue;
            }
            const QString cmd = QStringLiteral(
                "eval if _G.lerp_apply and _G.lerp_apply.patch then "
                "_G.lerp_apply.patch(\"%1\", %2) end")
                .arg(it.key(), quoted);
            m_workerQueue.push_back(Socket1Job{
                it.key(), it.value(), cmd.toUtf8(), m_signature, 800});
            enqueued = true;
        }
    }
    if (enqueued)
        m_workerCv.notify_one();
}

bool HyprSocketBridge::sendSocket1(const QByteArray &command, QByteArray *replyOut,
                                   QString *errorOut, int timeoutMs)
{
    return sendSocket1Blocking(m_runtimeHyprDir, m_signature, command, replyOut, errorOut, timeoutMs);
}

} // namespace SettingsCore
