#pragma once

#include <QJsonObject>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>

#include <deque>
#include <functional>
#include <memory>
#include <sys/types.h>

namespace PortalStores {

void portalLog(const QString &msg);

QString runtimeDir();
QString configDir();
QString shellSocketPath();
bool isOwnedUnixSocket(const QString &path);
bool verifyPeerUid(int fd);

void runAsync(const QStringList &argv,
              int timeoutMs = 2000,
              std::function<void(int)> onDone = nullptr);
void spawnQuiet(const QStringList &argv);

bool writeBytesAtomic(const QString &path, const QByteArray &payload, mode_t mode = 0600);
bool writeJsonAtomic(const QString &path, const QJsonObject &data, mode_t mode = 0600);

struct AppInfo {
    QString name;
    QString icon;
};
AppInfo resolveAppInfo(const QString &appId);

QStringList candidateHyprSockets(const QString &sockName = QStringLiteral(".socket.sock"));
QString hyprRequest(const QString &cmd, int timeoutMs = 2000);

class WtypeQueue {
public:
    WtypeQueue() = default;
    ~WtypeQueue();
    WtypeQueue(const WtypeQueue &) = delete;
    WtypeQueue &operator=(const WtypeQueue &) = delete;

    void inject(const QSet<QString> &heldMods,
                const QString &xkbKey = QString(),
                const QString &text = QString(),
                bool hasText = false);

private:
    void drain();

    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
    std::deque<QStringList> m_queue;
    bool m_busy = false;
};

struct ShortcutEntry {
    QString description;
    QString trigger;
};

class ShortcutStore {
public:
    explicit ShortcutStore(QString path);

    void load();
    bool save() const;

    QMap<QString, ShortcutEntry> getApp(const QString &appId) const;
    void setAppShortcut(const QString &appId,
                        const QString &shortcutId,
                        const QString &description,
                        const QString &trigger);
    void replaceApp(const QString &appId, const QMap<QString, ShortcutEntry> &shortcuts);

    const QString &path() const { return m_path; }

private:
    QString m_path;
    QMap<QString, QMap<QString, ShortcutEntry>> m_apps;
};

class RemoteGrantStore {
public:
    explicit RemoteGrantStore(QString path);

    void load();
    bool save() const;

    int lookup(const QString &token, const QString &appId) const;
    QString create(const QString &appId, int devices);

    const QString &path() const { return m_path; }

private:
    struct Grant {
        QString appId;
        int devices = 0;
    };

    QString m_path;
    QMap<QString, Grant> m_tokens;
};

} // namespace PortalStores
