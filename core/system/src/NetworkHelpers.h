#pragma once

#include <QObject>
#include <QString>
#include <QVariantMap>

class QSocketNotifier;

// NetworkHelpers: native IPv4 address lookup and Linux rfkill state/control.
class NetworkHelpers : public QObject
{
    Q_OBJECT

public:
    explicit NetworkHelpers(QObject *parent = nullptr);
    ~NetworkHelpers() override;

    QString ipv4Address(const QString &interfaceName = QString()) const;
    QVariantMap ipv4Addresses() const;
    bool rfkillBlocked(const QString &type = QString()) const;
    bool setRfkill(const QString &type, bool blocked);

    static bool rfkillBlockedInRoot(const QString &type, const QString &sysfsRoot);
    static bool setRfkillDevice(const QString &type, bool blocked, const QString &devicePath);

signals:
    void rfkillChanged();

private:
    void initRfkillWatch();
    void handleRfkillReadable();

    int m_rfkillFd = -1;
    QSocketNotifier *m_rfkillNotifier = nullptr;
};
