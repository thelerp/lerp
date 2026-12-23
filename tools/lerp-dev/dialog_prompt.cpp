#include "dialog_prompt.h"
#include "dialog_options.h"
#include "io.h"
#include "portal_socket.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QStandardPaths>
#include <QUuid>

namespace {

QString findFallbackBinary()
{
    const QString envOverride = qEnvironmentVariable("LERP_DIALOG_FALLBACK").trimmed();
    if (envOverride == QLatin1String("none") || envOverride == QLatin1String("0"))
        return {};
    if (!envOverride.isEmpty()) {
        const QFileInfo fi(envOverride);
        if (fi.isFile() && fi.isExecutable())
            return fi.absoluteFilePath();
        return {};
    }

    QStringList candidates;
    const QString selfDir = QCoreApplication::applicationDirPath();
    if (!selfDir.isEmpty())
        candidates.append(selfDir + QStringLiteral("/lerp-dialog-fallback"));

    const QString runtimePrefix = qEnvironmentVariable("LERP_RUNTIME_PREFIX");
    if (!runtimePrefix.isEmpty())
        candidates.append(runtimePrefix + QStringLiteral("/bin/lerp-dialog-fallback"));

    const QString xdgBin = qEnvironmentVariable("XDG_BIN_HOME");
    if (!xdgBin.isEmpty())
        candidates.append(xdgBin + QStringLiteral("/lerp-dialog-fallback"));
    candidates.append(QDir::homePath() + QStringLiteral("/.local/bin/lerp-dialog-fallback"));
    candidates.append(QStringLiteral("/usr/libexec/lerp/lerp-dialog-fallback"));
    candidates.append(QStringLiteral("/usr/lib/lerp/lerp-dialog-fallback"));
    candidates.append(QStringLiteral("/opt/lerp/current/bin/lerp-dialog-fallback"));

    for (const QString &cand : candidates) {
        const QFileInfo fi(cand);
        if (fi.isFile() && fi.isExecutable())
            return fi.absoluteFilePath();
    }
    return QStandardPaths::findExecutable(QStringLiteral("lerp-dialog-fallback"));
}

int fallbackDialog(const QStringList &args)
{
    const QString fallback = findFallbackBinary();
    if (fallback.isEmpty()) {
        err() << "lerp-dialog: shell socket unavailable and lerp-dialog-fallback not found\n";
        return 1;
    }

    execHelperBinary(fallback, args);
    err() << "lerp-dialog: failed to exec fallback " << fallback << '\n';
    return 1;
}

} // namespace

int dialogPromptMain(const QStringList &args)
{
    ScopedFd sock = connectPortalSocket();
    if (!sock.valid())
        return fallbackDialog(args);

    const DialogOptions parsed = parseDialogOptions(args);
    QJsonArray buttonsArr;
    for (const QString &b : parsed.buttons)
        buttonsArr.append(b);

    const QString reqId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QJsonObject payload{
        {QStringLiteral("type"), QStringLiteral("dialog_prompt")},
        {QStringLiteral("requestId"), reqId},
        {QStringLiteral("kind"), parsed.kind},
        {QStringLiteral("app"), parsed.app},
        {QStringLiteral("title"), parsed.title},
        {QStringLiteral("text"), parsed.text},
        {QStringLiteral("hint"), parsed.hint},
        {QStringLiteral("buttons"), buttonsArr},
    };

    if (!sendPortalMessage(sock.fd, payload))
        return fallbackDialog(args);

    QJsonObject msg;
    if (readPortalReply(sock.fd, QStringLiteral("dialog_result"), reqId, &msg)
        != PortalReadStatus::Matched) {
        return 1;
    }

    const QString button = msg.value(QStringLiteral("button")).toString();
    if (!button.isEmpty()) {
        out() << button << '\n';
        out().flush();
        return 0;
    }
    return 1;
}
