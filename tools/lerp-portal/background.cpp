#include "background.h"
#include "stores.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>

namespace PortalBackground {

namespace {

bool hasControlLineChars(const QString &s)
{
    for (const QChar c : s) {
        const ushort u = c.unicode();
        if (u == 0 || u == '\r' || u == '\n')
            return true;
    }
    return false;
}

bool needsDesktopExecQuoting(const QString &s)
{
    if (s.isEmpty())
        return true;
    static const QString kReserved = QStringLiteral(" \t\r\n\"'\\><~|&;$*?()#`");
    for (const QChar c : s) {
        if (kReserved.contains(c))
            return true;
    }
    return false;
}

} // namespace

QString escapeDesktopExecArg(const QString &arg)
{
    // Quote per Freedesktop Desktop Entry Exec spec and strip NUL/CR/LF to prevent key injection.
    QString s;
    s.reserve(arg.size());
    for (const QChar c : arg) {
        const ushort u = c.unicode();
        if (u == 0 || u == '\r' || u == '\n')
            continue;
        if (c == QLatin1Char('%'))
            s.append(QStringLiteral("%%"));
        else
            s.append(c);
    }

    if (needsDesktopExecQuoting(s)) {
        s.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
        s.replace(QLatin1Char('"'), QStringLiteral("\\\""));
        s.replace(QLatin1Char('$'), QStringLiteral("\\$"));
        s.replace(QLatin1Char('`'), QStringLiteral("\\`"));
        s = QLatin1Char('"') + s + QLatin1Char('"');
    }

    s.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    return s;
}

bool enableAutostart(const QString &appId,
                     bool enable,
                     const QStringList &commandline)
{
    if (hasControlLineChars(appId))
        return false;

    static const QRegularExpression kNonId(QStringLiteral("[^A-Za-z0-9._-]+"));
    static const QRegularExpression kValidId(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]*$"));

    QString cleanId = appId;
    cleanId.replace(kNonId, QStringLiteral("_"));
    while (cleanId.startsWith(QLatin1Char('_')))
        cleanId.remove(0, 1);
    while (cleanId.endsWith(QLatin1Char('_')))
        cleanId.chop(1);

    if (!kValidId.match(cleanId).hasMatch() || cleanId.contains(QStringLiteral("..")))
        return false;

    const QString autostartDir = PortalStores::configDir() + QStringLiteral("/autostart");
    const QString desktopFile = autostartDir + QLatin1Char('/') + cleanId + QStringLiteral(".desktop");

    if (enable) {
        for (const QString &a : commandline) {
            if (hasControlLineChars(a))
                return false;
        }
        QDir().mkpath(autostartDir);

        QString cmdStr;
        if (!commandline.isEmpty()) {
            QStringList escaped;
            escaped.reserve(commandline.size());
            for (const QString &a : commandline)
                escaped.append(escapeDesktopExecArg(a));
            cmdStr = escaped.join(QLatin1Char(' '));
        } else {
            cmdStr = cleanId;
        }

        const PortalStores::AppInfo info = PortalStores::resolveAppInfo(cleanId);
        static const QRegularExpression kCtrlRe(QStringLiteral("[\\r\\n\\x00]+"));
        QString appName = info.name;
        appName.replace(kCtrlRe, QStringLiteral(" "));
        appName = appName.trimmed();
        if (appName.isEmpty())
            appName = cleanId;

        QString icon = info.icon;
        icon.remove(kCtrlRe);
        icon = icon.trimmed();

        QStringList lines = {
            QStringLiteral("[Desktop Entry]"),
            QStringLiteral("Type=Application"),
            QStringLiteral("Name=") + appName,
            QStringLiteral("Exec=") + cmdStr,
            QStringLiteral("X-GNOME-Autostart-enabled=true"),
        };
        if (!icon.isEmpty())
            lines.append(QStringLiteral("Icon=") + icon);

        const QByteArray payload = (lines.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8();
        return PortalStores::writeBytesAtomic(desktopFile, payload, 0644);
    }

    QFile::remove(desktopFile);
    return false;
}

} // namespace PortalBackground
