#pragma once

#include <QByteArrayView>
#include <QObject>
#include <QString>
#include <QVariantMap>

class QFileSystemWatcher;
class QSocketNotifier;
class QTimer;

// Laptop panel sysfs backlight monitor with kernel netlink uevents and async logind D-Bus writes.
class Brightness : public QObject
{
    Q_OBJECT

public:
    explicit Brightness(QObject *parent = nullptr);
    ~Brightness() override;

    bool available() const;
    QString device() const;
    int percent() const;
    qreal value() const;

    void refresh();
    void setBrightness(int percent);
    QVariantMap kbdBacklightStatus() const;
    void setKbdBacklight(int percent);

    bool isNetlinkActive() const { return m_netlinkFd >= 0; }
    static bool isBacklightUevent(QByteArrayView payload);

signals:
    void changed();
    void setBrightnessFailed(int percent, const QString &error);
    void kbdBacklightChanged();
    void kbdBacklightFailed(int percent, const QString &error);

private slots:
    void onPrepareForSleep(bool active);

private:
    bool initNetlink();
    void handleNetlinkReadable();
    void readBacklight();
    void armFallbackWatch();
    void sendLogindSetBrightness(const QString &sessionPath, const QString &subsystem,
                                 const QString &device, int clamped, quint32 rawValue,
                                 bool allowResolve);
    void resolveSessionAndSet(const QString &subsystem, const QString &device, int clamped,
                              quint32 rawValue, const QString &failedSessionPath,
                              const QString &initialErr);
    void finishSetWithFallback(const QString &subsystem, const QString &device, int clamped,
                               quint32 rawValue, const QString &error, bool logFailure = true);
    bool writeSysfsBrightness(const QString &subsystem, const QString &device,
                              quint32 rawValue) const;

    int m_netlinkFd = -1;
    QSocketNotifier *m_netlinkNotifier = nullptr;
    QFileSystemWatcher *m_fallbackWatcher = nullptr;
    QTimer *m_coalesce = nullptr;

    bool m_available = false;
    QString m_device;
    int m_percent = 0;
    int m_maxBrightness = 0;
    QString m_sessionPath;
};
