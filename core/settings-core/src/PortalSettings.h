#pragma once

#include <QDBusVariant>
#include <QObject>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

// LerpSystem.PortalSettings: the desktop's color-scheme preference from the
// freedesktop settings portal. The portal emits SettingChanged over D-Bus, so
// the shell follows GNOME/KDE without polling gsettings.
//
// colorScheme: 0 = no preference, 1 = prefer dark, 2 = prefer light,
//              -1 = the portal is unavailable (the stored Lerp mode stays).
class PortalSettings : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(int colorScheme READ colorScheme NOTIFY colorSchemeChanged)
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)

public:
    explicit PortalSettings(QObject *parent = nullptr);

    int colorScheme() const { return m_colorScheme; }
    bool available() const { return m_available; }

    // Unwraps the portal's variant (uint 0/1/2). Exposed for the tests.
    static int schemeFromVariant(const QVariant &value);

signals:
    void colorSchemeChanged();
    void availableChanged();

private slots:
    void settingChanged(const QString &nameSpace, const QString &key,
                        const QDBusVariant &value);

private:
    void readInitial();

    int m_colorScheme = -1;
    bool m_available = false;
};
