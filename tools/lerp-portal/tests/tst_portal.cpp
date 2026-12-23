#include "background.h"
#include "dbus_xml.h"
#include "keymaps.h"
#include "portal_backend.h"
#include "screensaver.h"
#include "stores.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <atomic>
#include <cstring>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

namespace {

class FakeInvocation : public PortalInvocation {
public:
    bool replied = false;
    QVariantList value;
    QString errorName;
    QString errorMsg;
    std::function<void()> onDone;

    void returnValue(const QVariantList &args) override
    {
        replied = true;
        value = args;
        if (onDone)
            onDone();
    }

    void returnError(const QString &name, const QString &message) override
    {
        replied = true;
        errorName = name;
        errorMsg = message;
        if (onDone)
            onDone();
    }
};

struct EmittedSignal {
    QString path;
    QString iface;
    QString name;
    QVariantList args;
};

class FakePortalTransport : public PortalTransport {
public:
    QMap<QString, std::function<void()>> sessions;
    QMap<QString, std::function<void()>> requests;
    QList<EmittedSignal> signalsEmitted;

    void registerSessionObject(const QString &path, std::function<void()> onClose) override
    {
        sessions.insert(path, std::move(onClose));
    }
    void unregisterSessionObject(const QString &path) override
    {
        sessions.remove(path);
    }
    void registerRequestObject(const QString &path, std::function<void()> onClose) override
    {
        requests.insert(path, std::move(onClose));
    }
    void unregisterRequestObject(const QString &path) override
    {
        requests.remove(path);
    }
    void emitSignal(const QString &path,
                    const QString &iface,
                    const QString &name,
                    const QVariantList &args) override
    {
        signalsEmitted.append({path, iface, name, args});
    }
};

class FakeScreenSaverTransport : public ScreenSaverTransport {
public:
    QList<bool> activeChanges;
    std::function<void(const QString &, const QString &, const QString &)> nocCb;

    void emitActiveChanged(bool active) override { activeChanges.append(active); }
    void subscribeNameOwnerChanged(
        std::function<void(const QString &, const QString &, const QString &)> cb) override
    {
        nocCb = std::move(cb);
    }
};

struct InhibitCall {
    QString what;
    QString who;
    QString why;
    QString mode;
};

class FakeLogindBridge : public LogindBridge {
public:
    QList<InhibitCall> calls;
    std::function<void(bool)> sleepCb;
    bool deliverAsyncFds = true;

    void inhibitAsync(const QString &what,
                      const QString &who,
                      const QString &why,
                      const QString &mode,
                      std::function<void(int)> onDone) override
    {
        calls.append({what, who, why, mode});
        if (!deliverAsyncFds)
            return;
        int fds[2] = {-1, -1};
        if (::pipe(fds) == 0) {
            ::close(fds[1]);
            const int rfd = fds[0];
            QTimer::singleShot(0, [onDone = std::move(onDone), rfd]() {
                if (onDone)
                    onDone(rfd);
            });
        } else if (onDone) {
            QTimer::singleShot(0, [onDone = std::move(onDone)]() { onDone(-1); });
        }
    }

    void subscribePrepareForSleep(std::function<void(bool)> cb) override
    {
        sleepCb = std::move(cb);
    }
};

bool isFdOpen(int fd)
{
    if (fd < 0)
        return false;
    struct stat st {};
    return ::fstat(fd, &st) == 0;
}

std::thread serveOnceUnix(const QString &sockPath, const QByteArray &reply)
{
    const int srv = ::socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    const QByteArray bytes = sockPath.toUtf8();
    std::memcpy(addr.sun_path, bytes.constData(), static_cast<size_t>(bytes.size()) + 1);
    ::unlink(bytes.constData());
    const int brc = ::bind(srv, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr));
    Q_ASSERT(brc == 0);
    ::listen(srv, 2);

    struct timeval tv {};
    tv.tv_sec = 3;
    ::setsockopt(srv, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    return std::thread([srv, reply]() {
        const int conn = ::accept(srv, nullptr, nullptr);
        if (conn >= 0) {
            char buf[1024];
            const ssize_t ignored = ::recv(conn, buf, sizeof(buf), 0);
            (void)ignored;
            const ssize_t sent = ::send(conn, reply.constData(), static_cast<size_t>(reply.size()), 0);
            (void)sent;
            ::close(conn);
        }
        ::close(srv);
    });
}

} // namespace

class TestPortal : public QObject {
    Q_OBJECT

private slots:
    void hyprRequestFallbackToNewestLiveSocket();
    void storesAtomic0600AndFallbackRuntimeDir();
    void keymapsAndRemoteDesktopInjection();
    void remoteDesktopBlockedWhileScreenLocked();
    void backgroundDesktopExecEscapingAndAutostart();
    void shellBridgeFlushCancelAndCap();
    void globalShortcutsAndDbusXmlParity();
    void wallpaperAwwwFailureGuard();
    void appChooserPromptRoundtrip();
    void screenshotAndPickColorPrompts();
    void fileChooserPortal();
    void screenSaverSocket2AndActiveChanged();
    void screenSaverInhibitorCapsAndCleanup();
    void screenSaverPrepareForSleepAndWakeDpms();
    void sharePickerWrapperRoundtrip();
    void dialogPromptWrapperRoundtrip();
};

void TestPortal::hyprRequestFallbackToNewestLiveSocket()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString rt = tmp.path() + QStringLiteral("/rt");
    QDir().mkpath(rt + QStringLiteral("/hypr/stale-sig"));
    QDir().mkpath(rt + QStringLiteral("/hypr/older-sig"));
    QDir().mkpath(rt + QStringLiteral("/hypr/newer-sig"));
    ::chmod(rt.toUtf8().constData(), 0700);
    qputenv("XDG_RUNTIME_DIR", rt.toUtf8());

    // Dead socket file (bound then closed).
    const QString deadPath = rt + QStringLiteral("/hypr/stale-sig/.socket.sock");
    {
        const int deadFd = ::socket(AF_UNIX, SOCK_STREAM, 0);
        struct sockaddr_un addr {};
        addr.sun_family = AF_UNIX;
        const QByteArray b = deadPath.toUtf8();
        std::memcpy(addr.sun_path, b.constData(), static_cast<size_t>(b.size()) + 1);
        QCOMPARE(::bind(deadFd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)), 0);
        ::close(deadFd);
    }

    auto tOld = serveOnceUnix(rt + QStringLiteral("/hypr/older-sig/.socket.sock"), "from-old");
    QTest::qWait(25);
    auto tNew = serveOnceUnix(rt + QStringLiteral("/hypr/newer-sig/.socket.sock"), "from-new");

    qputenv("HYPRLAND_INSTANCE_SIGNATURE", "stale-sig");
    QCOMPARE(PortalStores::hyprRequest(QStringLiteral("version"), 500), QStringLiteral("from-new"));

    qputenv("HYPRLAND_INSTANCE_SIGNATURE", "nonexistent-sig");
    QCOMPARE(PortalStores::hyprRequest(QStringLiteral("version"), 500), QStringLiteral("from-old"));

    tOld.join();
    tNew.join();
}

void TestPortal::storesAtomic0600AndFallbackRuntimeDir()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString cfg = tmp.path() + QStringLiteral("/cfg");
    const QString cache = tmp.path() + QStringLiteral("/cache");
    qputenv("XDG_CONFIG_HOME", cfg.toUtf8());
    qputenv("XDG_CACHE_HOME", cache.toUtf8());
    qunsetenv("XDG_RUNTIME_DIR");

    const QString rt = PortalStores::runtimeDir();
    QCOMPARE(rt, cache + QStringLiteral("/lerp/runtime"));
    struct stat rtSt {};
    QCOMPARE(::stat(rt.toUtf8().constData(), &rtSt), 0);
    QCOMPARE(rtSt.st_mode & 0777, mode_t(0700));

    // RemoteGrantStore writes 0600 atomically
    const QString grantPath = cfg + QStringLiteral("/lerp/remote-desktop.json");
    PortalStores::RemoteGrantStore grants(grantPath);
    const QString tok = grants.create(QStringLiteral("org.example.App"), 1);
    QVERIFY(!tok.isEmpty());
    QCOMPARE(grants.lookup(tok, QStringLiteral("org.example.App")), 1);
    QCOMPARE(grants.lookup(tok, QStringLiteral("org.other.App")), 0);

    struct stat st {};
    QCOMPARE(::stat(grantPath.toUtf8().constData(), &st), 0);
    QCOMPARE(st.st_mode & 0777, mode_t(0600));

    // ShortcutStore writes 0600 atomically and reloads cleanly
    const QString scPath = cfg + QStringLiteral("/lerp/global-shortcuts.json");
    PortalStores::ShortcutStore sc(scPath);
    sc.setAppShortcut(QStringLiteral("com.example.App"), QStringLiteral("mute"),
                      QStringLiteral("Mute Mic"), QStringLiteral("CTRL+m"));
    QVERIFY(sc.save());
    QCOMPARE(::stat(scPath.toUtf8().constData(), &st), 0);
    QCOMPARE(st.st_mode & 0777, mode_t(0600));

    PortalStores::ShortcutStore scReloaded(scPath);
    const auto appMap = scReloaded.getApp(QStringLiteral("com.example.App"));
    QCOMPARE(appMap.value(QStringLiteral("mute")).trigger, QStringLiteral("CTRL+m"));
    QCOMPARE(appMap.value(QStringLiteral("mute")).description, QStringLiteral("Mute Mic"));
}

void TestPortal::keymapsAndRemoteDesktopInjection()
{
    const auto p1 = PortalKeymaps::parseTrigger(QStringLiteral("<Ctrl><Super>Return"));
    QCOMPARE(p1.xdg, QStringLiteral("CTRL+LOGO+Return"));
    QCOMPARE(p1.hypr, QStringLiteral("CTRL + SUPER + Return"));
    QCOMPARE(p1.display, QStringLiteral("Ctrl+Super+Return"));

    const auto p2 = PortalKeymaps::parseTrigger(QStringLiteral("alt + shift + f12"));
    QCOMPARE(p2.xdg, QStringLiteral("ALT+SHIFT+F12"));
    QCOMPARE(p2.hypr, QStringLiteral("ALT + SHIFT + F12"));
    QCOMPARE(p2.display, QStringLiteral("Alt+Shift+F12"));

    QCOMPARE(PortalKeymaps::luaQuote(QStringLiteral("a\"b\\c\nd")), QStringLiteral("\"a\\\"b\\\\cd\""));
    QVERIFY(PortalKeymaps::safeGlobalKey(QStringLiteral("com.example.App"), QStringLiteral("mute"))
                .startsWith(QStringLiteral("com_example_App_mute_")));

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    qputenv("XDG_CONFIG_HOME", (tmp.path() + QStringLiteral("/cfg")).toUtf8());
    qputenv("XDG_RUNTIME_DIR", (tmp.path() + QStringLiteral("/rt")).toUtf8());

    FakePortalTransport transport;
    PortalBackend backend(&transport);

    struct Inj {
        QSet<QString> mods;
        QString key;
        QString text;
        bool hasText;
    };
    QList<Inj> injected;
    backend.setWtypeHook([&](const QSet<QString> &m, const QString &k, const QString &t, bool ht) {
        injected.append({m, k, t, ht});
    });

    backend.insertStartedRdSessionForTest(QStringLiteral("/sess/rd-punct"), QStringLiteral("t"));
    backend.injectRdKeysym(QStringLiteral("/sess/rd-punct"), 0xFFE3, 1); // Ctrl down
    backend.injectRdKeysym(QStringLiteral("/sess/rd-punct"), '/', 1);
    backend.injectRdKeysym(QStringLiteral("/sess/rd-punct"), '-', 1);
    backend.injectRdKeysym(QStringLiteral("/sess/rd-punct"), '[', 1);
    backend.injectRdKeysym(QStringLiteral("/sess/rd-punct"), 0xFFE3, 0); // Ctrl up
    backend.injectRdKeysym(QStringLiteral("/sess/rd-punct"), '/', 1);    // unmodified text
    backend.injectRdKeycode(QStringLiteral("/sess/rd-punct"), 29, 1);    // evdev Ctrl down
    backend.injectRdKeycode(QStringLiteral("/sess/rd-punct"), 30, 1);    // evdev 'a'
    backend.injectRdKeycode(QStringLiteral("/sess/rd-punct"), 29, 0);    // evdev Ctrl up

    QCOMPARE(injected.size(), 5);
    QCOMPARE(injected[0].mods, QSet<QString>({QStringLiteral("ctrl")}));
    QCOMPARE(injected[0].key, QStringLiteral("slash"));
    QCOMPARE(injected[1].key, QStringLiteral("minus"));
    QCOMPARE(injected[2].key, QStringLiteral("bracketleft"));
    QCOMPARE(injected[3].mods, QSet<QString>());
    QVERIFY(injected[3].hasText);
    QCOMPARE(injected[3].text, QStringLiteral("/"));
    QCOMPARE(injected[4].mods, QSet<QString>({QStringLiteral("ctrl")}));
    QCOMPARE(injected[4].key, QStringLiteral("a"));
}

void TestPortal::remoteDesktopBlockedWhileScreenLocked()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    qputenv("XDG_CONFIG_HOME", (tmp.path() + QStringLiteral("/cfg")).toUtf8());
    qputenv("XDG_RUNTIME_DIR", (tmp.path() + QStringLiteral("/rt")).toUtf8());
    qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");

    FakeScreenSaverTransport ssTransport;
    FakeLogindBridge logind;
    logind.deliverAsyncFds = false;
    ScreenSaverService ss(&ssTransport, &logind);

    FakePortalTransport transport;
    PortalBackend backend(&transport);
    backend.setLockActiveChecker([&ss]() { return ss.getLockActive(); });

    QStringList injectedKeys;
    backend.setWtypeHook([&](const QSet<QString> &, const QString &k, const QString &t, bool ht) {
        injectedKeys.append(ht ? t : k);
    });

    backend.insertStartedRdSessionForTest(QStringLiteral("/sess/rd-lock"), QStringLiteral("t"));

    ss.setLockActive(true);
    backend.injectRdKeysym(QStringLiteral("/sess/rd-lock"), 'a', 1);
    backend.injectRdKeycode(QStringLiteral("/sess/rd-lock"), 30, 1);

    auto invSym = std::make_shared<FakeInvocation>();
    backend.handleRemoteDesktopCall(
        QStringLiteral("NotifyKeyboardKeysym"),
        {QStringLiteral("/sess/rd-lock"), QVariantMap(), 0x62, 1U},
        invSym);
    QVERIFY(invSym->replied);

    auto invCode = std::make_shared<FakeInvocation>();
    backend.handleRemoteDesktopCall(
        QStringLiteral("NotifyKeyboardKeycode"),
        {QStringLiteral("/sess/rd-lock"), QVariantMap(), 30, 1U},
        invCode);
    QVERIFY(invCode->replied);
    QVERIFY(injectedKeys.isEmpty());

    ss.setLockActive(false);
    auto invUnlocked = std::make_shared<FakeInvocation>();
    backend.handleRemoteDesktopCall(
        QStringLiteral("NotifyKeyboardKeysym"),
        {QStringLiteral("/sess/rd-lock"), QVariantMap(), 'b', 1U},
        invUnlocked);
    QVERIFY(invUnlocked->replied);
    QCOMPARE(injectedKeys, QStringList({QStringLiteral("b")}));
}

void TestPortal::backgroundDesktopExecEscapingAndAutostart()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString cfg = tmp.path() + QStringLiteral("/cfg");
    qputenv("XDG_CONFIG_HOME", cfg.toUtf8());
    qputenv("XDG_RUNTIME_DIR", (tmp.path() + QStringLiteral("/rt")).toUtf8());

    // Plain arg stays unquoted
    QCOMPARE(PortalBackground::escapeDesktopExecArg(QStringLiteral("--plain=1")),
             QStringLiteral("--plain=1"));
    // Empty arg gets quoted
    QCOMPARE(PortalBackground::escapeDesktopExecArg(QString()), QStringLiteral("\"\""));
    // Percent is doubled, NUL/CR/LF stripped, special chars escaped + Desktop Entry backslash-doubled
    const QString escaped = PortalBackground::escapeDesktopExecArg(
        QStringLiteral("a \"b\" $c `d` \\e 100%\n\r"));
    QVERIFY(!escaped.contains(QLatin1Char('\n')));
    QVERIFY(!escaped.contains(QLatin1Char('\r')));
    QVERIFY(escaped.contains(QStringLiteral("100%%")));
    QVERIFY(escaped.startsWith(QLatin1Char('"')) && escaped.endsWith(QLatin1Char('"')));

    // Injection attempts rejected
    QVERIFY(!PortalBackground::enableAutostart(QStringLiteral("com.bad\nEvil=1"), true, {}));
    QVERIFY(!PortalBackground::enableAutostart(QStringLiteral(".."), true, {}));
    QVERIFY(!PortalBackground::enableAutostart(QStringLiteral("com.example.App"), true,
                                               {QStringLiteral("cmd\nHidden=true")}));

    // Valid enable & disable via PortalBackend
    FakePortalTransport transport;
    PortalBackend backend(&transport);
    auto inv = std::make_shared<FakeInvocation>();
    backend.handleBackgroundCall(
        QStringLiteral("EnableAutostart"),
        {QStringLiteral("com.example.Demo"), true,
         QStringList{QStringLiteral("/usr/bin/demo"), QStringLiteral("a 'b' $c")}, 0U},
        inv);
    QVERIFY(inv->replied);
    QCOMPARE(inv->value.first().toBool(), true);

    const QString dfPath = cfg + QStringLiteral("/autostart/com.example.Demo.desktop");
    QFile df(dfPath);
    QVERIFY(df.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString content = QString::fromUtf8(df.readAll());
    QVERIFY(content.contains(QStringLiteral("[Desktop Entry]\n")));
    QVERIFY(content.contains(QStringLiteral("Exec=/usr/bin/demo \"a 'b' \\\\$c\"\n")));
    QVERIFY(content.contains(QStringLiteral("X-GNOME-Autostart-enabled=true\n")));

    auto invDisable = std::make_shared<FakeInvocation>();
    backend.handleBackgroundCall(
        QStringLiteral("EnableAutostart"),
        {QStringLiteral("com.example.Demo"), false, QStringList{}, 0U},
        invDisable);
    QCOMPARE(invDisable->value.first().toBool(), false);
    QVERIFY(!QFileInfo::exists(dfPath));
}

void TestPortal::shellBridgeFlushCancelAndCap()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString cfg = tmp.path() + QStringLiteral("/cfg");
    const QString rt = tmp.path() + QStringLiteral("/rt");
    QDir().mkpath(rt);
    ::chmod(rt.toUtf8().constData(), 0700);
    qputenv("XDG_CONFIG_HOME", cfg.toUtf8());
    qputenv("XDG_RUNTIME_DIR", rt.toUtf8());

    FakePortalTransport transport;
    PortalBackend backend(&transport);

    // Queue a RemoteDesktop prompt while shell is offline
    auto invCreate = std::make_shared<FakeInvocation>();
    backend.handleRemoteDesktopCall(
        QStringLiteral("CreateSession"),
        {QStringLiteral("/req/1"), QStringLiteral("/sess/rd1"), QStringLiteral("com.example.RD"), QVariantMap()},
        invCreate);
    auto invStart = std::make_shared<FakeInvocation>();
    backend.handleRemoteDesktopCall(
        QStringLiteral("Start"),
        {QStringLiteral("/req/2"), QStringLiteral("/sess/rd1"), QStringLiteral("com.example.RD"), QString(), QVariantMap()},
        invStart);

    QCOMPARE(backend.pendingPromptCount(), 1);
    const QString reqId = backend.pendingPromptIds().first();
    QCOMPARE(backend.isPromptSent(reqId), false);
    QCOMPARE(backend.queuedMessageCount(), 1);

    // Start local shell socket server and flush
    const QString sockPath = rt + QStringLiteral("/lerp-globalshortcuts.sock");
    QLocalServer srv;
    QLocalServer::removeServer(sockPath);
    QVERIFY(srv.listen(sockPath));

    QList<QJsonObject> received;
    QObject::connect(&srv, &QLocalServer::newConnection, &srv, [&]() {
        QLocalSocket *peer = srv.nextPendingConnection();
        QObject::connect(peer, &QLocalSocket::readyRead, peer, [peer, &received]() {
            const QByteArray data = peer->readAll();
            for (const QByteArray &ln : data.split('\n')) {
                const QByteArray t = ln.trimmed();
                if (!t.isEmpty())
                    received.append(QJsonDocument::fromJson(t).object());
            }
        });
    });

    QVERIFY(backend.connectShell());
    QCOMPARE(backend.isPromptSent(reqId), true);

    // timeoutUnsentPrompt must NOT cancel an already-sent prompt
    backend.timeoutUnsentPrompt(reqId);
    QCOMPARE(backend.pendingPromptCount(), 1);
    QVERIFY(!invStart->replied);

    // Receiving "hello" must NOT send the prompt a second time
    QJsonObject hello;
    hello.insert(QStringLiteral("type"), QStringLiteral("hello"));
    backend.handleShellMessage(hello);
    QTest::qWait(80);

    int rdPromptCount = 0;
    for (const QJsonObject &m : std::as_const(received)) {
        if (m.value(QStringLiteral("type")).toString() == QLatin1String("remote_prompt"))
            ++rdPromptCount;
    }
    QCOMPARE(rdPromptCount, 1);

    backend.dropShell();
    srv.close();

    // Cancelled/timed-out queued prompt is purged and NOT flushed on later connect
    backend.clearQueuedMessages();
    auto invC = std::make_shared<FakeInvocation>();
    backend.handleRemoteDesktopCall(
        QStringLiteral("CreateSession"),
        {QStringLiteral("/req/s1"), QStringLiteral("/sess/stale"), QStringLiteral("com.example.Stale"), QVariantMap()},
        invC);
    auto invS = std::make_shared<FakeInvocation>();
    backend.handleRemoteDesktopCall(
        QStringLiteral("Start"),
        {QStringLiteral("/req/s2"), QStringLiteral("/sess/stale"), QStringLiteral("com.example.Stale"), QString(), QVariantMap()},
        invS);

    QString staleReqId;
    for (const QString &id : backend.pendingPromptIds()) {
        if (backend.promptSessionHandle(id) == QLatin1String("/sess/stale"))
            staleReqId = id;
    }
    QVERIFY(!staleReqId.isEmpty());
    backend.timeoutUnsentPrompt(staleReqId);
    QVERIFY(invS->replied);
    QCOMPARE(invS->value.first().toUInt(), 1U);
    for (const QJsonObject &m : backend.queuedMessages())
        QVERIFY(m.value(QStringLiteral("requestId")).toString() != staleReqId);

    // Synthetic stale prompt in queue is skipped on connect
    QJsonObject deadPrompt;
    deadPrompt.insert(QStringLiteral("type"), QStringLiteral("remote_prompt"));
    deadPrompt.insert(QStringLiteral("requestId"), QStringLiteral("dead-id"));
    backend.enqueueRawMessageForTest(deadPrompt);

    QLocalServer srv2;
    QLocalServer::removeServer(sockPath);
    QVERIFY(srv2.listen(sockPath));
    QList<QJsonObject> flushed;
    QObject::connect(&srv2, &QLocalServer::newConnection, &srv2, [&]() {
        QLocalSocket *peer = srv2.nextPendingConnection();
        QObject::connect(peer, &QLocalSocket::readyRead, peer, [peer, &flushed]() {
            for (const QByteArray &ln : peer->readAll().split('\n')) {
                const QByteArray t = ln.trimmed();
                if (!t.isEmpty())
                    flushed.append(QJsonDocument::fromJson(t).object());
            }
        });
    });

    QVERIFY(backend.connectShell());
    QTest::qWait(80);
    for (const QJsonObject &m : std::as_const(flushed)) {
        const QString rid = m.value(QStringLiteral("requestId")).toString();
        QVERIFY(rid != staleReqId && rid != QLatin1String("dead-id"));
    }
    backend.dropShell();
    srv2.close();

    // Queue cap at 128
    backend.clearQueuedMessages();
    for (int i = 0; i < 150; ++i) {
        QJsonObject obj;
        obj.insert(QStringLiteral("type"), QStringLiteral("sync"));
        obj.insert(QStringLiteral("seq"), i);
        backend.enqueueRawMessageForTest(obj);
    }
    QCOMPARE(backend.queuedMessageCount(), 128);
    QCOMPARE(backend.queuedMessages().first().value(QStringLiteral("seq")).toInt(), 22);
}

void TestPortal::globalShortcutsAndDbusXmlParity()
{
    // Verify Session.Closed has a{sv} details arg in XML
    const QString sessXml = QString::fromLatin1(PortalDbus::kSessionInterfaceXml);
    QVERIFY(sessXml.contains(QStringLiteral("<signal name=\"Closed\">")));
    QVERIFY(sessXml.contains(QStringLiteral("type=\"a{sv}\"")));

    // Verify AppChooser XML
    const QString acXml = QString::fromLatin1(PortalDbus::kAcInterfaceXml);
    QVERIFY(acXml.contains(QStringLiteral("org.freedesktop.impl.portal.AppChooser")));
    QVERIFY(acXml.contains(QStringLiteral("ChooseApplication")));

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    qputenv("XDG_CONFIG_HOME", (tmp.path() + QStringLiteral("/cfg")).toUtf8());
    qputenv("XDG_RUNTIME_DIR", (tmp.path() + QStringLiteral("/rt")).toUtf8());

    FakePortalTransport transport;
    PortalBackend backend(&transport);

    // RemoteDesktop version == 1, AvailableDeviceTypes == 1
    QCOMPARE(backend.getProperty(QString::fromLatin1(PortalDbus::kRdIface), QStringLiteral("version")).toUInt(), 1U);
    QCOMPARE(backend.getProperty(QString::fromLatin1(PortalDbus::kRdIface), QStringLiteral("AvailableDeviceTypes")).toUInt(), 1U);
    QCOMPARE(backend.getProperty(QString::fromLatin1(PortalDbus::kGsIface), QStringLiteral("version")).toUInt(), 2U);
    QCOMPARE(backend.getProperty(QString::fromLatin1(PortalDbus::kAcIface), QStringLiteral("version")).toUInt(), 2U);

    // CreateSession + empty BindShortcuts returns immediately without prompt
    auto invSess = std::make_shared<FakeInvocation>();
    backend.handleGlobalShortcutsCall(
        QStringLiteral("CreateSession"),
        {QStringLiteral("/req/gs1"), QStringLiteral("/sess/gs1"), QStringLiteral("com.example.GS"), QVariantMap()},
        invSess);
    QCOMPARE(invSess->value.first().toUInt(), 0U);

    auto invEmpty = std::make_shared<FakeInvocation>();
    const int before = backend.pendingPromptCount();
    backend.handleGlobalShortcutsCall(
        QStringLiteral("BindShortcuts"),
        {QStringLiteral("/req/gs2"), QStringLiteral("/sess/gs1"), QVariant::fromValue(PortalShortcutList{}), QString(), QVariantMap()},
        invEmpty);
    QCOMPARE(backend.pendingPromptCount(), before);
    QCOMPARE(invEmpty->value.first().toUInt(), 0U);

    // BindShortcuts completion does NOT emit redundant ShortcutsChanged
    transport.signalsEmitted.clear();
    PortalShortcut sc;
    sc.id = QStringLiteral("mute");
    sc.props.insert(QStringLiteral("description"), QStringLiteral("Mute"));
    auto invBind = std::make_shared<FakeInvocation>();
    backend.handleGlobalShortcutsCall(
        QStringLiteral("BindShortcuts"),
        {QStringLiteral("/req/gs3"), QStringLiteral("/sess/gs1"),
         QVariant::fromValue(PortalShortcutList{sc}), QString(), QVariantMap()},
        invBind);

    QString gsReqId;
    for (const QString &id : backend.pendingPromptIds()) {
        if (backend.promptKind(id) == QLatin1String("gs"))
            gsReqId = id;
    }
    QVERIFY(!gsReqId.isEmpty());

    QJsonObject triggers;
    triggers.insert(QStringLiteral("mute"), QStringLiteral("CTRL+m"));
    backend.finishGsPrompt(gsReqId, true, triggers);
    QVERIFY(invBind->replied);
    QCOMPARE(invBind->value.first().toUInt(), 0U);
    for (const auto &sig : std::as_const(transport.signalsEmitted))
        QVERIFY(sig.name != QLatin1String("ShortcutsChanged"));

    // Event from shell emits Activated / Deactivated
    QJsonObject ev;
    ev.insert(QStringLiteral("type"), QStringLiteral("event"));
    ev.insert(QStringLiteral("appId"), QStringLiteral("com.example.GS"));
    ev.insert(QStringLiteral("shortcutId"), QStringLiteral("mute"));
    ev.insert(QStringLiteral("pressed"), true);
    ev.insert(QStringLiteral("timestamp"), 12345);
    backend.handleShellMessage(ev);
    QCOMPARE(transport.signalsEmitted.size(), 1);
    QCOMPARE(transport.signalsEmitted.first().name, QStringLiteral("Activated"));
}

void TestPortal::wallpaperAwwwFailureGuard()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString fakeBin = tmp.path() + QStringLiteral("/fake-bin");
    QDir().mkpath(fakeBin);
    const QString qsMarker = tmp.path() + QStringLiteral("/qs-called");

    {
        QFile f(fakeBin + QStringLiteral("/awww"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("#!/bin/sh\nexit 1\n");
        f.close();
        ::chmod(f.fileName().toUtf8().constData(), 0755);
    }
    {
        QFile f(fakeBin + QStringLiteral("/qs"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("#!/bin/sh\necho called > \"" + qsMarker.toUtf8() + "\"\n");
        f.close();
        ::chmod(f.fileName().toUtf8().constData(), 0755);
    }

    const QString imgPath = tmp.path() + QStringLiteral("/wp.png");
    {
        QFile f(imgPath);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("PNG");
    }

    const QByteArray oldPath = qgetenv("PATH");
    qputenv("PATH", fakeBin.toUtf8() + ":" + oldPath);
    qputenv("XDG_CONFIG_HOME", (tmp.path() + QStringLiteral("/cfg")).toUtf8());
    qputenv("XDG_RUNTIME_DIR", (tmp.path() + QStringLiteral("/rt")).toUtf8());

    FakePortalTransport transport;
    PortalBackend backend(&transport);
    auto inv = std::make_shared<FakeInvocation>();
    backend.handleWallpaperCall(
        QStringLiteral("SetWallpaperURI"),
        {QStringLiteral("/req/wp1"), QStringLiteral("com.example.WP"), QString(),
         QUrl::fromLocalFile(imgPath).toString(), QVariantMap()},
        inv);

    QTRY_VERIFY_WITH_TIMEOUT(inv->replied, 3000);
    QTest::qWait(80);
    qputenv("PATH", oldPath);

    QCOMPARE(inv->value.first().toUInt(), 2U);
    QVERIFY(!QFileInfo::exists(qsMarker));
}

void TestPortal::appChooserPromptRoundtrip()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    qputenv("XDG_CONFIG_HOME", (tmp.path() + QStringLiteral("/cfg")).toUtf8());
    qputenv("XDG_RUNTIME_DIR", (tmp.path() + QStringLiteral("/rt")).toUtf8());

    FakePortalTransport transport;
    PortalBackend backend(&transport);
    auto inv = std::make_shared<FakeInvocation>();
    QVariantMap opts;
    opts.insert(QStringLiteral("filename"), QStringLiteral("notes.txt"));
    opts.insert(QStringLiteral("content_type"), QStringLiteral("text/plain"));
    backend.handleAppChooserCall(
        QStringLiteral("ChooseApplication"),
        {QStringLiteral("/req/ac1"), QStringLiteral("com.example.Caller"), QString(),
         QStringList{QStringLiteral("org.gnome.TextEditor")}, opts},
        inv);

    QCOMPARE(backend.pendingPromptCount(), 1);
    const QString reqId = backend.pendingPromptIds().first();
    QCOMPARE(backend.promptKind(reqId), QStringLiteral("ac"));

    QJsonObject result;
    result.insert(QStringLiteral("type"), QStringLiteral("appchooser_result"));
    result.insert(QStringLiteral("requestId"), reqId);
    result.insert(QStringLiteral("accepted"), true);
    result.insert(QStringLiteral("appId"), QStringLiteral("org.gnome.TextEditor"));
    result.insert(QStringLiteral("remember"), false);
    backend.handleShellMessage(result);

    QVERIFY(inv->replied);
    QCOMPARE(inv->value.at(0).toUInt(), 0U);
    QCOMPARE(inv->value.at(1).toMap().value(QStringLiteral("choice")).toString(),
             QStringLiteral("org.gnome.TextEditor"));
}

void TestPortal::screenshotAndPickColorPrompts()
{
    const QString xml = PortalDbus::desktopIntrospectionXml();
    QVERIFY(xml.contains(QStringLiteral("org.freedesktop.impl.portal.Screenshot")));

    FakePortalTransport transport;
    PortalBackend backend(&transport);
    QCOMPARE(backend.getProperty(QString::fromLatin1(PortalDbus::kScIface), QStringLiteral("version")).toUInt(), 2U);

    // Screenshot roundtrip
    auto scInv = std::make_shared<FakeInvocation>();
    QVariantMap scOpts;
    scOpts.insert(QStringLiteral("interactive"), true);
    backend.handleScreenshotCall(
        QStringLiteral("Screenshot"),
        {QStringLiteral("/req/sc1"), QStringLiteral("com.example.App"), QString(), scOpts},
        scInv);
    QCOMPARE(backend.pendingPromptCount(), 1);
    const QString scReq = backend.pendingPromptIds().first();
    QCOMPARE(backend.promptKind(scReq), QStringLiteral("sc"));

    backend.handleShellMessage(QJsonObject{
        {QStringLiteral("type"), QStringLiteral("screenshot_result")},
        {QStringLiteral("requestId"), scReq},
        {QStringLiteral("accepted"), true},
        {QStringLiteral("uri"), QStringLiteral("file:///tmp/shot.png")},
    });
    QVERIFY(scInv->replied);
    QCOMPARE(scInv->value.at(0).toUInt(), 0U);
    QCOMPARE(scInv->value.at(1).toMap().value(QStringLiteral("uri")).toString(),
             QStringLiteral("file:///tmp/shot.png"));

    // PickColor roundtrip
    auto pcInv = std::make_shared<FakeInvocation>();
    backend.handleScreenshotCall(
        QStringLiteral("PickColor"),
        {QStringLiteral("/req/pc1"), QStringLiteral("com.example.App"), QString(), QVariantMap{}},
        pcInv);
    QCOMPARE(backend.pendingPromptCount(), 1);
    const QString pcReq = backend.pendingPromptIds().first();
    QCOMPARE(backend.promptKind(pcReq), QStringLiteral("pc"));

    backend.handleShellMessage(QJsonObject{
        {QStringLiteral("type"), QStringLiteral("pickcolor_result")},
        {QStringLiteral("requestId"), pcReq},
        {QStringLiteral("accepted"), true},
        {QStringLiteral("r"), 0.25},
        {QStringLiteral("g"), 0.5},
        {QStringLiteral("b"), 1.0},
    });
    QVERIFY(pcInv->replied);
    QCOMPARE(pcInv->value.at(0).toUInt(), 0U);
    const auto color = pcInv->value.at(1).toMap().value(QStringLiteral("color")).value<PortalColor>();
    QCOMPARE(color.r, 0.25);
    QCOMPARE(color.g, 0.5);
    QCOMPARE(color.b, 1.0);
}

void TestPortal::screenSaverSocket2AndActiveChanged()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString rt = tmp.path() + QStringLiteral("/rt");
    QDir().mkpath(rt + QStringLiteral("/hypr/s2-live"));
    ::chmod(rt.toUtf8().constData(), 0700);
    qputenv("XDG_RUNTIME_DIR", rt.toUtf8());
    qputenv("HYPRLAND_INSTANCE_SIGNATURE", "s2-live");

    const QString s2Path = rt + QStringLiteral("/hypr/s2-live/.socket2.sock");
    QLocalServer srv;
    QLocalServer::removeServer(s2Path);
    QVERIFY(srv.listen(s2Path));

    QLocalSocket *peer = nullptr;
    QObject::connect(&srv, &QLocalServer::newConnection, &srv, [&]() {
        peer = srv.nextPendingConnection();
    });

    FakeScreenSaverTransport transport;
    FakeLogindBridge logind;
    logind.deliverAsyncFds = false;
    ScreenSaverService svc(&transport, &logind);

    QTRY_VERIFY_WITH_TIMEOUT(peer != nullptr, 1000);

    peer->write("sessionlock>>1\n");
    peer->flush();
    QTRY_COMPARE_WITH_TIMEOUT(transport.activeChanges.size(), 1, 1000);

    auto invA = std::make_shared<FakeInvocation>();
    svc.handleCall(QStringLiteral(":1.2"), QStringLiteral("GetActive"), {}, invA);
    QCOMPARE(invA->value.first().toBool(), true);

    peer->write("sessionlock>>0\n");
    peer->flush();
    QTRY_COMPARE_WITH_TIMEOUT(transport.activeChanges.size(), 2, 1000);

    auto invB = std::make_shared<FakeInvocation>();
    svc.handleCall(QStringLiteral(":1.2"), QStringLiteral("GetActive"), {}, invB);
    QCOMPARE(invB->value.first().toBool(), false);
    QCOMPARE(transport.activeChanges, QList<bool>({true, false}));

    svc.dropHyprSocket2();
    srv.close();
}

void TestPortal::screenSaverInhibitorCapsAndCleanup()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    qputenv("XDG_RUNTIME_DIR", (tmp.path() + QStringLiteral("/rt")).toUtf8());
    qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");

    FakeScreenSaverTransport transport;
    FakeLogindBridge logind;
    ScreenSaverService svc(&transport, &logind);

    QList<quint32> cookies;
    for (int i = 0; i < ScreenSaverService::kMaxInhibitorsPerSender; ++i) {
        auto inv = std::make_shared<FakeInvocation>();
        svc.handleCall(QStringLiteral(":1.spam"), QStringLiteral("Inhibit"),
                       {QStringLiteral("app"), QStringLiteral("r%1").arg(i)}, inv);
        QVERIFY(inv->errorName.isEmpty());
        QVERIFY(inv->replied);
        cookies.append(inv->value.first().toUInt());
    }

    // 33rd inhibitor from same sender -> LimitsExceeded
    auto invOver = std::make_shared<FakeInvocation>();
    svc.handleCall(QStringLiteral(":1.spam"), QStringLiteral("Inhibit"),
                   {QStringLiteral("app"), QStringLiteral("too-many")}, invOver);
    QCOMPARE(invOver->errorName, QStringLiteral("org.freedesktop.DBus.Error.LimitsExceeded"));

    // UnInhibit from wrong sender -> AccessDenied
    auto invWrong = std::make_shared<FakeInvocation>();
    svc.handleCall(QStringLiteral(":1.other"), QStringLiteral("UnInhibit"),
                   {QVariant::fromValue<quint32>(cookies.first())}, invWrong);
    QCOMPARE(invWrong->errorName, QStringLiteral("org.freedesktop.DBus.Error.AccessDenied"));

    // Total cap of 256 across senders
    for (int s = 1; s < 8; ++s) {
        const QString sender = QStringLiteral(":1.s%1").arg(s);
        for (int i = 0; i < ScreenSaverService::kMaxInhibitorsPerSender; ++i) {
            auto inv = std::make_shared<FakeInvocation>();
            svc.handleCall(sender, QStringLiteral("Inhibit"),
                           {QStringLiteral("app"), QStringLiteral("r")}, inv);
            QVERIFY(inv->errorName.isEmpty());
        }
    }
    QCOMPARE(svc.inhibitorCount(), ScreenSaverService::kMaxInhibitorsTotal);

    auto invTotalOver = std::make_shared<FakeInvocation>();
    svc.handleCall(QStringLiteral(":1.extra"), QStringLiteral("Inhibit"),
                   {QStringLiteral("app"), QStringLiteral("r")}, invTotalOver);
    QCOMPARE(invTotalOver->errorName, QStringLiteral("org.freedesktop.DBus.Error.LimitsExceeded"));

    // NameOwnerChanged cleans up all inhibitors for vanished sender
    svc.onNameOwnerChanged(QStringLiteral(":1.spam"), QStringLiteral(":1.spam"), QString());
    QCOMPARE(svc.inhibitorCount(), ScreenSaverService::kMaxInhibitorsTotal - ScreenSaverService::kMaxInhibitorsPerSender);
}

void TestPortal::screenSaverPrepareForSleepAndWakeDpms()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString cfg = tmp.path() + QStringLiteral("/cfg");
    const QString binDir = tmp.path() + QStringLiteral("/fake-bin");
    const QString lockDir = cfg + QStringLiteral("/quickshell/LerpLock");
    QDir().mkpath(lockDir);
    QDir().mkpath(binDir);

    const QString lockLog = tmp.path() + QStringLiteral("/lock.log");
    const QString dpmsLog = tmp.path() + QStringLiteral("/dpms.log");

    {
        QFile f(lockDir + QStringLiteral("/lock-via-ipc.sh"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("#!/bin/sh\nprintf \"%s\\n\" \"$*\" >> \"" + lockLog.toUtf8() + "\"\nsleep 0.12\n");
        f.close();
        ::chmod(f.fileName().toUtf8().constData(), 0755);
    }
    {
        QFile f(binDir + QStringLiteral("/hyprctl"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("#!/bin/sh\nprintf \"%s\\n\" \"$*\" >> \"" + dpmsLog.toUtf8() + "\"\n");
        f.close();
        ::chmod(f.fileName().toUtf8().constData(), 0755);
    }

    const QByteArray oldPath = qgetenv("PATH");
    qputenv("XDG_CONFIG_HOME", cfg.toUtf8());
    qputenv("XDG_RUNTIME_DIR", (tmp.path() + QStringLiteral("/rt")).toUtf8());
    qputenv("PATH", binDir.toUtf8() + ":" + oldPath);
    qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");

    FakeScreenSaverTransport transport;
    FakeLogindBridge logind;
    ScreenSaverService svc(&transport, &logind);

    QTRY_VERIFY_WITH_TIMEOUT(svc.sleepInhibitFd() >= 0, 1000);
    QCOMPARE(logind.calls.size(), 1);
    QCOMPARE(logind.calls[0].what, QStringLiteral("sleep"));
    QCOMPARE(logind.calls[0].mode, QStringLiteral("delay"));
    const int firstFd = svc.sleepInhibitFd();
    QVERIFY(isFdOpen(firstFd));

    // PrepareForSleep(true): FD stays open while lock-via-ipc.sh --wait runs
    const int genBefore = svc.sleepGen();
    svc.onPrepareForSleep(true);
    QCOMPARE(svc.sleepGen(), genBefore + 1);
    QVERIFY(svc.sleepLockInFlight());
    QVERIFY(isFdOpen(firstFd));

    // Wait for lock-via-ipc.sh --wait to finish and release the FD
    QTRY_VERIFY_WITH_TIMEOUT(svc.sleepInhibitFd() < 0 && !svc.sleepLockInFlight(), 2000);
    QVERIFY(!isFdOpen(firstFd));

    {
        QFile f(lockLog);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(f.readAll()).trimmed(), QStringLiteral("--wait"));
    }

    // PrepareForSleep(false): re-acquire inhibitor and wake displays via DPMS
    svc.onPrepareForSleep(false);
    QCOMPARE(svc.sleepGen(), genBefore + 2);
    QTRY_VERIFY_WITH_TIMEOUT(svc.sleepInhibitFd() >= 0, 1000);
    QCOMPARE(logind.calls.size(), 2);
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(dpmsLog), 1000);
    {
        QFile f(dpmsLog);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(f.readAll()).trimmed(),
                 QStringLiteral("dispatch hl.dsp.dpms({ action = \"on\" })"));
    }

    // Fallback without lock-via-ipc.sh: holds sleep FD until setLockActive(true)
    QFile::remove(lockDir + QStringLiteral("/lock-via-ipc.sh"));
    int pfd[2] = {-1, -1};
    QCOMPARE(::pipe(pfd), 0);
    ::close(pfd[1]);
    svc.setSleepInhibitFdForTest(pfd[0]);
    svc.setS2StateForTest(true, false);
    svc.onPrepareForSleep(true);
    QVERIFY(svc.sleepInhibitFd() >= 0);
    QVERIFY(svc.sleepLockInFlight());

    svc.setLockActive(true);
    QCOMPARE(svc.sleepInhibitFd(), -1);
    QVERIFY(!svc.sleepLockInFlight());

    qputenv("PATH", oldPath);
}

void TestPortal::sharePickerWrapperRoundtrip()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString rt = tmp.path();
    ::chmod(rt.toUtf8().constData(), 0700);
    const QString sockPath = rt + QStringLiteral("/lerp-globalshortcuts.sock");

    const QString picker = QStringLiteral(LERP_REPO_ROOT "/bin/lerp-share-picker");
    const QString devBin = QStringLiteral(LERP_BUILD_DIR "/lerp-dev");
    QVERIFY(QFileInfo(picker).isExecutable());
    QVERIFY(QFileInfo(devBin).isExecutable());

    auto runCase = [&](bool accept, QJsonObject *receivedMsg, int *exitCode, QString *stdoutText) {
        QLocalServer srv;
        QLocalServer::removeServer(sockPath);
        QVERIFY(srv.listen(sockPath));

        QObject::connect(&srv, &QLocalServer::newConnection, &srv, [&]() {
            QLocalSocket *peer = srv.nextPendingConnection();
            QObject::connect(peer, &QLocalSocket::readyRead, peer, [peer, accept, receivedMsg]() {
                const QByteArray raw = peer->readAll().trimmed();
                const QJsonObject msg = QJsonDocument::fromJson(raw).object();
                *receivedMsg = msg;
                QJsonObject reply;
                reply.insert(QStringLiteral("type"), QStringLiteral("screencast_result"));
                reply.insert(QStringLiteral("requestId"), msg.value(QStringLiteral("requestId")).toString());
                reply.insert(QStringLiteral("accepted"), accept);
                reply.insert(QStringLiteral("selection"),
                             accept ? QStringLiteral("[SELECTION]r/screen:DP-1") : QString());
                reply.insert(QStringLiteral("remember"), true);
                peer->write(QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n');
                peer->flush();
                peer->disconnectFromServer();
            });
        });

        QProcess proc;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("XDG_RUNTIME_DIR"), rt);
        env.insert(QStringLiteral("LERP_DEV"), devBin);
        env.insert(QStringLiteral("XDPH_WINDOW_SHARING_LIST"),
                   QStringLiteral("[HC>]42[HT>]kitty[HT>]Shell[HT>]0x1[HE>]"));
        proc.setProcessEnvironment(env);
        proc.start(picker, {QStringLiteral("-r")});
        QVERIFY(proc.waitForStarted(2000));

        QTRY_VERIFY_WITH_TIMEOUT(proc.state() == QProcess::NotRunning, 5000);
        *exitCode = proc.exitCode();
        *stdoutText = QString::fromUtf8(proc.readAllStandardOutput()).trimmed();
        srv.close();
    };

    QJsonObject msg1;
    int rc1 = -1;
    QString out1;
    runCase(true, &msg1, &rc1, &out1);
    QCOMPARE(rc1, 0);
    QCOMPARE(out1, QStringLiteral("[SELECTION]r/screen:DP-1"));
    QCOMPARE(msg1.value(QStringLiteral("type")).toString(), QStringLiteral("screencast_prompt"));
    QCOMPARE(msg1.value(QStringLiteral("allowRestore")).toBool(), true);
    QCOMPARE(msg1.value(QStringLiteral("windows")).toArray().first().toObject().value(QStringLiteral("id")).toString(),
             QStringLiteral("42"));

    QJsonObject msg2;
    int rc2 = -1;
    QString out2;
    runCase(false, &msg2, &rc2, &out2);
    QCOMPARE(rc2, 1);
    QVERIFY(out2.isEmpty());
}

void TestPortal::dialogPromptWrapperRoundtrip()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString rt = tmp.path();
    ::chmod(rt.toUtf8().constData(), 0700);
    const QString sockPath = rt + QStringLiteral("/lerp-globalshortcuts.sock");

    const QString dialogWrapper = QStringLiteral(LERP_REPO_ROOT "/bin/lerp-dialog");
    const QString devBin = QStringLiteral(LERP_BUILD_DIR "/lerp-dev");
    QVERIFY(QFileInfo(dialogWrapper).isExecutable());
    QVERIFY(QFileInfo(devBin).isExecutable());

    auto runCase = [&](const QString &chosenButton, QJsonObject *receivedMsg, int *exitCode, QString *stdoutText) {
        QLocalServer srv;
        QLocalServer::removeServer(sockPath);
        QVERIFY(srv.listen(sockPath));

        QObject::connect(&srv, &QLocalServer::newConnection, &srv, [&]() {
            QLocalSocket *peer = srv.nextPendingConnection();
            QObject::connect(peer, &QLocalSocket::readyRead, peer, [peer, chosenButton, receivedMsg]() {
                const QByteArray raw = peer->readAll().trimmed();
                const QJsonObject msg = QJsonDocument::fromJson(raw).object();
                *receivedMsg = msg;
                QJsonObject reply;
                reply.insert(QStringLiteral("type"), QStringLiteral("dialog_result"));
                reply.insert(QStringLiteral("requestId"), msg.value(QStringLiteral("requestId")).toString());
                reply.insert(QStringLiteral("button"), chosenButton);
                peer->write(QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n');
                peer->flush();
                peer->disconnectFromServer();
            });
        });

        QProcess proc;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("XDG_RUNTIME_DIR"), rt);
        env.insert(QStringLiteral("LERP_DEV"), devBin);
        env.insert(QStringLiteral("LERP_DIALOG_FALLBACK"), QStringLiteral("none"));
        proc.setProcessEnvironment(env);
        proc.start(dialogWrapper, {
            QStringLiteral("--title"), QStringLiteral("Screen Capture Permission"),
            QStringLiteral("--text"), QStringLiteral("obs-studio wants to capture your screen."),
            QStringLiteral("--buttons"), QStringLiteral("Deny;Allow once;Allow"),
            QStringLiteral("--kind"), QStringLiteral("permission"),
            QStringLiteral("--app"), QStringLiteral("obs-studio"),
            QStringLiteral("--hint"), QStringLiteral("Manage permissions in Settings."),
        });
        QVERIFY(proc.waitForStarted(2000));

        QTRY_VERIFY_WITH_TIMEOUT(proc.state() == QProcess::NotRunning, 5000);
        *exitCode = proc.exitCode();
        *stdoutText = QString::fromUtf8(proc.readAllStandardOutput()).trimmed();
        srv.close();
    };

    QJsonObject msg1;
    int rc1 = -1;
    QString out1;
    runCase(QStringLiteral("Allow once"), &msg1, &rc1, &out1);
    QCOMPARE(rc1, 0);
    QCOMPARE(out1, QStringLiteral("Allow once"));
    QCOMPARE(msg1.value(QStringLiteral("type")).toString(), QStringLiteral("dialog_prompt"));
    QCOMPARE(msg1.value(QStringLiteral("kind")).toString(), QStringLiteral("permission"));
    QCOMPARE(msg1.value(QStringLiteral("app")).toString(), QStringLiteral("obs-studio"));
    QCOMPARE(msg1.value(QStringLiteral("title")).toString(), QStringLiteral("Screen Capture Permission"));
    QCOMPARE(msg1.value(QStringLiteral("text")).toString(), QStringLiteral("obs-studio wants to capture your screen."));
    QCOMPARE(msg1.value(QStringLiteral("hint")).toString(), QStringLiteral("Manage permissions in Settings."));
    const QJsonArray btns = msg1.value(QStringLiteral("buttons")).toArray();
    QCOMPARE(btns.size(), 3);
    QCOMPARE(btns.at(0).toString(), QStringLiteral("Deny"));
    QCOMPARE(btns.at(1).toString(), QStringLiteral("Allow once"));
    QCOMPARE(btns.at(2).toString(), QStringLiteral("Allow"));

    // Empty / dismissed response exits 1 with empty stdout
    QJsonObject msg2;
    int rc2 = -1;
    QString out2;
    runCase(QString(), &msg2, &rc2, &out2);
    QCOMPARE(rc2, 1);
    QVERIFY(out2.isEmpty());

    // Offline socket with fallback disabled exits 1 cleanly without hanging
    {
        QProcess proc;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("XDG_RUNTIME_DIR"), rt);
        env.insert(QStringLiteral("LERP_DEV"), devBin);
        env.insert(QStringLiteral("LERP_DIALOG_FALLBACK"), QStringLiteral("none"));
        proc.setProcessEnvironment(env);
        proc.start(dialogWrapper, {
            QStringLiteral("--title"), QStringLiteral("Offline"),
            QStringLiteral("--text"), QStringLiteral("No socket"),
            QStringLiteral("--buttons"), QStringLiteral("OK"),
        });
        QVERIFY(proc.waitForStarted(2000));
        QTRY_VERIFY_WITH_TIMEOUT(proc.state() == QProcess::NotRunning, 5000);
        QCOMPARE(proc.exitCode(), 1);
    }
}

void TestPortal::fileChooserPortal()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString rt = tmp.path();
    const QString poolSockPath = rt + QStringLiteral("/pool.sock");
    const QString workerSockPath = rt + QStringLiteral("/worker.sock");
    qputenv("LERPKIT_POOL_SOCKET", poolSockPath.toUtf8());
    qputenv("LERP_PORTAL_NO_SPAWN_POOL", "1");

    FakePortalTransport transport;
    PortalBackend backend(&transport);

    QCOMPARE(backend.getProperty(QString::fromLatin1(PortalDbus::kFcIface), QStringLiteral("version")).toUInt(), 4U);
    QVERIFY(PortalDbus::desktopIntrospectionXml().contains(QStringLiteral("org.freedesktop.impl.portal.FileChooser")));

    // 1. Offline lerpkit-pool returns error code 2 cleanly without hanging
    {
        auto inv = std::make_shared<FakeInvocation>();
        backend.handleFileChooserCall(
            QStringLiteral("OpenFile"),
            {QVariant::fromValue(QDBusObjectPath(QStringLiteral("/req/fc_offline"))),
             QStringLiteral("org.example.App"),
             QString(),
             QStringLiteral("Open"),
             QVariantMap{}},
            inv);
        QVERIFY(inv->replied);
        QCOMPARE(inv->value.first().toUInt(), 2U);
    }

    // 2. Roundtrip SaveFile through live 2-hop lerpkit-pool (alloc\tchooser -> SOCK -> wait\tchooser\t<json> -> RESULT)
    // Run the mock pool allocator on a background POSIX thread (mirroring the real lerpkit-pool process)
    // because PortalBackend performs the sub-millisecond alloc handshake synchronously.
    ::unlink(poolSockPath.toUtf8().constData());
    const int poolListenFd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    QVERIFY(poolListenFd >= 0);
    sockaddr_un poolAddr{};
    poolAddr.sun_family = AF_UNIX;
    std::strncpy(poolAddr.sun_path, poolSockPath.toUtf8().constData(), sizeof(poolAddr.sun_path) - 1);
    QCOMPARE(::bind(poolListenFd, reinterpret_cast<sockaddr*>(&poolAddr), sizeof(poolAddr)), 0);
    QCOMPARE(::listen(poolListenFd, 8), 0);

    std::atomic<bool> stopPool{false};
    const QByteArray workerSockReply = "SOCK " + workerSockPath.toUtf8() + '\n';
    std::thread poolThread([poolListenFd, &stopPool, workerSockReply]() {
        while (!stopPool.load()) {
            const int cfd = ::accept(poolListenFd, nullptr, nullptr);
            if (cfd < 0) break;
            char buf[256]{};
            const ssize_t n = ::read(cfd, buf, sizeof(buf) - 1);
            if (n > 0 && QByteArray(buf, n).trimmed() == "alloc\tchooser") {
                const ssize_t ignored = ::write(cfd, workerSockReply.constData(), static_cast<std::size_t>(workerSockReply.size()));
                Q_UNUSED(ignored);
            }
            ::close(cfd);
        }
    });

    QLocalServer workerSrv;
    QLocalServer::removeServer(workerSockPath);
    QVERIFY(workerSrv.listen(workerSockPath));

    QJsonObject lastSpec;
    bool holdOpen = false;
    bool peerDisconnected = false;
    QObject::connect(&workerSrv, &QLocalServer::newConnection, &workerSrv, [&]() {
        QLocalSocket *peer = workerSrv.nextPendingConnection();
        QObject::connect(peer, &QLocalSocket::disconnected, peer, [peer, &peerDisconnected]() {
            peerDisconnected = true;
            peer->deleteLater();
        });
        QObject::connect(peer, &QLocalSocket::readyRead, peer, [peer, &lastSpec, &holdOpen]() {
            const QByteArray line = peer->readAll().trimmed();
            const QList<QByteArray> parts = line.split('\t');
            if (parts.size() >= 3 && parts[0] == "wait" && parts[1] == "chooser") {
                lastSpec = QJsonDocument::fromJson(parts[2]).object();
                if (holdOpen)
                    return;
                QJsonObject reply;
                reply.insert(QStringLiteral("accepted"), true);
                QJsonArray uris;
                uris.append(QStringLiteral("file:///tmp/picked.txt"));
                reply.insert(QStringLiteral("uris"), uris);
                reply.insert(QStringLiteral("current_filter_index"), 1);
                QJsonObject choicesReply;
                choicesReply.insert(QStringLiteral("encoding"), QStringLiteral("utf8"));
                reply.insert(QStringLiteral("choices"), choicesReply);
                peer->write("RESULT " + QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n');
                peer->flush();
                peer->disconnectFromServer();
            }
        });
    });

    {
        auto inv = std::make_shared<FakeInvocation>();
        QVariantMap opts;
        opts.insert(QStringLiteral("current_folder"), QByteArray("/tmp\0", 5));
        opts.insert(QStringLiteral("current_name"), QStringLiteral("notes.md"));
        opts.insert(QStringLiteral("accept_label"), QStringLiteral("_Save"));
        PortalFileFilterList filterList;
        filterList.append(PortalFileFilter{QStringLiteral("Markdown"), {{0U, QStringLiteral("*.md")}}});
        filterList.append(PortalFileFilter{QStringLiteral("All Files"), {{0U, QStringLiteral("*")}}});
        opts.insert(QStringLiteral("filters"), QVariant::fromValue(filterList));
        opts.insert(QStringLiteral("current_filter"), QVariant::fromValue(filterList.at(1)));
        backend.handleFileChooserCall(
            QStringLiteral("SaveFile"),
            {QVariant::fromValue(QDBusObjectPath(QStringLiteral("/req/fc_save"))),
             QStringLiteral("org.example.Editor"),
             QString(),
             QStringLiteral("Save Document"),
             opts},
            inv);
        QTRY_VERIFY_WITH_TIMEOUT(inv->replied, 2000);
        QCOMPARE(inv->value.first().toUInt(), 0U);
        const QVariantMap res = inv->value.at(1).toMap();
        QCOMPARE(res.value(QStringLiteral("uris")).toStringList(), QStringList{QStringLiteral("file:///tmp/picked.txt")});
        const auto retFilter = res.value(QStringLiteral("current_filter")).value<PortalFileFilter>();
        QCOMPARE(retFilter.name, QStringLiteral("All Files"));
        const auto retChoices = res.value(QStringLiteral("choices")).value<PortalChoicePairList>();
        QCOMPARE(retChoices.size(), 1);
        QCOMPARE(retChoices.first().id, QStringLiteral("encoding"));
        QCOMPARE(retChoices.first().value, QStringLiteral("utf8"));
        QCOMPARE(lastSpec.value(QStringLiteral("mode")).toString(), QStringLiteral("save"));
        QCOMPARE(lastSpec.value(QStringLiteral("current_folder")).toString(), QStringLiteral("/tmp"));
        QCOMPARE(lastSpec.value(QStringLiteral("current_name")).toString(), QStringLiteral("notes.md"));
        QCOMPARE(lastSpec.value(QStringLiteral("filters")).toArray().size(), 2);
        QCOMPARE(lastSpec.value(QStringLiteral("current_filter_index")).toInt(), 1);
    }

    // 3. Request.Close() cancels the dialog and drops the worker socket
    {
        holdOpen = true;
        peerDisconnected = false;
        auto inv = std::make_shared<FakeInvocation>();
        const QString reqPath = QStringLiteral("/req/fc_cancel");
        backend.handleFileChooserCall(
            QStringLiteral("OpenFile"),
            {QVariant::fromValue(QDBusObjectPath(reqPath)),
             QStringLiteral("org.example.App"),
             QString(),
             QStringLiteral("Pick"),
             QVariantMap{}},
            inv);
        QTRY_VERIFY_WITH_TIMEOUT(transport.requests.contains(reqPath), 2000);
        transport.requests.value(reqPath)();
        QVERIFY(inv->replied);
        QCOMPARE(inv->value.first().toUInt(), 2U);
        QTRY_VERIFY_WITH_TIMEOUT(peerDisconnected, 2000);
    }

    workerSrv.close();
    stopPool.store(true);
    ::shutdown(poolListenFd, SHUT_RDWR);
    ::close(poolListenFd);
    if (poolThread.joinable()) poolThread.join();
    ::unlink(poolSockPath.toUtf8().constData());
    qunsetenv("LERPKIT_POOL_SOCKET");
    qunsetenv("LERP_PORTAL_NO_SPAWN_POOL");
}

QTEST_MAIN(TestPortal)
#include "tst_portal.moc"
