#include "share_picker.h"
#include "io.h"
#include "util.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QUuid>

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

struct ScopedFd {
    int fd = -1;
    ~ScopedFd() { close(); }
    void close()
    {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }
};

QJsonArray parseWindows(const QString &raw)
{
    QJsonArray out;
    for (QString chunk : raw.split(QStringLiteral("[HE>]"))) {
        chunk = chunk.trimmed();
        if (chunk.isEmpty())
            continue;
        const qsizetype hc = chunk.indexOf(QStringLiteral("[HC>]"));
        if (hc >= 0)
            chunk = chunk.mid(hc + 5);
        const QStringList parts = chunk.split(QStringLiteral("[HT>]"));
        if (parts.size() < 3)
            continue;
        const QString winId = parts.at(0).trimmed();
        if (winId.isEmpty())
            continue;
        QString appClass = parts.at(1).trimmed();
        if (appClass.isEmpty())
            appClass = QStringLiteral("Window");
        QString title = parts.at(2).trimmed();
        if (title.isEmpty())
            title = appClass;
        const QString handle = parts.size() >= 4 ? parts.at(3).trimmed() : winId;

        out.append(QJsonObject{
            {QStringLiteral("id"), winId},
            {QStringLiteral("appClass"), appClass},
            {QStringLiteral("title"), title},
            {QStringLiteral("handle"), handle},
        });
    }
    return out;
}

QJsonArray queryMonitors()
{
    QProcess proc;
    proc.start(QStringLiteral("hyprctl"), {QStringLiteral("monitors"), QStringLiteral("-j")});
    if (!proc.waitForStarted(2000))
        return {};
    if (!proc.waitForFinished(2000)) {
        proc.kill();
        proc.waitForFinished(200);
        return {};
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0)
        return {};

    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(proc.readAllStandardOutput(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray())
        return {};

    QJsonArray out;
    for (const QJsonValue &val : doc.array()) {
        if (!val.isObject())
            continue;
        const QJsonObject m = val.toObject();
        const QString name = m.value(QStringLiteral("name")).toString();
        if (name.isEmpty())
            continue;
        QString desc = m.value(QStringLiteral("description")).toString();
        if (desc.isEmpty())
            desc = name;
        out.append(QJsonObject{
            {QStringLiteral("name"), name},
            {QStringLiteral("description"), desc},
            {QStringLiteral("width"), m.value(QStringLiteral("width")).toInt(0)},
            {QStringLiteral("height"), m.value(QStringLiteral("height")).toInt(0)},
            {QStringLiteral("refreshRate"), m.value(QStringLiteral("refreshRate")).toDouble(60.0)},
            {QStringLiteral("scale"), m.value(QStringLiteral("scale")).toDouble(1.0)},
            {QStringLiteral("focused"), m.value(QStringLiteral("focused")).toBool(false)},
        });
    }
    return out;
}

int fallbackPicker(const QStringList &args)
{
    const QString alt = QStandardPaths::findExecutable(QStringLiteral("hyprland-share-picker"));
    if (alt.isEmpty())
        return 1;
    std::vector<QByteArray> storage;
    storage.reserve(static_cast<size_t>(args.size()) + 1);
    storage.push_back(alt.toUtf8());
    for (const QString &a : args)
        storage.push_back(a.toUtf8());

    std::vector<char *> argv;
    argv.reserve(storage.size() + 1);
    for (QByteArray &b : storage)
        argv.push_back(b.data());
    argv.push_back(nullptr);

    ::execv(storage[0].constData(), argv.data());
    return 1;
}

QString getRuntimeDir()
{
    const QString xdg = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (!xdg.isEmpty())
        return xdg;
    const QString fallback = cacheHome() + QStringLiteral("/lerp/runtime");
    QDir().mkpath(fallback);
    ::chmod(fallback.toUtf8().constData(), 0700);
    return fallback;
}

} // namespace

int sharePickerMain(const QStringList &args)
{
    const QByteArray sockBytes = (getRuntimeDir() + QStringLiteral("/lerp-globalshortcuts.sock")).toUtf8();

    struct stat st {};
    if (::lstat(sockBytes.constData(), &st) != 0
        || !S_ISSOCK(st.st_mode)
        || st.st_uid != ::getuid()) {
        return fallbackPicker(args);
    }

    struct sockaddr_un addr {};
    if (static_cast<size_t>(sockBytes.size()) >= sizeof(addr.sun_path))
        return fallbackPicker(args);
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, sockBytes.constData(), static_cast<size_t>(sockBytes.size()) + 1);

    ScopedFd sock{::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0)};
    if (sock.fd < 0)
        return fallbackPicker(args);

    struct timeval tv {};
    tv.tv_sec = 300;
    ::setsockopt(sock.fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(sock.fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    if (::connect(sock.fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0)
        return fallbackPicker(args);

#ifdef SO_PEERCRED
    struct ucred cred {};
    socklen_t credLen = sizeof(cred);
    if (::getsockopt(sock.fd, SOL_SOCKET, SO_PEERCRED, &cred, &credLen) != 0
        || cred.uid != ::getuid()) {
        return fallbackPicker(args);
    }
#endif

    const bool allowRestore = args.contains(QStringLiteral("-r"))
        || args.contains(QStringLiteral("--allow-restore"));
    const QString reqId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QJsonObject payload{
        {QStringLiteral("type"), QStringLiteral("screencast_prompt")},
        {QStringLiteral("requestId"), reqId},
        {QStringLiteral("appName"), qEnvironmentVariable("XDPH_APP_NAME")},
        {QStringLiteral("allowRestore"), allowRestore},
        {QStringLiteral("monitors"), queryMonitors()},
        {QStringLiteral("windows"), parseWindows(qEnvironmentVariable("XDPH_WINDOW_SHARING_LIST"))},
    };

    const QByteArray wire = QJsonDocument(payload).toJson(QJsonDocument::Compact) + '\n';
    qsizetype sent = 0;
    while (sent < wire.size()) {
        const ssize_t n = ::send(sock.fd, wire.constData() + sent,
                                 static_cast<size_t>(wire.size() - sent), MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return fallbackPicker(args);
        }
        sent += n;
    }

    QByteArray buf;
    char chunk[4096];
    for (;;) {
        const ssize_t n = ::recv(sock.fd, chunk, sizeof(chunk), 0);
        if (n == 0)
            return 1;
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return fallbackPicker(args);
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
                return fallbackPicker(args);
            const QJsonObject msg = doc.object();
            if (msg.value(QStringLiteral("type")).toString() == QLatin1String("screencast_result")
                && msg.value(QStringLiteral("requestId")).toString() == reqId) {
                const bool accepted = msg.value(QStringLiteral("accepted")).toBool(false);
                const QString selection = msg.value(QStringLiteral("selection")).toString();
                if (accepted && !selection.isEmpty()) {
                    out() << selection << '\n';
                    out().flush();
                    return 0;
                }
                return 1;
            }
        }
        if (buf.size() > kMaxReplyBytes)
            return fallbackPicker(args);
    }
}
