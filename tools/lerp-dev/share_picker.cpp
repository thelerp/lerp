#include "share_picker.h"
#include "io.h"
#include "portal_socket.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QUuid>

namespace {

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
    if (qEnvironmentVariable("LERP_ALLOW_HYPRLAND_PICKER_FALLBACK") != QLatin1String("1")) {
        err() << "lerp-share-picker: shell portal socket unavailable "
                 "(set LERP_ALLOW_HYPRLAND_PICKER_FALLBACK=1 to allow legacy fallback)\n";
        return 1;
    }
    const QString alt = QStandardPaths::findExecutable(QStringLiteral("hyprland-share-picker"));
    if (alt.isEmpty()) {
        err() << "lerp-share-picker: hyprland-share-picker not found\n";
        return 1;
    }
    execHelperBinary(alt, args);
    return 1;
}

} // namespace

int sharePickerMain(const QStringList &args)
{
    ScopedFd sock = connectPortalSocket();
    if (!sock.valid())
        return fallbackPicker(args);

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

    if (!sendPortalMessage(sock.fd, payload))
        return fallbackPicker(args);

    QJsonObject msg;
    const PortalReadStatus st =
        readPortalReply(sock.fd, QStringLiteral("screencast_result"), reqId, &msg);
    if (st == PortalReadStatus::Eof)
        return 1;
    if (st == PortalReadStatus::Error)
        return fallbackPicker(args);

    const bool accepted = msg.value(QStringLiteral("accepted")).toBool(false);
    const QString selection = msg.value(QStringLiteral("selection")).toString();
    if (accepted && !selection.isEmpty()) {
        out() << selection << '\n';
        out().flush();
        return 0;
    }
    return 1;
}
