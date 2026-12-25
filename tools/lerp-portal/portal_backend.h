#pragma once

#include "dbus_xml.h"
#include "stores.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QLocalSocket>
#include <QMap>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <memory>
#include <optional>

class PortalInvocation {
public:
    virtual ~PortalInvocation() = default;
    virtual void returnValue(const QVariantList &args = {}) = 0;
    virtual void returnError(const QString &name, const QString &message) = 0;
};

using PortalInvocationPtr = std::shared_ptr<PortalInvocation>;

class PortalTransport {
public:
    virtual ~PortalTransport() = default;
    virtual void registerSessionObject(const QString &path,
                                       std::function<void()> onClose) = 0;
    virtual void unregisterSessionObject(const QString &path) = 0;
    virtual void registerRequestObject(const QString &path,
                                       std::function<void()> onClose) = 0;
    virtual void unregisterRequestObject(const QString &path) = 0;
    virtual void emitSignal(const QString &path,
                            const QString &iface,
                            const QString &name,
                            const QVariantList &args) = 0;
};

class PortalBackend : public QObject {
    Q_OBJECT

public:
    using WtypeHook = std::function<void(const QSet<QString> &heldMods,
                                         const QString &xkbKey,
                                         const QString &text,
                                         bool hasText)>;

    using LockActiveHook = std::function<bool()>;

    explicit PortalBackend(PortalTransport *transport, QObject *parent = nullptr);
    ~PortalBackend() override;

    QVariant getProperty(const QString &iface, const QString &prop) const;
    QVariantMap getAllProperties(const QString &iface) const;

    void handleGlobalShortcutsCall(const QString &method,
                                   const QVariantList &args,
                                   const PortalInvocationPtr &inv);
    void handleRemoteDesktopCall(const QString &method,
                                 const QVariantList &args,
                                 const PortalInvocationPtr &inv);
    void handleWallpaperCall(const QString &method,
                             const QVariantList &args,
                             const PortalInvocationPtr &inv);
    void handleBackgroundCall(const QString &method,
                              const QVariantList &args,
                              const PortalInvocationPtr &inv);
    void handleAppChooserCall(const QString &method,
                              const QVariantList &args,
                              const PortalInvocationPtr &inv);
    void handleFileChooserCall(const QString &method,
                               const QVariantList &args,
                               const PortalInvocationPtr &inv);
    void handleScreenshotCall(const QString &method,
                              const QVariantList &args,
                              const PortalInvocationPtr &inv);
    void handleSettingsCall(const QString &method,
                            const QVariantList &args,
                            const PortalInvocationPtr &inv);
    void applySettingsAppearance(const QVariantMap &delta, bool emitSignals);

    bool connectShell();
    void dropShell();
    void handleShellMessage(const QJsonObject &msg);
    void timeoutUnsentPrompt(const QString &reqId);
    void cancelPrompt(const QString &reqId, bool notifyShell);
    void closeSession(const QString &sessionHandle, const QString &kind);

    void finishGsPrompt(const QString &reqId, bool accepted, const QJsonObject &triggers);
    void finishRdPrompt(const QString &reqId, bool accepted, bool remember);
    void finishAcPrompt(const QString &reqId, bool accepted, const QString &appId, bool remember);
    void finishScPrompt(const QString &reqId, bool accepted, const QString &uri);
    void finishPcPrompt(const QString &reqId, bool accepted, double r, double g, double b);

    void setWtypeHook(WtypeHook hook) { m_wtypeHook = std::move(hook); }
    void setLockActiveChecker(LockActiveHook hook) { m_lockActiveHook = std::move(hook); }

    int pendingPromptCount() const { return m_pendingPrompts.size(); }
    QStringList pendingPromptIds() const { return m_pendingPrompts.keys(); }
    bool isPromptSent(const QString &reqId) const;
    QString promptKind(const QString &reqId) const;
    QString promptSessionHandle(const QString &reqId) const;
    int queuedMessageCount() const { return m_queuedMessages.size(); }
    const QList<QJsonObject> &queuedMessages() const { return m_queuedMessages; }
    void clearQueuedMessages() { m_queuedMessages.clear(); }
    void enqueueRawMessageForTest(const QJsonObject &msg) { queueShellMessage(msg); }

    void insertStartedRdSessionForTest(const QString &sessionHandle, const QString &appId);
    void injectRdKeysym(const QString &sessionHandle, int keysym, int state);
    void injectRdKeycode(const QString &sessionHandle, int keycode, int state);

private slots:
    void onLerpSettingsAppearanceChanged(const QVariantMap &delta);

private:
    void initSettingsPortalAdapter();
    void loadSettingsAppearanceFromDisk();
    void hydrateSettingsAppearanceAsync();
    QVariant portalSettingValue(const QString &ns, const QString &key) const;
    PortalSettingsMap buildPortalSettingsAll(const QStringList &patterns) const;

    bool m_portalDark = true;
    QString m_portalAccent;
    bool m_portalHighContrast = false;
    bool m_portalReduceMotion = false;
    QString m_portalVariant = QStringLiteral("mac");

    struct GsSession {
        QString appId;
        QMap<QString, PortalStores::ShortcutEntry> shortcuts;
    };

    struct RdSession {
        QString appId;
        quint32 requestedTypes = 1;
        quint32 persistMode = 0;
        QString restoreToken;
        bool started = false;
        QSet<QString> heldMods;
    };

    struct RequestedShortcut {
        QString id;
        QString description;
        QString trigger;
        QString preferred;
    };

    struct PendingPrompt {
        QString kind; // "gs", "rd", "ac", "sc", or "pc"
        PortalInvocationPtr invocation;
        QString requestPath;
        QString sessionHandle;
        QString appId;
        bool sent = false;

        QList<RequestedShortcut> shortcuts;
        bool configureOnly = false;

        quint32 devices = 1;
        quint32 persistMode = 0;

        QString filename;
        QString contentType;
        QString lastChoice;
        QJsonArray choices;

        bool interactive = false;
    };

    bool isPromptMessageType(const QString &type) const;
    bool isActivePrompt(const QJsonObject &msg) const;
    void ensureShellConnected();
    void queueShellMessage(const QJsonObject &payload);
    bool sendShell(const QJsonObject &payload,
                   bool queueIfOffline = false,
                   bool allowReconnect = true);
    void onShellReadyRead();
    void onShellDisconnected();
    void registerSessionObj(const QString &sessionHandle, const QString &kind);
    void registerRequestObj(const QString &requestPath, const QString &reqId);
    void unregisterRequestObj(const QString &requestPath);
    void beginPrompt(PendingPrompt pend);
    std::optional<PendingPrompt> takePendingPrompt(const QString &reqId);
    QJsonObject buildPromptPayload(const QString &reqId, const PendingPrompt &pend) const;
    void dispatchPrompt(const QString &reqId, PendingPrompt &pend);
    void scheduleUnsentTimeout(const QString &reqId);

    QJsonArray activeBindingsList() const;
    void syncHyprland(const QJsonArray &bindings);
    void syncToShell();
    static PortalShortcutList formatDbusShortcuts(const QMap<QString, PortalStores::ShortcutEntry> &map);
    void gsCreateSession(const QString &sessionHandle,
                         const QString &appId,
                         const PortalInvocationPtr &inv);
    void gsListShortcuts(const QString &sessionHandle, const PortalInvocationPtr &inv);
    void gsBindShortcuts(const QString &handle,
                         const QString &sessionHandle,
                         const PortalShortcutList &shortcuts,
                         const PortalInvocationPtr &inv);
    void gsConfigureShortcuts(const QString &sessionHandle, const PortalInvocationPtr &inv);
    void emitShortcutEvent(const QString &appId,
                           const QString &shortcutId,
                           bool pressed,
                           quint64 timestamp);

    bool isLockActive() const;
    RdSession *findStartedRdSession(const QString &sessionHandle);
    void rdKeyboardKeysym(const QString &sessionHandle, int keysym, int state);
    void rdKeyboardKeycode(const QString &sessionHandle, int keycode, int state);
    void doWtypeInject(const QSet<QString> &heldMods,
                       const QString &xkbKey,
                       const QString &text,
                       bool hasText);

    PortalTransport *m_transport = nullptr;
    PortalStores::ShortcutStore m_store;
    PortalStores::RemoteGrantStore m_rdGrants;
    PortalStores::WtypeQueue m_wtype;
    WtypeHook m_wtypeHook;
    LockActiveHook m_lockActiveHook;

    QMap<QString, GsSession> m_gsSessions;
    QMap<QString, RdSession> m_rdSessions;
    QSet<QString> m_sessionRegs;
    QSet<QString> m_requestRegs;
    QMap<QString, PendingPrompt> m_pendingPrompts;
    QMap<QString, QPointer<QLocalSocket>> m_fileChooserSockets;
    QMap<QString, QString> m_boundChords;

    QLocalSocket *m_sock = nullptr;
    QByteArray m_sockBuf;
    QList<QJsonObject> m_queuedMessages;
    QTimer m_reconnectTimer;
};
