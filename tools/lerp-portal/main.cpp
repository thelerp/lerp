#include "dbus_bridge.h"
#include "dbus_xml.h"
#include "portal_backend.h"
#include "screensaver.h"
#include "stores.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusReply>
#include <QPointer>
#include <QSocketNotifier>

#include <csignal>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

int g_sigPipe[2] = {-1, -1};

void handleUnixSignal(int)
{
    const char byte = 1;
    if (g_sigPipe[1] >= 0) {
        const ssize_t ignored = ::write(g_sigPipe[1], &byte, 1);
        (void)ignored;
    }
}

class BusNameMonitor : public QObject {
    Q_OBJECT

public:
    explicit BusNameMonitor(QCoreApplication *app, QObject *parent = nullptr)
        : QObject(parent)
        , m_app(app)
    {
    }

public slots:
    void onNameLost(const QString &name)
    {
        if (name == QLatin1String(PortalDbus::kBusName)) {
            PortalStores::portalLog(QStringLiteral("lost D-Bus name %1; exiting").arg(name));
            m_app->quit();
        } else if (name == QLatin1String(PortalDbus::kScreenSaverBus)) {
            PortalStores::portalLog(QStringLiteral("%1 already owned by another daemon").arg(name));
        }
    }

private:
    QCoreApplication *m_app;
};

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("lerp-portal"));

    registerPortalMetaTypes();

    if (::pipe2(g_sigPipe, O_CLOEXEC | O_NONBLOCK) == 0) {
        std::signal(SIGINT, handleUnixSignal);
        std::signal(SIGTERM, handleUnixSignal);
        auto *notifier = new QSocketNotifier(g_sigPipe[0], QSocketNotifier::Read, &app);
        QObject::connect(notifier, &QSocketNotifier::activated, &app, [&app]() {
            char buf[16];
            const ssize_t ignored = ::read(g_sigPipe[0], buf, sizeof(buf));
            (void)ignored;
            app.quit();
        });
    }

    QDBusConnection sessionBus = QDBusConnection::sessionBus();
    if (!sessionBus.isConnected()) {
        PortalStores::portalLog(QStringLiteral("session D-Bus unavailable; exiting"));
        return 1;
    }

    BusNameMonitor nameMonitor(&app);
    sessionBus.connect(QStringLiteral("org.freedesktop.DBus"),
                       QStringLiteral("/org/freedesktop/DBus"),
                       QStringLiteral("org.freedesktop.DBus"),
                       QStringLiteral("NameLost"),
                       &nameMonitor,
                       SLOT(onNameLost(QString)));

    QtDBusPortalTransport portalTransport(sessionBus);
    PortalBackend portalBackend(&portalTransport);
    if (!portalTransport.registerDesktop(&portalBackend)) {
        PortalStores::portalLog(QStringLiteral("failed to register %1").arg(QString::fromLatin1(PortalDbus::kObjectPath)));
        return 1;
    }

    QtDBusScreenSaverTransport ssTransport(sessionBus);
    QtLogindBridge logindBridge;
    ScreenSaverService ssService(&ssTransport, logindBridge.isConnected() ? &logindBridge : nullptr);
    ssTransport.registerServiceObjects(&ssService);
    QPointer<ScreenSaverService> ssGuard(&ssService);
    portalBackend.setLockActiveChecker([ssGuard]() {
        return ssGuard ? ssGuard->getLockActive() : false;
    });

    auto *iface = sessionBus.interface();
    const QDBusReply<QDBusConnectionInterface::RegisterServiceReply> portalReply =
        iface->registerService(QString::fromLatin1(PortalDbus::kBusName),
                               QDBusConnectionInterface::ReplaceExistingService,
                               QDBusConnectionInterface::AllowReplacement);
    if (!portalReply.isValid()
        || portalReply.value() == QDBusConnectionInterface::ServiceNotRegistered) {
        PortalStores::portalLog(QStringLiteral("failed to acquire D-Bus name %1; exiting")
                                    .arg(QString::fromLatin1(PortalDbus::kBusName)));
        return 1;
    }
    PortalStores::portalLog(QStringLiteral("acquired D-Bus name %1")
                                .arg(QString::fromLatin1(PortalDbus::kBusName)));

    const QDBusReply<QDBusConnectionInterface::RegisterServiceReply> ssReply =
        iface->registerService(QString::fromLatin1(PortalDbus::kScreenSaverBus),
                               QDBusConnectionInterface::DontQueueService,
                               QDBusConnectionInterface::DontAllowReplacement);
    if (ssReply.isValid() && ssReply.value() == QDBusConnectionInterface::ServiceRegistered) {
        PortalStores::portalLog(QStringLiteral("acquired D-Bus name %1")
                                    .arg(QString::fromLatin1(PortalDbus::kScreenSaverBus)));
    } else {
        PortalStores::portalLog(QStringLiteral("%1 already owned by another daemon")
                                    .arg(QString::fromLatin1(PortalDbus::kScreenSaverBus)));
    }

    return app.exec();
}

#include "main.moc"
