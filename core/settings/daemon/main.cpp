#include "SettingsDaemon.h"

#include <QCoreApplication>
#include <QSocketNotifier>

#include <csignal>
#include <fcntl.h>
#include <unistd.h>

namespace {

int g_sigPipe[2] = {-1, -1};

void handleSignal(int sig)
{
    const char byte = static_cast<char>(sig & 0xFF);
    if (g_sigPipe[1] >= 0) {
        const ssize_t ignored = ::write(g_sigPipe[1], &byte, 1);
        (void)ignored;
    }
}

void installSignalHandlers()
{
    if (::pipe2(g_sigPipe, O_CLOEXEC | O_NONBLOCK) != 0)
        return;

    struct sigaction sa{};
    sa.sa_handler = handleSignal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    ::sigaction(SIGTERM, &sa, nullptr);
    ::sigaction(SIGINT, &sa, nullptr);
    ::signal(SIGPIPE, SIG_IGN);
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("lerp-settingsd"));
    app.setOrganizationName(QStringLiteral("lerp"));

    installSignalHandlers();

    SettingsCore::SettingsDaemon daemon;
    QString err;
    if (!daemon.start(&err)) {
        qCritical("lerp-settingsd: startup failed: %s", qPrintable(err));
        return 1;
    }

    QSocketNotifier *sigNotifier = nullptr;
    if (g_sigPipe[0] >= 0) {
        sigNotifier = new QSocketNotifier(g_sigPipe[0], QSocketNotifier::Read, &app);
        QObject::connect(sigNotifier, &QSocketNotifier::activated, &app, [&]() {
            char buf[32];
            while (::read(g_sigPipe[0], buf, sizeof(buf)) > 0) {}
            // Release lock, admin socket, and session bus cleanly before exit.
            daemon.shutdown();
            app.quit();
        });
    }

    const int rc = app.exec();
    daemon.shutdown();
    if (g_sigPipe[0] >= 0)
        ::close(g_sigPipe[0]);
    if (g_sigPipe[1] >= 0)
        ::close(g_sigPipe[1]);
    return rc;
}
