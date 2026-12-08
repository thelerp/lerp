#pragma once

#include "portal_backend.h"
#include "screensaver.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVirtualObject>
#include <QMap>
#include <QObject>

#include <functional>

void registerPortalMetaTypes();

class QtDBusPortalTransport : public QObject, public PortalTransport {
    Q_OBJECT

public:
    explicit QtDBusPortalTransport(QDBusConnection bus, QObject *parent = nullptr);
    ~QtDBusPortalTransport() override;

    bool registerDesktop(PortalBackend *backend);

    void registerSessionObject(const QString &path, std::function<void()> onClose) override;
    void unregisterSessionObject(const QString &path) override;
    void registerRequestObject(const QString &path, std::function<void()> onClose) override;
    void unregisterRequestObject(const QString &path) override;
    void emitSignal(const QString &path,
                    const QString &iface,
                    const QString &name,
                    const QVariantList &args) override;

private:
    void registerVirtual(QMap<QString, QDBusVirtualObject *> &map,
                         const QString &path,
                         QDBusVirtualObject *obj);
    void unregisterVirtual(QMap<QString, QDBusVirtualObject *> &map, const QString &path);

    QDBusConnection m_bus;
    QDBusVirtualObject *m_desktopObj = nullptr;
    QMap<QString, QDBusVirtualObject *> m_sessionObjs;
    QMap<QString, QDBusVirtualObject *> m_requestObjs;
};

class QtDBusScreenSaverTransport : public QObject, public ScreenSaverTransport {
    Q_OBJECT

public:
    explicit QtDBusScreenSaverTransport(QDBusConnection bus, QObject *parent = nullptr);
    ~QtDBusScreenSaverTransport() override;

    bool registerServiceObjects(ScreenSaverService *service);

    void emitActiveChanged(bool active) override;
    void subscribeNameOwnerChanged(
        std::function<void(const QString &name, const QString &oldOwner, const QString &newOwner)> cb) override;

private slots:
    void onNameOwnerChangedSlot(const QString &name, const QString &oldOwner, const QString &newOwner);

private:
    QDBusConnection m_bus;
    QDBusVirtualObject *m_primaryObj = nullptr;
    QDBusVirtualObject *m_legacyObj = nullptr;
    std::function<void(const QString &, const QString &, const QString &)> m_nocCb;
};

class QtLogindBridge : public QObject, public LogindBridge {
    Q_OBJECT

public:
    explicit QtLogindBridge(QObject *parent = nullptr);

    bool isConnected() const { return m_sysBus.isConnected(); }

    void inhibitAsync(const QString &what,
                      const QString &who,
                      const QString &why,
                      const QString &mode,
                      std::function<void(int fd)> onDone) override;
    void subscribePrepareForSleep(std::function<void(bool active)> cb) override;

private slots:
    void onPrepareForSleepSlot(bool active);

private:
    QDBusConnection m_sysBus;
    std::function<void(bool)> m_sleepCb;
};
