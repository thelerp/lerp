#include "dbus_bridge.h"
#include "dbus_xml.h"
#include "stores.h"

#include <QDBusConnectionInterface>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusReply>
#include <QDBusUnixFileDescriptor>
#include <QDBusVariant>

#include <fcntl.h>

void registerPortalMetaTypes()
{
    qDBusRegisterMetaType<PortalShortcut>();
    qDBusRegisterMetaType<PortalShortcutList>();
    qDBusRegisterMetaType<PortalColor>();
    qDBusRegisterMetaType<PortalSettingsMap>();
    qDBusRegisterMetaType<PortalFilterRule>();
    qDBusRegisterMetaType<PortalFilterRuleList>();
    qDBusRegisterMetaType<PortalFileFilter>();
    qDBusRegisterMetaType<PortalFileFilterList>();
    qDBusRegisterMetaType<PortalChoicePair>();
    qDBusRegisterMetaType<PortalChoicePairList>();
}

namespace {

bool isStandardDbusIface(const QString &iface)
{
    return iface == QLatin1String("org.freedesktop.DBus.Introspectable")
        || iface == QLatin1String("org.freedesktop.DBus.Peer");
}

template <typename GetFn, typename GetAllFn>
bool handlePropertiesCall(const QDBusMessage &message,
                          const QDBusConnection &connection,
                          GetFn &&getProp,
                          GetAllFn &&getAll)
{
    const QString method = message.member();
    const QVariantList args = message.arguments();
    if (method == QLatin1String("Get") && args.size() >= 2) {
        const QVariant val = getProp(args.at(0).toString(), args.at(1).toString());
        if (val.isValid()) {
            connection.send(message.createReply(QVariant::fromValue(QDBusVariant(val))));
        } else {
            connection.send(message.createErrorReply(
                QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"),
                QStringLiteral("Unknown property")));
        }
        return true;
    }
    if (method == QLatin1String("GetAll") && args.size() >= 1) {
        connection.send(message.createReply(QVariant::fromValue(getAll(args.at(0).toString()))));
        return true;
    }
    if (method == QLatin1String("Set")) {
        connection.send(message.createErrorReply(
            QStringLiteral("org.freedesktop.DBus.Error.PropertyReadOnly"),
            QStringLiteral("Properties are read-only")));
        return true;
    }
    connection.send(message.createErrorReply(
        QStringLiteral("org.freedesktop.DBus.Error.UnknownMethod"), method));
    return true;
}

class QtDBusInvocation : public PortalInvocation {
public:
    QtDBusInvocation(QDBusConnection bus, QDBusMessage msg)
        : m_bus(std::move(bus))
        , m_msg(std::move(msg))
    {
    }

    void returnValue(const QVariantList &args) override
    {
        if (m_replied)
            return;
        m_replied = true;
        m_bus.send(m_msg.createReply(args));
    }

    void returnError(const QString &name, const QString &message) override
    {
        if (m_replied)
            return;
        m_replied = true;
        m_bus.send(m_msg.createErrorReply(name, message));
    }

private:
    QDBusConnection m_bus;
    QDBusMessage m_msg;
    bool m_replied = false;
};

class DesktopVirtualObject : public QDBusVirtualObject {
public:
    DesktopVirtualObject(PortalBackend *backend, QObject *parent = nullptr)
        : QDBusVirtualObject(parent)
        , m_backend(backend)
    {
    }

    QString introspect(const QString &) const override
    {
        return PortalDbus::desktopIntrospectionXml();
    }

    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override
    {
        const QString iface = message.interface();
        if (isStandardDbusIface(iface))
            return false;
        message.setDelayedReply(true);

        if (!isAuthorizedCaller(message, connection)) {
            connection.send(message.createErrorReply(
                QStringLiteral("org.freedesktop.DBus.Error.AccessDenied"),
                QStringLiteral("Caller is not org.freedesktop.portal.Desktop")));
            return true;
        }

        if (iface == QLatin1String("org.freedesktop.DBus.Properties")) {
            return handlePropertiesCall(
                message, connection,
                [this](const QString &i, const QString &p) { return m_backend->getProperty(i, p); },
                [this](const QString &i) { return m_backend->getAllProperties(i); });
        }

        const QString method = message.member();
        const QVariantList args = message.arguments();
        auto inv = std::make_shared<QtDBusInvocation>(connection, message);
        if (iface == QLatin1String(PortalDbus::kGsIface))
            m_backend->handleGlobalShortcutsCall(method, args, inv);
        else if (iface == QLatin1String(PortalDbus::kRdIface))
            m_backend->handleRemoteDesktopCall(method, args, inv);
        else if (iface == QLatin1String(PortalDbus::kWpIface))
            m_backend->handleWallpaperCall(method, args, inv);
        else if (iface == QLatin1String(PortalDbus::kBgIface))
            m_backend->handleBackgroundCall(method, args, inv);
        else if (iface == QLatin1String(PortalDbus::kAcIface))
            m_backend->handleAppChooserCall(method, args, inv);
        else if (iface == QLatin1String(PortalDbus::kFcIface))
            m_backend->handleFileChooserCall(method, args, inv);
        else if (iface == QLatin1String(PortalDbus::kScIface))
            m_backend->handleScreenshotCall(method, args, inv);
        else if (iface == QLatin1String(PortalDbus::kSettingsIface))
            m_backend->handleSettingsCall(method, args, inv);
        else
            inv->returnError(QStringLiteral("org.freedesktop.DBus.Error.UnknownInterface"), iface);
        return true;
    }

private:
    bool isAuthorizedCaller(const QDBusMessage &message, const QDBusConnection &connection)
    {
        if (qgetenv("LERP_PORTAL_ALLOW_TEST_CALLER") == QByteArrayLiteral("1"))
            return true;
        const QString sender = message.service();
        if (sender.isEmpty())
            return false;
        if (m_portalOwner.isEmpty() || sender != m_portalOwner) {
            auto *busIface = connection.interface();
            if (!busIface) {
                m_portalOwner.clear();
                return false;
            }
            const QDBusReply<QString> owner =
                busIface->serviceOwner(QStringLiteral("org.freedesktop.portal.Desktop"));
            m_portalOwner = owner.isValid() ? owner.value() : QString();
        }
        return !m_portalOwner.isEmpty() && sender == m_portalOwner;
    }

    PortalBackend *m_backend;
    QString m_portalOwner;
};

class ClosableVirtualObject : public QDBusVirtualObject {
public:
    ClosableVirtualObject(const char *ifaceName,
                          const char *xml,
                          bool exposeVersionProp,
                          std::function<void()> onClose,
                          QObject *parent = nullptr)
        : QDBusVirtualObject(parent)
        , m_ifaceName(ifaceName)
        , m_xml(xml)
        , m_exposeVersionProp(exposeVersionProp)
        , m_onClose(std::move(onClose))
    {
    }

    QString introspect(const QString &) const override
    {
        return QString::fromLatin1(m_xml);
    }

    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override
    {
        const QString iface = message.interface();
        if (isStandardDbusIface(iface))
            return false;
        message.setDelayedReply(true);

        if (m_exposeVersionProp && iface == QLatin1String("org.freedesktop.DBus.Properties")) {
            return handlePropertiesCall(
                message, connection,
                [this](const QString &i, const QString &p) -> QVariant {
                    if (i == QLatin1String(m_ifaceName) && p == QLatin1String("version"))
                        return QVariant::fromValue<quint32>(1);
                    return {};
                },
                [](const QString &) -> QVariantMap {
                    return {{QStringLiteral("version"), QVariant::fromValue<quint32>(1)}};
                });
        }

        if (iface == QLatin1String(m_ifaceName) && message.member() == QLatin1String("Close")) {
            connection.send(message.createReply());
            if (auto cb = m_onClose)
                cb();
            return true;
        }

        connection.send(message.createErrorReply(
            QStringLiteral("org.freedesktop.DBus.Error.UnknownMethod"), message.member()));
        return true;
    }

private:
    const char *m_ifaceName;
    const char *m_xml;
    bool m_exposeVersionProp;
    std::function<void()> m_onClose;
};

class ScreenSaverVirtualObject : public QDBusVirtualObject {
public:
    ScreenSaverVirtualObject(ScreenSaverService *service, QObject *parent = nullptr)
        : QDBusVirtualObject(parent)
        , m_service(service)
    {
    }

    QString introspect(const QString &) const override
    {
        return QString::fromLatin1(PortalDbus::kSsInterfaceXml);
    }

    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override
    {
        const QString iface = message.interface();
        if (isStandardDbusIface(iface))
            return false;
        message.setDelayedReply(true);
        auto inv = std::make_shared<QtDBusInvocation>(connection, message);
        if (!iface.isEmpty() && iface != QLatin1String(PortalDbus::kSsIface)) {
            inv->returnError(QStringLiteral("org.freedesktop.DBus.Error.UnknownInterface"), iface);
            return true;
        }
        m_service->handleCall(message.service(), message.member(), message.arguments(), inv);
        return true;
    }

private:
    ScreenSaverService *m_service;
};

} // namespace

QtDBusPortalTransport::QtDBusPortalTransport(QDBusConnection bus, QObject *parent)
    : QObject(parent)
    , m_bus(std::move(bus))
{
}

QtDBusPortalTransport::~QtDBusPortalTransport()
{
    for (auto it = m_sessionObjs.constBegin(); it != m_sessionObjs.constEnd(); ++it)
        m_bus.unregisterObject(it.key());
    for (auto it = m_requestObjs.constBegin(); it != m_requestObjs.constEnd(); ++it)
        m_bus.unregisterObject(it.key());
    if (m_desktopObj)
        m_bus.unregisterObject(QString::fromLatin1(PortalDbus::kObjectPath));
}

bool QtDBusPortalTransport::registerDesktop(PortalBackend *backend)
{
    m_desktopObj = new DesktopVirtualObject(backend, this);
    return m_bus.registerVirtualObject(QString::fromLatin1(PortalDbus::kObjectPath),
                                       m_desktopObj,
                                       QDBusConnection::SingleNode);
}

void QtDBusPortalTransport::registerVirtual(QMap<QString, QDBusVirtualObject *> &map,
                                            const QString &path,
                                            QDBusVirtualObject *obj)
{
    if (m_bus.registerVirtualObject(path, obj, QDBusConnection::SingleNode))
        map.insert(path, obj);
    else
        obj->deleteLater();
}

void QtDBusPortalTransport::unregisterVirtual(QMap<QString, QDBusVirtualObject *> &map,
                                              const QString &path)
{
    if (auto *obj = map.take(path)) {
        m_bus.unregisterObject(path);
        obj->deleteLater();
    }
}

void QtDBusPortalTransport::registerSessionObject(const QString &path, std::function<void()> onClose)
{
    if (m_sessionObjs.contains(path))
        return;
    registerVirtual(m_sessionObjs, path,
                    new ClosableVirtualObject(PortalDbus::kSessionIface,
                                              PortalDbus::kSessionInterfaceXml,
                                              true, std::move(onClose), this));
}

void QtDBusPortalTransport::unregisterSessionObject(const QString &path)
{
    unregisterVirtual(m_sessionObjs, path);
}

void QtDBusPortalTransport::registerRequestObject(const QString &path, std::function<void()> onClose)
{
    if (m_requestObjs.contains(path))
        return;
    registerVirtual(m_requestObjs, path,
                    new ClosableVirtualObject(PortalDbus::kRequestIface,
                                              PortalDbus::kRequestInterfaceXml,
                                              false, std::move(onClose), this));
}

void QtDBusPortalTransport::unregisterRequestObject(const QString &path)
{
    unregisterVirtual(m_requestObjs, path);
}

void QtDBusPortalTransport::emitSignal(const QString &path,
                                       const QString &iface,
                                       const QString &name,
                                       const QVariantList &args)
{
    QDBusMessage sig = QDBusMessage::createSignal(path, iface, name);
    sig.setArguments(args);
    m_bus.send(sig);
}

QtDBusScreenSaverTransport::QtDBusScreenSaverTransport(QDBusConnection bus, QObject *parent)
    : QObject(parent)
    , m_bus(std::move(bus))
{
}

QtDBusScreenSaverTransport::~QtDBusScreenSaverTransport()
{
    if (m_primaryObj)
        m_bus.unregisterObject(QStringLiteral("/org/freedesktop/ScreenSaver"));
    if (m_legacyObj)
        m_bus.unregisterObject(QStringLiteral("/ScreenSaver"));
}

bool QtDBusScreenSaverTransport::registerServiceObjects(ScreenSaverService *service)
{
    m_primaryObj = new ScreenSaverVirtualObject(service, this);
    m_legacyObj = new ScreenSaverVirtualObject(service, this);
    const bool ok1 = m_bus.registerVirtualObject(QStringLiteral("/org/freedesktop/ScreenSaver"),
                                                 m_primaryObj,
                                                 QDBusConnection::SingleNode);
    const bool ok2 = m_bus.registerVirtualObject(QStringLiteral("/ScreenSaver"),
                                                 m_legacyObj,
                                                 QDBusConnection::SingleNode);
    return ok1 && ok2;
}

void QtDBusScreenSaverTransport::emitActiveChanged(bool active)
{
    for (const char *path : {"/org/freedesktop/ScreenSaver", "/ScreenSaver"}) {
        QDBusMessage sig = QDBusMessage::createSignal(
            QString::fromLatin1(path),
            QString::fromLatin1(PortalDbus::kSsIface),
            QStringLiteral("ActiveChanged"));
        sig.setArguments({active});
        if (!m_bus.send(sig)) {
            PortalStores::portalLog(
                QStringLiteral("ScreenSaver ActiveChanged emit failed (%1)").arg(QString::fromLatin1(path)));
        }
    }
}

void QtDBusScreenSaverTransport::subscribeNameOwnerChanged(
    std::function<void(const QString &, const QString &, const QString &)> cb)
{
    m_nocCb = std::move(cb);
    m_bus.connect(QStringLiteral("org.freedesktop.DBus"),
                  QStringLiteral("/org/freedesktop/DBus"),
                  QStringLiteral("org.freedesktop.DBus"),
                  QStringLiteral("NameOwnerChanged"),
                  this,
                  SLOT(onNameOwnerChangedSlot(QString, QString, QString)));
}

void QtDBusScreenSaverTransport::onNameOwnerChangedSlot(const QString &name,
                                                        const QString &oldOwner,
                                                        const QString &newOwner)
{
    if (m_nocCb)
        m_nocCb(name, oldOwner, newOwner);
}

QtLogindBridge::QtLogindBridge(QObject *parent)
    : QObject(parent)
    , m_sysBus(QDBusConnection::systemBus())
{
    if (!m_sysBus.isConnected())
        PortalStores::portalLog(QStringLiteral("system bus unavailable for idle inhibitors"));
}

void QtLogindBridge::inhibitAsync(const QString &what,
                                  const QString &who,
                                  const QString &why,
                                  const QString &mode,
                                  std::function<void(int)> onDone)
{
    if (!m_sysBus.isConnected()) {
        if (onDone)
            onDone(-1);
        return;
    }
    QDBusMessage call = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.login1"),
        QStringLiteral("/org/freedesktop/login1"),
        QStringLiteral("org.freedesktop.login1.Manager"),
        QStringLiteral("Inhibit"));
    call.setArguments({what, who, why, mode});

    auto *watcher = new QDBusPendingCallWatcher(m_sysBus.asyncCall(call, 3000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [watcher, what, onDone = std::move(onDone)](QDBusPendingCallWatcher *) {
                QDBusPendingReply<QDBusUnixFileDescriptor> reply = *watcher;
                watcher->deleteLater();
                int outFd = -1;
                if (reply.isValid()) {
                    const QDBusUnixFileDescriptor ufd = reply.value();
                    if (ufd.isValid())
                        outFd = ::fcntl(ufd.fileDescriptor(), F_DUPFD_CLOEXEC, 0);
                } else {
                    PortalStores::portalLog(QStringLiteral("logind %1 Inhibit finish failed: %2")
                                                .arg(what, reply.error().message()));
                }
                if (onDone)
                    onDone(outFd);
            });
}

void QtLogindBridge::subscribePrepareForSleep(std::function<void(bool)> cb)
{
    m_sleepCb = std::move(cb);
    if (!m_sysBus.isConnected())
        return;
    m_sysBus.connect(QStringLiteral("org.freedesktop.login1"),
                     QStringLiteral("/org/freedesktop/login1"),
                     QStringLiteral("org.freedesktop.login1.Manager"),
                     QStringLiteral("PrepareForSleep"),
                     this,
                     SLOT(onPrepareForSleepSlot(bool)));
}

void QtLogindBridge::onPrepareForSleepSlot(bool active)
{
    if (m_sleepCb)
        m_sleepCb(active);
}
