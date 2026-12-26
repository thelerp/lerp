#pragma once

#include <QObject>
#include <QString>

// XdgDirs: configured user directories from $XDG_CONFIG_HOME/user-dirs.dirs
// and the current user's display name.
class XdgDirs : public QObject
{
    Q_OBJECT

public:
    explicit XdgDirs(QObject *parent = nullptr);
    QString desktopDir() const { return m_desktop; }
    QString userName() const { return m_userName; }

    static QString parseDesktopDir(const QString &contents, const QString &home);

private:
    QString m_desktop;
    QString m_userName;
};
