#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

class QFileSystemWatcher;
class QSocketNotifier;

namespace SettingsCore {

// Pure POSIX AF_UNIX bridge to hyprlerp Socket1 (.socket.sock) + Socket2
// (.socket2.sock, used strictly to detect compositor restarts and flush queued deltas).
// Zero Qt6::Network dependency. Live deltas & commands dispatch asynchronously on a
// serialized background worker thread so a slow compositor never blocks lerp-settingsd.
class HyprSocketBridge : public QObject
{
    Q_OBJECT

public:
    explicit HyprSocketBridge(QObject *parent = nullptr);
    ~HyprSocketBridge() override;

    void start();
    void stop();

    QString activeSignature() const;
    bool isConnected() const;

    // Collision-free Lua long-bracket literal framing ([=[...]=], [==[...]===], ...).
    // Returns empty string if input contains NUL bytes or exceeds 64 KiB.
    static QString quoteLuaLongBracket(const QString &payload);

    // Queues a delta-only JSON patch for a domain (config, shortcuts) asynchronously.
    void sendDomainDelta(const QString &domain, const QJsonObject &delta, int coalesceMs = 0);

    // Non-blocking Socket1 command dispatch (e.g., setcursor) via serialized worker thread.
    void sendSocket1Async(const QByteArray &command, int timeoutMs = 800);

    // Direct synchronous Socket1 command (primarily for tests/CLI).
    bool sendSocket1(const QByteArray &command, QByteArray *replyOut = nullptr,
                     QString *errorOut = nullptr, int timeoutMs = 2000);

signals:
    void compositorConnected(const QString &signature);
    void compositorDisconnected();

private:
    struct Socket1Job {
        QString domain;
        QJsonObject delta;
        QByteArray command;
        QString signatureHint;
        int timeoutMs = 800;
    };

    QString discoverLiveSignature() const;
    QString socket1Path(const QString &sig) const;
    QString socket2Path(const QString &sig) const;
    bool probeSocket1(const QString &sig) const;
    void ensureConnected();
    void disconnectSocket2();
    void onSocket2Readable();
    void flushPendingDeltas();
    void ensureWorkerStarted();
    void stopWorker();
    void workerLoop();
    void onDeltaJobFinished(const QString &domain, const QJsonObject &delta, bool ok);

    QString m_runtimeHyprDir;
    QString m_signature;
    int m_socket2Fd = -1;
    QSocketNotifier *m_socket2Notifier = nullptr;
    QFileSystemWatcher *m_dirWatcher = nullptr;
    QTimer m_reconnectTimer;
    QTimer m_coalesceTimer;
    QHash<QString, QJsonObject> m_pendingDeltas;
    QSet<QString> m_inFlightDomains;
    bool m_started = false;

    std::mutex m_workerMutex;
    std::condition_variable m_workerCv;
    std::deque<Socket1Job> m_workerQueue;
    bool m_workerStop = false;
    std::thread m_workerThread;
};

} // namespace SettingsCore
