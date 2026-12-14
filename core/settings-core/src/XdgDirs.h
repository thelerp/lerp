#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

// LerpFiles.XdgDirs: configured user directories from $XDG_CONFIG_HOME/user-dirs.dirs
// and the current user's display name.
class XdgDirs : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QString desktopDir READ desktopDir CONSTANT)
    Q_PROPERTY(QString userName READ userName CONSTANT)

public:
    explicit XdgDirs(QObject *parent = nullptr);
    QString desktopDir() const { return m_desktop; }
    QString userName() const { return m_userName; }

    static QString parseDesktopDir(const QString &contents, const QString &home);

private:
    QString m_desktop;
    QString m_userName;
};
