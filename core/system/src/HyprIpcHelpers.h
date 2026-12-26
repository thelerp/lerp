#pragma once

#include "DBusHelpers.h"
#include "PosixHelpers.h"

#include <QByteArray>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLocalSocket>
#include <QString>

#include <optional>
#include <sys/stat.h>
#include <unistd.h>

namespace lerp::core::hypr {

constexpr int kDefaultIpcTimeoutMs = 500;
constexpr qsizetype kMaxIpcReplyBytes = 64 * 1024;

inline QString luaEscape(const QString &s)
{
    QString out;
    out.reserve(s.size() + 8);
    for (const QChar c : s) {
        if (c == QLatin1Char('\\'))
            out += QStringLiteral("\\\\");
        else if (c == QLatin1Char('"'))
            out += QStringLiteral("\\\"");
        else if (c == QLatin1Char('\n'))
            out += QStringLiteral("\\n");
        else if (c == QLatin1Char('\r'))
            out += QStringLiteral("\\r");
        else
            out += c;
    }
    return out;
}

inline QString resolveSocketPath()
{
    const QString overridePath = qEnvironmentVariable("LERP_HYPR_SOCKET").trimmed();
    if (!overridePath.isEmpty())
        return lerp::core::posix::isOwnedSocketFile(overridePath) ? overridePath : QString();

    const QString sig = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE").trimmed();
    if (sig.isEmpty() || sig.contains(QLatin1Char('/')) || sig.contains(QLatin1Char('\\'))
        || sig == QLatin1String(".") || sig == QLatin1String("..")
        || lerp::core::dbus::hasControlChars(sig)) {
        return {};
    }

    const QString runtimeDir = qEnvironmentVariable("XDG_RUNTIME_DIR").trimmed();
    if (!runtimeDir.isEmpty() && QDir::isAbsolutePath(runtimeDir)) {
        const QString candidate =
            QDir::cleanPath(runtimeDir) + QStringLiteral("/hypr/") + sig + QStringLiteral("/.socket.sock");
        if (lerp::core::posix::isOwnedSocketFile(candidate))
            return candidate;
    }

    const QString tmpDir = QStringLiteral("/tmp/hypr/") + sig;
    const QByteArray nativeDir = QFile::encodeName(tmpDir);
    struct stat dirSt{};
    if (::lstat(nativeDir.constData(), &dirSt) == 0
        && S_ISDIR(dirSt.st_mode)
        && dirSt.st_uid == ::geteuid()) {
        const QString fallback = tmpDir + QStringLiteral("/.socket.sock");
        if (lerp::core::posix::isOwnedSocketFile(fallback))
            return fallback;
    }
    return {};
}

inline std::optional<QByteArray> request(const QByteArray &command,
                                         int timeoutMs = kDefaultIpcTimeoutMs)
{
    const QString sockPath = resolveSocketPath();
    if (sockPath.isEmpty())
        return std::nullopt;

    QLocalSocket sock;
    QElapsedTimer timer;
    timer.start();

    sock.connectToServer(sockPath);
    if (!sock.waitForConnected(timeoutMs))
        return std::nullopt;

    if (sock.write(command) != command.size())
        return std::nullopt;
    const int writeRem = std::max(1, timeoutMs - static_cast<int>(timer.elapsed()));
    if (!sock.waitForBytesWritten(writeRem))
        return std::nullopt;

    QByteArray reply;
    while (reply.size() < kMaxIpcReplyBytes) {
        if (sock.bytesAvailable() > 0) {
            const qsizetype room = kMaxIpcReplyBytes - reply.size();
            reply.append(sock.read(room));
            if (reply.size() >= kMaxIpcReplyBytes)
                break;
        }
        if (sock.state() == QLocalSocket::UnconnectedState)
            break;
        const int rem = timeoutMs - static_cast<int>(timer.elapsed());
        if (rem <= 0)
            break;
        sock.waitForReadyRead(std::min(rem, 50));
    }
    if (sock.bytesAvailable() > 0 && reply.size() < kMaxIpcReplyBytes)
        reply.append(sock.read(kMaxIpcReplyBytes - reply.size()));

    sock.disconnectFromServer();
    return reply;
}

inline bool eval(const QString &luaExpr, int timeoutMs = kDefaultIpcTimeoutMs)
{
    if (luaExpr.isEmpty())
        return false;
    const auto reply = request(QByteArrayLiteral("eval ") + luaExpr.toUtf8(), timeoutMs);
    return reply.has_value() && reply->trimmed() == "ok";
}

inline QString luaZoomStep(double delta)
{
    return QStringLiteral(
               "function() local z = math.max(1.0, math.min(8.0, "
               "(tonumber(hl.get_config(\"cursor.zoom_factor\")) or 1.0) + (%1))); "
               "hl.config({ cursor = { zoom_factor = z } }) end")
        .arg(QString::number(delta, 'g', 4));
}

inline QString luaZoomToggle()
{
    return QStringLiteral(
        "function() local z = tonumber(hl.get_config(\"cursor.zoom_factor\")) or 1.0; "
        "hl.config({ cursor = { zoom_factor = z > 1.05 and 1.0 or 2.0 } }) end");
}

inline QString luaInvertToggle()
{
    return QStringLiteral(
        "function() local cur = tostring(hl.get_config(\"decoration.screen_shader\") or \"\"); "
        "local on = (cur ~= \"\" and cur ~= \"[[EMPTY]]\"); "
        "local d = _G.lerp_assets_dir and _G.lerp_assets_dir(); "
        "if not on and not d then return end; "
        "hl.config({ decoration = { screen_shader = on and \"\" or (d .. \"/a11y-invert-smart.glsl\") } }) end");
}

} // namespace lerp::core::hypr
