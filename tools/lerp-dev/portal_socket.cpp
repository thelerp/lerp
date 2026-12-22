#include "portal_socket.h"
#include "util.h"

#include <QDir>
#include <QJsonDocument>

#include <cerrno>
#include <cstring>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

namespace {
constexpr qsizetype kMaxReplyBytes = 256 * 1024;
} // namespace

void ScopedFd::close()
{
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }
}

QString getPortalRuntimeDir()
{
    const QString xdg = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (!xdg.isEmpty())
        return xdg;
    const QString fallback = cacheHome() + QStringLiteral("/lerp/runtime");
    QDir().mkpath(fallback);
    ::chmod(fallback.toUtf8().constData(), 0700);
    return fallback;
}

ScopedFd connectPortalSocket(int timeoutSec)
{
    const QByteArray sockBytes =
        (getPortalRuntimeDir() + QStringLiteral("/lerp-globalshortcuts.sock")).toUtf8();

    struct stat st {};
    if (::lstat(sockBytes.constData(), &st) != 0
        || !S_ISSOCK(st.st_mode)
        || st.st_uid != ::getuid()) {
        return {};
    }

    struct sockaddr_un addr {};
    if (static_cast<size_t>(sockBytes.size()) >= sizeof(addr.sun_path))
        return {};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, sockBytes.constData(), static_cast<size_t>(sockBytes.size()) + 1);

    ScopedFd sock(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
    if (!sock.valid())
        return {};

    struct timeval tv {};
    tv.tv_sec = timeoutSec;
    ::setsockopt(sock.fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(sock.fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    if (::connect(sock.fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0)
        return {};

#ifdef SO_PEERCRED
    struct ucred cred {};
    socklen_t credLen = sizeof(cred);
    if (::getsockopt(sock.fd, SOL_SOCKET, SO_PEERCRED, &cred, &credLen) != 0
        || cred.uid != ::getuid()) {
        return {};
    }
#endif

    return sock;
}

bool sendPortalMessage(int fd, const QJsonObject &payload)
{
    const QByteArray wire = QJsonDocument(payload).toJson(QJsonDocument::Compact) + '\n';
    qsizetype sent = 0;
    while (sent < wire.size()) {
        const ssize_t n = ::send(fd, wire.constData() + sent,
                                 static_cast<size_t>(wire.size() - sent), MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return false;
        }
        sent += n;
    }
    return true;
}

PortalReadStatus readPortalReply(int fd,
                                 const QString &expectedType,
                                 const QString &expectedReqId,
                                 QJsonObject *outMsg)
{
    QByteArray buf;
    char chunk[4096];
    for (;;) {
        const ssize_t n = ::recv(fd, chunk, sizeof(chunk), 0);
        if (n == 0)
            return PortalReadStatus::Eof;
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return PortalReadStatus::Error;
        }
        buf.append(chunk, static_cast<qsizetype>(n));
        for (;;) {
            const qsizetype nl = buf.indexOf('\n');
            if (nl < 0)
                break;
            const QByteArray line = buf.left(nl).trimmed();
            buf.remove(0, nl + 1);
            if (line.isEmpty())
                continue;
            QJsonParseError perr;
            const QJsonDocument doc = QJsonDocument::fromJson(line, &perr);
            if (perr.error != QJsonParseError::NoError || !doc.isObject())
                return PortalReadStatus::Error;
            const QJsonObject msg = doc.object();
            if (msg.value(QStringLiteral("type")).toString() == expectedType
                && msg.value(QStringLiteral("requestId")).toString() == expectedReqId) {
                if (outMsg)
                    *outMsg = msg;
                return PortalReadStatus::Matched;
            }
        }
        if (buf.size() > kMaxReplyBytes)
            return PortalReadStatus::Error;
    }
}

bool execHelperBinary(const QString &binary, const QStringList &args)
{
    std::vector<QByteArray> storage;
    storage.reserve(static_cast<size_t>(args.size()) + 1);
    storage.push_back(binary.toUtf8());
    for (const QString &a : args)
        storage.push_back(a.toUtf8());

    std::vector<char *> argv;
    argv.reserve(storage.size() + 1);
    for (QByteArray &b : storage)
        argv.push_back(b.data());
    argv.push_back(nullptr);

    ::execv(storage[0].constData(), argv.data());
    return false;
}
