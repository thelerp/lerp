#include "stores.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonValue>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <QUuid>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

namespace PortalStores {

void portalLog(const QString &msg)
{
    const QByteArray line = "[lerp-portal] " + msg.toUtf8() + "\n";
    std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stderr);
    std::fflush(stderr);
}

QString runtimeDir()
{
    const QString xdg = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (!xdg.isEmpty())
        return xdg;
    QString cacheHome = qEnvironmentVariable("XDG_CACHE_HOME");
    if (cacheHome.isEmpty())
        cacheHome = QDir::homePath() + QStringLiteral("/.cache");
    const QString fallback = cacheHome + QStringLiteral("/lerp/runtime");
    QDir().mkpath(fallback);
    ::chmod(fallback.toUtf8().constData(), 0700);
    return fallback;
}

QString configDir()
{
    const QString xdg = qEnvironmentVariable("XDG_CONFIG_HOME");
    if (!xdg.isEmpty())
        return xdg;
    return QDir::homePath() + QStringLiteral("/.config");
}

QString shellSocketPath()
{
    return runtimeDir() + QStringLiteral("/lerp-globalshortcuts.sock");
}

namespace {

bool statOwnedSocket(const QString &path, struct stat *stOut = nullptr)
{
    struct stat st {};
    if (::lstat(path.toUtf8().constData(), &st) != 0)
        return false;
    if (!S_ISSOCK(st.st_mode) || st.st_uid != ::getuid())
        return false;
    if (stOut)
        *stOut = st;
    return true;
}

QJsonObject readJsonObjectFile(const QString &path, bool logErrors)
{
    QFile f(path);
    if (!f.exists())
        return {};
    if (!f.open(QIODevice::ReadOnly)) {
        if (logErrors)
            portalLog(QStringLiteral("failed loading %1: %2").arg(path, f.errorString()));
        return {};
    }
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        if (logErrors)
            portalLog(QStringLiteral("failed loading %1: %2").arg(path, err.errorString()));
        return {};
    }
    return doc.object();
}

} // namespace

bool isOwnedUnixSocket(const QString &path)
{
    return statOwnedSocket(path);
}

bool verifyPeerUid(int fd)
{
#ifdef SO_PEERCRED
    if (fd < 0)
        return false;
    struct ucred cred {};
    socklen_t len = sizeof(cred);
    return ::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) == 0
        && cred.uid == ::getuid();
#else
    return fd >= 0;
#endif
}

void runAsync(const QStringList &argv,
              int timeoutMs,
              std::function<void(int)> onDone)
{
    if (argv.isEmpty()) {
        if (onDone)
            onDone(1);
        return;
    }

    auto *proc = new QProcess();
    proc->setStandardOutputFile(QProcess::nullDevice());
    proc->setStandardErrorFile(QProcess::nullDevice());

    auto done = std::make_shared<bool>(false);
    QTimer *timer = nullptr;
    if (timeoutMs > 0) {
        timer = new QTimer(proc);
        timer->setSingleShot(true);
    }

    auto finish = [proc, done, timer, onDone](int rc) {
        if (*done)
            return;
        *done = true;
        if (timer)
            timer->stop();
        if (onDone)
            onDone(rc);
        if (proc->state() == QProcess::NotRunning)
            proc->deleteLater();
    };

    if (timer) {
        QObject::connect(timer, &QTimer::timeout, proc, [proc, done, timeoutMs, cmd = argv.first(), finish]() {
            if (*done)
                return;
            portalLog(QStringLiteral("%1 timed out after %2ms").arg(cmd).arg(timeoutMs));
            proc->kill();
            finish(124);
        });
    }

    QObject::connect(proc, &QProcess::finished, proc,
                     [proc, finish](int exitCode, QProcess::ExitStatus status) {
                         finish(status == QProcess::NormalExit ? exitCode : 1);
                         proc->deleteLater();
                     });
    QObject::connect(proc, &QProcess::errorOccurred, proc,
                     [proc, finish, cmd = argv.first()](QProcess::ProcessError err) {
                         if (err == QProcess::FailedToStart) {
                             portalLog(QStringLiteral("%1 failed to spawn: %2").arg(cmd, proc->errorString()));
                             finish(1);
                         }
                     });

    if (timer)
        timer->start(timeoutMs);
    proc->start(argv.first(), argv.mid(1));
}

void spawnQuiet(const QStringList &argv)
{
    runAsync(argv, 0, nullptr);
}

bool writeBytesAtomic(const QString &path, const QByteArray &payload, mode_t mode)
{
    const QFileInfo fi(path);
    if (!QDir().mkpath(fi.absolutePath()))
        return false;

    const QString tmpPath = path + QStringLiteral(".tmp.")
        + QUuid::createUuid().toString(QUuid::Id128);
    const QByteArray tmpBytes = tmpPath.toUtf8();
    const QByteArray dstBytes = path.toUtf8();

    const int fd = ::open(tmpBytes.constData(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (fd < 0)
        return false;

    bool ok = true;
    if (::fchmod(fd, mode) != 0)
        ok = false;

    qsizetype written = 0;
    while (ok && written < payload.size()) {
        const ssize_t n = ::write(fd, payload.constData() + written,
                                  static_cast<size_t>(payload.size() - written));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            ok = false;
            break;
        }
        written += n;
    }

    if (::close(fd) != 0)
        ok = false;

    if (!ok || ::rename(tmpBytes.constData(), dstBytes.constData()) != 0) {
        ::unlink(tmpBytes.constData());
        return false;
    }
    return true;
}

bool writeJsonAtomic(const QString &path, const QJsonObject &data, mode_t mode)
{
    const QByteArray payload = QJsonDocument(data).toJson(QJsonDocument::Indented);
    return writeBytesAtomic(path, payload, mode);
}

namespace {

bool readDesktopEntryNameIcon(const QString &filePath, AppInfo *out)
{
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;

    bool inDesktopEntry = false;
    QString name;
    QString icon;

    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;
        if (line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))) {
            if (inDesktopEntry)
                break;
            inDesktopEntry = (line == QLatin1String("[Desktop Entry]"));
            continue;
        }
        if (!inDesktopEntry)
            continue;
        const qsizetype eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        const QString key = line.left(eq).trimmed();
        const QString val = line.mid(eq + 1).trimmed();
        if (key == QLatin1String("Name") && name.isEmpty())
            name = val;
        else if (key == QLatin1String("Icon") && icon.isEmpty())
            icon = val;
    }

    if (name.isEmpty())
        return false;
    out->name = name;
    out->icon = icon;
    return true;
}

} // namespace

AppInfo resolveAppInfo(const QString &appId)
{
    const QString clean = appId.trimmed();
    if (clean.isEmpty())
        return {QStringLiteral("An application"), QString()};

    QString dataHome = qEnvironmentVariable("XDG_DATA_HOME");
    if (dataHome.isEmpty())
        dataHome = QDir::homePath() + QStringLiteral("/.local/share");

    const QStringList dirs = {
        dataHome + QStringLiteral("/applications"),
        QDir::homePath() + QStringLiteral("/.local/share/flatpak/exports/share/applications"),
        QStringLiteral("/var/lib/flatpak/exports/share/applications"),
        QStringLiteral("/usr/local/share/applications"),
        QStringLiteral("/usr/share/applications"),
    };

    QStringList names = {
        clean + QStringLiteral(".desktop"),
        clean.toLower() + QStringLiteral(".desktop"),
    };
    const qsizetype dot = clean.lastIndexOf(QLatin1Char('.'));
    if (dot >= 0) {
        const QString tail = clean.mid(dot + 1);
        names.append(tail + QStringLiteral(".desktop"));
        names.append(tail.toLower() + QStringLiteral(".desktop"));
    }

    for (const QString &d : dirs) {
        const QDir dir(d);
        if (!dir.exists())
            continue;
        for (const QString &fname : names) {
            const QString p = dir.filePath(fname);
            const QFileInfo fi(p);
            if (!fi.isFile())
                continue;
            AppInfo info;
            if (readDesktopEntryNameIcon(p, &info))
                return info;
        }
    }

    QString fallback = (dot >= 0 ? clean.mid(dot + 1) : clean);
    fallback.replace(QLatin1Char('-'), QLatin1Char(' '));
    fallback.replace(QLatin1Char('_'), QLatin1Char(' '));
    fallback = fallback.trimmed();
    if (fallback.isEmpty())
        return {clean, QString()};
    fallback[0] = fallback[0].toUpper();
    return {fallback, QString()};
}

QStringList candidateHyprSockets(const QString &sockName)
{
    const QString hyprDir = runtimeDir() + QStringLiteral("/hypr");
    QStringList candidates;
    QString envSock;

    const QString sig = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    if (!sig.isEmpty()) {
        const QString cand = hyprDir + QLatin1Char('/') + sig + QLatin1Char('/') + sockName;
        if (statOwnedSocket(cand)) {
            envSock = cand;
            candidates.append(cand);
        }
    }

    const QDir dir(hyprDir);
    if (dir.exists()) {
        struct TimedSock {
            qint64 mtimeNs;
            QString path;
        };
        std::vector<TimedSock> others;
        for (const QString &child : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            const QString sock = hyprDir + QLatin1Char('/') + child + QLatin1Char('/') + sockName;
            if (!envSock.isEmpty() && sock == envSock)
                continue;
            struct stat st {};
            if (statOwnedSocket(sock, &st)) {
                const qint64 ns = static_cast<qint64>(st.st_mtim.tv_sec) * 1000000000LL
                    + static_cast<qint64>(st.st_mtim.tv_nsec);
                others.push_back({ns, sock});
            }
        }
        std::sort(others.begin(), others.end(), [](const TimedSock &a, const TimedSock &b) {
            return a.mtimeNs > b.mtimeNs;
        });
        for (const auto &item : others)
            candidates.append(item.path);
    }

    return candidates;
}

QString hyprRequest(const QString &cmd, int timeoutMs)
{
    const QStringList candidates = candidateHyprSockets(QStringLiteral(".socket.sock"));
    if (candidates.isEmpty())
        return {};

    const QByteArray payload = cmd.toUtf8();
    int lastErrno = 0;

    for (const QString &sockPath : candidates) {
        const QByteArray pathBytes = sockPath.toUtf8();
        struct sockaddr_un addr {};
        if (static_cast<size_t>(pathBytes.size()) >= sizeof(addr.sun_path))
            continue;
        addr.sun_family = AF_UNIX;
        std::memcpy(addr.sun_path, pathBytes.constData(), static_cast<size_t>(pathBytes.size()) + 1);

        const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (fd < 0) {
            lastErrno = errno;
            continue;
        }

        struct timeval tv {};
        tv.tv_sec = timeoutMs / 1000;
        tv.tv_usec = (timeoutMs % 1000) * 1000;
        ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        if (::connect(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0) {
            lastErrno = errno;
            ::close(fd);
            continue;
        }
        if (!verifyPeerUid(fd)) {
            lastErrno = EACCES;
            ::close(fd);
            continue;
        }

        bool sendOk = true;
        qsizetype sent = 0;
        while (sent < payload.size()) {
            const ssize_t n = ::send(fd, payload.constData() + sent,
                                     static_cast<size_t>(payload.size() - sent), MSG_NOSIGNAL);
            if (n < 0) {
                if (errno == EINTR)
                    continue;
                lastErrno = errno;
                sendOk = false;
                break;
            }
            sent += n;
        }

        if (!sendOk) {
            ::close(fd);
            continue;
        }

        QByteArray response;
        char buf[4096];
        bool recvOk = true;
        for (;;) {
            const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
            if (n > 0) {
                response.append(buf, static_cast<qsizetype>(n));
            } else if (n == 0) {
                break;
            } else {
                if (errno == EINTR)
                    continue;
                lastErrno = errno;
                recvOk = false;
                break;
            }
        }
        ::close(fd);
        if (!recvOk)
            continue;
        return QString::fromUtf8(response).trimmed();
    }

    if (lastErrno != 0) {
        portalLog(QStringLiteral("hypr IPC error (%1): %2")
                      .arg(cmd, QString::fromLocal8Bit(std::strerror(lastErrno))));
    }
    return {};
}

void WtypeQueue::inject(const QSet<QString> &heldMods,
                        const QString &xkbKey,
                        const QString &text,
                        bool hasText)
{
    if (QStandardPaths::findExecutable(QStringLiteral("wtype")).isEmpty()) {
        portalLog(QStringLiteral("wtype not installed; skipping RemoteDesktop key event"));
        return;
    }

    QStringList argv = {QStringLiteral("wtype")};
    static const char *const kModOrder[] = {"ctrl", "alt", "shift", "logo"};
    QStringList mods;
    for (const char *m : kModOrder) {
        const QString ms = QString::fromLatin1(m);
        if (heldMods.contains(ms))
            mods.append(ms);
    }

    for (const QString &m : mods) {
        argv.append(QStringLiteral("-M"));
        argv.append(m);
    }
    if (!xkbKey.isEmpty()) {
        argv.append(QStringLiteral("-k"));
        argv.append(xkbKey);
    } else if (hasText) {
        argv.append(QStringLiteral("--"));
        argv.append(text);
    } else {
        return;
    }
    for (auto it = mods.crbegin(); it != mods.crend(); ++it) {
        argv.append(QStringLiteral("-m"));
        argv.append(*it);
    }

    if (m_queue.size() >= 64)
        m_queue.pop_front();
    m_queue.push_back(argv);
    drain();
}

WtypeQueue::~WtypeQueue()
{
    *m_alive = false;
}

void WtypeQueue::drain()
{
    if (m_busy || m_queue.empty())
        return;
    m_busy = true;
    const QStringList argv = std::move(m_queue.front());
    m_queue.pop_front();
    auto alive = m_alive;
    runAsync(argv, 1500, [this, alive](int) {
        if (!*alive)
            return;
        m_busy = false;
        drain();
    });
}

ShortcutStore::ShortcutStore(QString path)
    : m_path(std::move(path))
{
    load();
}

void ShortcutStore::load()
{
    m_apps.clear();
    const QJsonObject appsObj = readJsonObjectFile(m_path, true).value(QStringLiteral("apps")).toObject();
    for (auto it = appsObj.constBegin(); it != appsObj.constEnd(); ++it) {
        if (!it.value().isObject())
            continue;
        QMap<QString, ShortcutEntry> map;
        const QJsonObject scObj = it.value().toObject();
        for (auto sit = scObj.constBegin(); sit != scObj.constEnd(); ++sit) {
            if (!sit.value().isObject())
                continue;
            const QJsonObject entry = sit.value().toObject();
            map.insert(sit.key(), {
                entry.value(QStringLiteral("description")).toString(),
                entry.value(QStringLiteral("trigger")).toString(),
            });
        }
        m_apps.insert(it.key(), map);
    }
}

bool ShortcutStore::save() const
{
    QJsonObject appsObj;
    for (auto it = m_apps.constBegin(); it != m_apps.constEnd(); ++it) {
        QJsonObject scObj;
        for (auto sit = it.value().constBegin(); sit != it.value().constEnd(); ++sit) {
            scObj.insert(sit.key(), QJsonObject{
                {QStringLiteral("description"), sit->description},
                {QStringLiteral("trigger"), sit->trigger},
            });
        }
        appsObj.insert(it.key(), scObj);
    }
    return writeJsonAtomic(m_path, QJsonObject{
        {QStringLiteral("version"), 1},
        {QStringLiteral("apps"), appsObj},
    }, 0600);
}

QMap<QString, ShortcutEntry> ShortcutStore::getApp(const QString &appId) const
{
    return m_apps.value(appId);
}

void ShortcutStore::setAppShortcut(const QString &appId,
                                   const QString &shortcutId,
                                   const QString &description,
                                   const QString &trigger)
{
    m_apps[appId].insert(shortcutId, {description, trigger});
}

void ShortcutStore::replaceApp(const QString &appId, const QMap<QString, ShortcutEntry> &shortcuts)
{
    QMap<QString, ShortcutEntry> cleaned;
    for (auto it = shortcuts.constBegin(); it != shortcuts.constEnd(); ++it) {
        cleaned.insert(it.key(), {
            it.value().description.isEmpty() ? it.key() : it.value().description,
            it.value().trigger,
        });
    }
    m_apps.insert(appId, cleaned);
}

RemoteGrantStore::RemoteGrantStore(QString path)
    : m_path(std::move(path))
{
    load();
}

void RemoteGrantStore::load()
{
    m_tokens.clear();
    const QJsonObject toks = readJsonObjectFile(m_path, false).value(QStringLiteral("tokens")).toObject();
    for (auto it = toks.constBegin(); it != toks.constEnd(); ++it) {
        if (!it.value().isObject())
            continue;
        const QJsonObject rec = it.value().toObject();
        m_tokens.insert(it.key(), {
            rec.value(QStringLiteral("app_id")).toString(),
            rec.value(QStringLiteral("devices")).toInt(0),
        });
    }
}

bool RemoteGrantStore::save() const
{
    QJsonObject toks;
    for (auto it = m_tokens.constBegin(); it != m_tokens.constEnd(); ++it) {
        toks.insert(it.key(), QJsonObject{
            {QStringLiteral("app_id"), it->appId},
            {QStringLiteral("devices"), it->devices},
        });
    }
    return writeJsonAtomic(m_path, QJsonObject{
        {QStringLiteral("version"), 1},
        {QStringLiteral("tokens"), toks},
    }, 0600);
}

int RemoteGrantStore::lookup(const QString &token, const QString &appId) const
{
    if (token.isEmpty())
        return 0;
    const auto it = m_tokens.constFind(token);
    if (it == m_tokens.constEnd() || it->appId != appId)
        return 0;
    return it->devices;
}

QString RemoteGrantStore::create(const QString &appId, int devices)
{
    const QString token = QUuid::createUuid().toString(QUuid::Id128);
    m_tokens.insert(token, {appId, devices});
    save();
    return token;
}

} // namespace PortalStores
