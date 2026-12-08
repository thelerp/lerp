#pragma once

#include "portal_backend.h"

#include <QLocalSocket>
#include <QMap>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>

#include <functional>

class LogindBridge {
public:
    virtual ~LogindBridge() = default;
    virtual void inhibitAsync(const QString &what,
                              const QString &who,
                              const QString &why,
                              const QString &mode,
                              std::function<void(int fd)> onDone) = 0;
    virtual void subscribePrepareForSleep(std::function<void(bool active)> cb) = 0;
};

class ScreenSaverTransport {
public:
    virtual ~ScreenSaverTransport() = default;
    virtual void emitActiveChanged(bool active) = 0;
    virtual void subscribeNameOwnerChanged(
        std::function<void(const QString &name, const QString &oldOwner, const QString &newOwner)> cb) = 0;
};

class ScreenSaverService : public QObject {
    Q_OBJECT

public:
    static constexpr int kSleepLockTimeoutMs = 4000;
    static constexpr int kSleepLockPollMs = 50;
    static constexpr double kCacheTtlSec = 0.25;
    static constexpr int kMaxInhibitorsPerSender = 32;
    static constexpr int kMaxInhibitorsTotal = 256;

    explicit ScreenSaverService(ScreenSaverTransport *transport,
                                LogindBridge *logind = nullptr,
                                QObject *parent = nullptr);
    ~ScreenSaverService() override;

    void handleCall(const QString &sender,
                    const QString &method,
                    const QVariantList &args,
                    const PortalInvocationPtr &inv);

    void onPrepareForSleep(bool active);
    void onNameOwnerChanged(const QString &name, const QString &oldOwner, const QString &newOwner);

    bool connectHyprSocket2();
    void dropHyprSocket2();
    void setLockActive(bool active);
    void releaseSleepInhibit();

    int sleepInhibitFd() const { return m_sleepInhibitFd; }
    void setSleepInhibitFdForTest(int fd) { releaseSleepInhibit(); m_sleepInhibitFd = fd; }
    bool sleepLockInFlight() const { return m_sleepLockInFlight; }
    int sleepGen() const { return m_sleepGen; }
    bool lockActiveCached() const { return m_lockActive; }
    void setS2StateForTest(bool hasState, bool locked)
    {
        m_s2HasState = hasState;
        m_lockActive = locked;
    }
    int inhibitorCount() const { return m_inhibitors.size(); }

    static bool probeLockActive(int timeoutMs = 150);

private:
    struct Inhibitor {
        QString sender;
        int fd = -1;
    };

    static void closeFd(int &fd);
    static double monotonicSec();

    void ensureSocket2Connected();
    void onSocket2ReadyRead();
    void onSocket2Disconnected();
    bool getLockActive();
    void acquireSleepInhibit();
    void lockBeforeSleep(int gen);
    void wakeDisplays();
    void acquireIdleFdAsync(quint32 cookie, const QString &app, const QString &reason);
    void releaseCookie(quint32 cookie);
    void triggerLock();

    ScreenSaverTransport *m_transport = nullptr;
    LogindBridge *m_logind = nullptr;

    quint32 m_nextCookie = 1;
    QMap<quint32, Inhibitor> m_inhibitors;

    int m_sleepInhibitFd = -1;
    bool m_sleepInhibitPending = false;
    bool m_sleepLockInFlight = false;
    int m_sleepGen = 0;
    std::function<void(int)> m_sleepLockWaitCb;

    bool m_lockActive = false;
    double m_lockActiveTs = 0.0;
    double m_activeSince = -1.0;

    QLocalSocket *m_s2Sock = nullptr;
    QByteArray m_s2Buf;
    bool m_s2HasState = false;
    QTimer m_s2ReconnectTimer;
};
