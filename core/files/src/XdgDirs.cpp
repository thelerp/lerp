#include "XdgDirs.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QStandardPaths>

#include <pwd.h>
#include <unistd.h>

XdgDirs::XdgDirs(QObject *parent)
    : QObject(parent)
{
    const QString home = QDir::homePath();
    if (const passwd *entry = getpwuid(getuid())) {
        QString gecos = QString::fromLocal8Bit(entry->pw_gecos);
        m_userName = gecos.section(QLatin1Char(','), 0, 0).trimmed();
    }
    if (m_userName.isEmpty())
        m_userName = QString::fromLocal8Bit(qgetenv("USER"));
    const QString path = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
        + QStringLiteral("/user-dirs.dirs");
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        m_desktop = parseDesktopDir(QString::fromUtf8(file.readAll()), home);
        if (!m_desktop.isEmpty()) {
            m_desktop = QDir::cleanPath(m_desktop);
            return;
        }
    }
    m_desktop = home + QStringLiteral("/Desktop");
}

QString XdgDirs::parseDesktopDir(const QString &contents, const QString &home)
{
    static const QRegularExpression line(
        QStringLiteral("^\\s*XDG_DESKTOP_DIR\\s*=\\s*\"(.*)\"\\s*$"),
        QRegularExpression::MultilineOption);
    const QRegularExpressionMatch match = line.match(contents);
    if (!match.hasMatch())
        return {};
    QString value = match.captured(1);
    value.replace(QStringLiteral("\\\""), QStringLiteral("\""));
    value.replace(QStringLiteral("\\\\"), QStringLiteral("\\"));
    value.replace(QStringLiteral("${HOME}"), home);
    value.replace(QStringLiteral("$HOME"), home);
    return value;
}
