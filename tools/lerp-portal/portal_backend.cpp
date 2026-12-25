#include "portal_backend.h"
#include "background.h"
#include "keymaps.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>
#include <QDBusVariant>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QThread>
#include <QUrl>
#include <QUuid>

#include <chrono>
#include <unistd.h>

namespace {

constexpr qsizetype kMaxShellBufBytes = 1024 * 1024;
constexpr qsizetype kShellReadChunkBytes = 64 * 1024;
constexpr quint32 kKeyboardDevice = 1U;

QVariant unwrapVariant(const QVariant &v)
{
    return (v.userType() == qMetaTypeId<QDBusVariant>())
        ? v.value<QDBusVariant>().variant()
        : v;
}

QString extractObjectPath(const QVariant &v)
{
    const QVariant u = unwrapVariant(v);
    return (u.userType() == qMetaTypeId<QDBusObjectPath>())
        ? u.value<QDBusObjectPath>().path()
        : u.toString();
}

QVariantMap extractVariantMap(const QVariant &v)
{
    const QVariant u = unwrapVariant(v);
    if (u.userType() == qMetaTypeId<QDBusArgument>()) {
        QVariantMap map;
        const QDBusArgument arg = u.value<QDBusArgument>();
        arg.beginMap();
        while (!arg.atEnd()) {
            QString key;
            QVariant val;
            arg.beginMapEntry();
            arg >> key >> val;
            arg.endMapEntry();
            map.insert(key, unwrapVariant(val));
        }
        arg.endMap();
        return map;
    }
    QVariantMap raw = u.toMap();
    for (auto it = raw.begin(); it != raw.end(); ++it)
        it.value() = unwrapVariant(it.value());
    return raw;
}

PortalShortcutList extractShortcutList(const QVariant &v)
{
    const QVariant u = unwrapVariant(v);
    if (u.userType() == qMetaTypeId<PortalShortcutList>())
        return u.value<PortalShortcutList>();
    PortalShortcutList list;
    if (u.userType() == qMetaTypeId<QDBusArgument>()) {
        const QDBusArgument arg = u.value<QDBusArgument>();
        arg.beginArray();
        while (!arg.atEnd()) {
            PortalShortcut sc;
            arg >> sc;
            for (auto it = sc.props.begin(); it != sc.props.end(); ++it)
                it.value() = unwrapVariant(it.value());
            list.append(sc);
        }
        arg.endArray();
    }
    return list;
}

QStringList extractStringList(const QVariant &v)
{
    const QVariant u = unwrapVariant(v);
    if (u.userType() == qMetaTypeId<QDBusArgument>()) {
        QStringList out;
        const QDBusArgument arg = u.value<QDBusArgument>();
        arg.beginArray();
        while (!arg.atEnd()) {
            QString s;
            arg >> s;
            out.append(s);
        }
        arg.endArray();
        return out;
    }
    return u.toStringList();
}

quint64 monotonicMs()
{
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<quint64>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

void replyPortal(const PortalInvocationPtr &inv, quint32 code, const QVariantMap &res = {})
{
    if (inv)
        inv->returnValue({QVariant::fromValue<quint32>(code), res});
}

bool requireArgs(const QVariantList &args,
                 qsizetype minCount,
                 const QString &method,
                 const PortalInvocationPtr &inv)
{
    if (args.size() >= minCount)
        return true;
    inv->returnError(QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"), method);
    return false;
}

void replyUnknownMethod(const PortalInvocationPtr &inv, const QString &method)
{
    inv->returnError(QStringLiteral("org.freedesktop.DBus.Error.UnknownMethod"), method);
}

bool updateHeldMod(QSet<QString> &held, const QString &mod, int state)
{
    if (mod.isEmpty())
        return false;
    if (state != 0)
        held.insert(mod);
    else
        held.remove(mod);
    return true;
}

} // namespace

PortalBackend::PortalBackend(PortalTransport *transport, QObject *parent)
    : QObject(parent)
    , m_transport(transport)
    , m_store(PortalStores::configDir() + QStringLiteral("/lerp/global-shortcuts.json"))
    , m_rdGrants(PortalStores::configDir() + QStringLiteral("/lerp/remote-desktop.json"))
{
    connectShell();
    initSettingsPortalAdapter();
    m_reconnectTimer.setInterval(1000);
    connect(&m_reconnectTimer, &QTimer::timeout, this, &PortalBackend::ensureShellConnected);
    m_reconnectTimer.start();
}

PortalBackend::~PortalBackend()
{
    m_reconnectTimer.stop();
    dropShell();
}

QVariant PortalBackend::getProperty(const QString &iface, const QString &prop) const
{
    return getAllProperties(iface).value(prop);
}

QVariantMap PortalBackend::getAllProperties(const QString &iface) const
{
    QVariantMap out;
    if (iface == QLatin1String(PortalDbus::kGsIface)
        || iface == QLatin1String(PortalDbus::kAcIface)
        || iface == QLatin1String(PortalDbus::kScIface)
        || iface == QLatin1String(PortalDbus::kSettingsIface)) {
        out.insert(QStringLiteral("version"), QVariant::fromValue<quint32>(2));
    } else if (iface == QLatin1String(PortalDbus::kFcIface)) {
        out.insert(QStringLiteral("version"), QVariant::fromValue<quint32>(4));
    } else if (iface == QLatin1String(PortalDbus::kRdIface)) {
        out.insert(QStringLiteral("AvailableDeviceTypes"), QVariant::fromValue<quint32>(kKeyboardDevice));
        out.insert(QStringLiteral("version"), QVariant::fromValue<quint32>(1));
    } else if (iface == QLatin1String(PortalDbus::kWpIface)
               || iface == QLatin1String(PortalDbus::kBgIface)) {
        out.insert(QStringLiteral("version"), QVariant::fromValue<quint32>(1));
    }
    return out;
}

bool PortalBackend::isPromptMessageType(const QString &type) const
{
    return type == QLatin1String("prompt")
        || type == QLatin1String("remote_prompt")
        || type == QLatin1String("appchooser_prompt")
        || type == QLatin1String("screenshot_prompt")
        || type == QLatin1String("pickcolor_prompt");
}

bool PortalBackend::isActivePrompt(const QJsonObject &msg) const
{
    const QString type = msg.value(QStringLiteral("type")).toString();
    const QString reqId = msg.value(QStringLiteral("requestId")).toString();
    return isPromptMessageType(type) && !reqId.isEmpty() && m_pendingPrompts.contains(reqId);
}

bool PortalBackend::connectShell()
{
    if (m_sock != nullptr)
        return true;

    const QString path = PortalStores::shellSocketPath();
    if (!PortalStores::isOwnedUnixSocket(path))
        return false;

    auto *sock = new QLocalSocket(this);
    sock->connectToServer(path);
    if (sock->state() != QLocalSocket::ConnectedState && !sock->waitForConnected(200)) {
        sock->deleteLater();
        return false;
    }

    if (!PortalStores::verifyPeerUid(static_cast<int>(sock->socketDescriptor()))) {
        PortalStores::portalLog(QStringLiteral("shell socket peer UID mismatch; dropping %1").arg(path));
        sock->abort();
        sock->deleteLater();
        return false;
    }

    m_sock = sock;
    m_sockBuf.clear();
    connect(m_sock, &QLocalSocket::readyRead, this, &PortalBackend::onShellReadyRead);
    connect(m_sock, &QLocalSocket::disconnected, this, &PortalBackend::onShellDisconnected);
    connect(m_sock, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError) {
        dropShell();
    });

    PortalStores::portalLog(QStringLiteral("connected to shell socket %1").arg(path));
    syncToShell();
    if (m_sock == nullptr)
        return false;

    const QList<QJsonObject> queued = std::move(m_queuedMessages);
    m_queuedMessages.clear();
    for (int i = 0; i < queued.size(); ++i) {
        const QJsonObject &msg = queued.at(i);
        const bool isPrompt = isPromptMessageType(msg.value(QStringLiteral("type")).toString());
        if (isPrompt && !isActivePrompt(msg))
            continue;
        if (sendShell(msg, true, false)) {
            if (isPrompt) {
                auto it = m_pendingPrompts.find(msg.value(QStringLiteral("requestId")).toString());
                if (it != m_pendingPrompts.end())
                    it->sent = true;
            }
        } else {
            for (int j = i + 1; j < queued.size(); ++j) {
                const QJsonObject &rest = queued.at(j);
                const bool restPrompt = isPromptMessageType(rest.value(QStringLiteral("type")).toString());
                if (!restPrompt || isActivePrompt(rest))
                    queueShellMessage(rest);
            }
            return false;
        }
    }
    return true;
}

void PortalBackend::ensureShellConnected()
{
    if (m_sock == nullptr)
        connectShell();
}

void PortalBackend::dropShell()
{
    if (m_sock != nullptr) {
        QLocalSocket *old = m_sock;
        m_sock = nullptr;
        old->disconnect(this);
        old->abort();
        old->deleteLater();
    }
    m_sockBuf.clear();
}

void PortalBackend::queueShellMessage(const QJsonObject &payload)
{
    if (m_queuedMessages.size() >= 128)
        m_queuedMessages.removeFirst();
    m_queuedMessages.append(payload);
}

bool PortalBackend::sendShell(const QJsonObject &payload,
                              bool queueIfOffline,
                              bool allowReconnect)
{
    if (m_sock == nullptr && allowReconnect)
        connectShell();
    if (m_sock == nullptr || m_sock->state() != QLocalSocket::ConnectedState) {
        if (queueIfOffline)
            queueShellMessage(payload);
        return false;
    }

    const QByteArray bytes = QJsonDocument(payload).toJson(QJsonDocument::Compact) + '\n';
    if (m_sock->write(bytes) != bytes.size()) {
        PortalStores::portalLog(QStringLiteral("shell socket write failed: %1").arg(m_sock->errorString()));
        dropShell();
        if (queueIfOffline)
            queueShellMessage(payload);
        return false;
    }
    m_sock->flush();
    if (m_sock == nullptr || m_sock->state() != QLocalSocket::ConnectedState) {
        if (m_sock != nullptr) {
            PortalStores::portalLog(QStringLiteral("shell socket closed during flush: %1").arg(m_sock->errorString()));
            dropShell();
        }
        if (queueIfOffline)
            queueShellMessage(payload);
        return false;
    }
    return true;
}

void PortalBackend::onShellReadyRead()
{
    while (m_sock != nullptr && m_sock->bytesAvailable() > 0) {
        const QByteArray chunk = m_sock->read(kShellReadChunkBytes);
        if (chunk.isEmpty())
            break;
        m_sockBuf.append(chunk);
        while (m_sock != nullptr) {
            const qsizetype nl = m_sockBuf.indexOf('\n');
            if (nl < 0)
                break;
            const QByteArray line = m_sockBuf.left(nl).trimmed();
            m_sockBuf.remove(0, nl + 1);
            if (line.isEmpty())
                continue;
            QJsonParseError err;
            const QJsonDocument doc = QJsonDocument::fromJson(line, &err);
            if (err.error != QJsonParseError::NoError || !doc.isObject()) {
                PortalStores::portalLog(QStringLiteral("bad JSON from shell: %1").arg(err.errorString()));
                continue;
            }
            handleShellMessage(doc.object());
        }
        if (m_sock != nullptr && m_sockBuf.size() > kMaxShellBufBytes) {
            PortalStores::portalLog(QStringLiteral("shell socket buffer exceeded 1 MiB without newline; dropping"));
            dropShell();
            return;
        }
    }
}

void PortalBackend::onShellDisconnected()
{
    dropShell();
}

void PortalBackend::handleShellMessage(const QJsonObject &msg)
{
    const QString kind = msg.value(QStringLiteral("type")).toString();
    if (kind == QLatin1String("hello")) {
        syncToShell();
        for (const QString &reqId : m_pendingPrompts.keys()) {
            auto it = m_pendingPrompts.find(reqId);
            if (it != m_pendingPrompts.end() && !it->sent)
                dispatchPrompt(reqId, *it);
        }
    } else if (kind == QLatin1String("event")) {
        const quint64 ts = msg.contains(QStringLiteral("timestamp"))
            ? static_cast<quint64>(msg.value(QStringLiteral("timestamp")).toDouble())
            : monotonicMs();
        emitShortcutEvent(msg.value(QStringLiteral("appId")).toString(),
                          msg.value(QStringLiteral("shortcutId")).toString(),
                          msg.value(QStringLiteral("pressed")).toBool(true),
                          ts);
    } else if (kind == QLatin1String("prompt_result")) {
        const QJsonValue triggers = msg.value(QStringLiteral("triggers"));
        if (triggers.isObject()) {
            finishGsPrompt(msg.value(QStringLiteral("requestId")).toString(),
                           msg.value(QStringLiteral("accepted")).toBool(false),
                           triggers.toObject());
        }
    } else if (kind == QLatin1String("remote_result")) {
        finishRdPrompt(msg.value(QStringLiteral("requestId")).toString(),
                       msg.value(QStringLiteral("accepted")).toBool(false),
                       msg.value(QStringLiteral("remember")).toBool(true));
    } else if (kind == QLatin1String("appchooser_result")) {
        finishAcPrompt(msg.value(QStringLiteral("requestId")).toString(),
                       msg.value(QStringLiteral("accepted")).toBool(false),
                       msg.value(QStringLiteral("appId")).toString(),
                       msg.value(QStringLiteral("remember")).toBool(false));
    } else if (kind == QLatin1String("screenshot_result")) {
        finishScPrompt(msg.value(QStringLiteral("requestId")).toString(),
                       msg.value(QStringLiteral("accepted")).toBool(false),
                       msg.value(QStringLiteral("uri")).toString());
    } else if (kind == QLatin1String("pickcolor_result")) {
        finishPcPrompt(msg.value(QStringLiteral("requestId")).toString(),
                       msg.value(QStringLiteral("accepted")).toBool(false),
                       msg.value(QStringLiteral("r")).toDouble(0.0),
                       msg.value(QStringLiteral("g")).toDouble(0.0),
                       msg.value(QStringLiteral("b")).toDouble(0.0));
    }
}

void PortalBackend::registerSessionObj(const QString &sessionHandle, const QString &kind)
{
    if (m_sessionRegs.contains(sessionHandle))
        return;
    m_sessionRegs.insert(sessionHandle);
    if (m_transport) {
        m_transport->registerSessionObject(sessionHandle, [this, sessionHandle, kind]() {
            closeSession(sessionHandle, kind);
        });
    }
}

void PortalBackend::registerRequestObj(const QString &requestPath, const QString &reqId)
{
    if (requestPath.isEmpty() || m_requestRegs.contains(requestPath))
        return;
    m_requestRegs.insert(requestPath);
    if (m_transport) {
        m_transport->registerRequestObject(requestPath, [this, reqId]() {
            cancelPrompt(reqId, true);
        });
    }
}

void PortalBackend::unregisterRequestObj(const QString &requestPath)
{
    if (!requestPath.isEmpty() && m_requestRegs.remove(requestPath) && m_transport)
        m_transport->unregisterRequestObject(requestPath);
}

void PortalBackend::closeSession(const QString &sessionHandle, const QString &kind)
{
    if (m_sessionRegs.remove(sessionHandle) && m_transport)
        m_transport->unregisterSessionObject(sessionHandle);
    for (const QString &reqId : m_pendingPrompts.keys()) {
        const auto it = m_pendingPrompts.constFind(reqId);
        if (it != m_pendingPrompts.constEnd() && it->sessionHandle == sessionHandle)
            cancelPrompt(reqId, true);
    }
    if (kind == QLatin1String("gs") && m_gsSessions.remove(sessionHandle) > 0)
        syncToShell();
    else if (kind == QLatin1String("rd"))
        m_rdSessions.remove(sessionHandle);
}

void PortalBackend::beginPrompt(PendingPrompt pend)
{
    const QString reqId = QUuid::createUuid().toString(QUuid::Id128);
    registerRequestObj(pend.requestPath, reqId);
    auto it = m_pendingPrompts.insert(reqId, std::move(pend));
    dispatchPrompt(reqId, *it);
}

std::optional<PortalBackend::PendingPrompt> PortalBackend::takePendingPrompt(const QString &reqId)
{
    const auto pit = m_pendingPrompts.find(reqId);
    if (pit == m_pendingPrompts.end())
        return std::nullopt;
    PendingPrompt pend = std::move(*pit);
    m_pendingPrompts.erase(pit);
    unregisterRequestObj(pend.requestPath);
    return pend;
}

QJsonObject PortalBackend::buildPromptPayload(const QString &reqId, const PendingPrompt &pend) const
{
    if (pend.kind == QLatin1String("ac")) {
        return QJsonObject{
            {QStringLiteral("type"), QStringLiteral("appchooser_prompt")},
            {QStringLiteral("requestId"), reqId},
            {QStringLiteral("filename"), pend.filename},
            {QStringLiteral("contentType"), pend.contentType},
            {QStringLiteral("lastChoice"), pend.lastChoice},
            {QStringLiteral("choices"), pend.choices},
        };
    }
    if (pend.kind == QLatin1String("sc")) {
        return QJsonObject{
            {QStringLiteral("type"), QStringLiteral("screenshot_prompt")},
            {QStringLiteral("requestId"), reqId},
            {QStringLiteral("appId"), pend.appId},
            {QStringLiteral("interactive"), pend.interactive},
        };
    }
    if (pend.kind == QLatin1String("pc")) {
        return QJsonObject{
            {QStringLiteral("type"), QStringLiteral("pickcolor_prompt")},
            {QStringLiteral("requestId"), reqId},
            {QStringLiteral("appId"), pend.appId},
        };
    }

    const auto info = PortalStores::resolveAppInfo(pend.appId);
    QJsonObject msg{
        {QStringLiteral("requestId"), reqId},
        {QStringLiteral("appId"), pend.appId},
        {QStringLiteral("appName"), info.name},
        {QStringLiteral("icon"), info.icon},
    };
    if (pend.kind == QLatin1String("rd")) {
        msg.insert(QStringLiteral("type"), QStringLiteral("remote_prompt"));
        msg.insert(QStringLiteral("canRemember"), pend.persistMode > 0);
        return msg;
    }

    QJsonArray items;
    for (const auto &item : pend.shortcuts) {
        const auto parsed = PortalKeymaps::parseTrigger(item.trigger);
        items.append(QJsonObject{
            {QStringLiteral("id"), item.id},
            {QStringLiteral("description"), item.description},
            {QStringLiteral("trigger"), parsed.xdg},
            {QStringLiteral("display"), parsed.display},
            {QStringLiteral("preferred"), item.preferred},
        });
    }
    msg.insert(QStringLiteral("type"), QStringLiteral("prompt"));
    msg.insert(QStringLiteral("shortcuts"), items);
    return msg;
}

void PortalBackend::dispatchPrompt(const QString &reqId, PendingPrompt &pend)
{
    const bool queueIfOffline =
        (pend.kind != QLatin1String("ac") && pend.kind != QLatin1String("sc") && pend.kind != QLatin1String("pc"));
    const bool sent = sendShell(buildPromptPayload(reqId, pend), queueIfOffline);
    pend.sent = sent;
    if (!sent)
        scheduleUnsentTimeout(reqId);
}

void PortalBackend::scheduleUnsentTimeout(const QString &reqId)
{
    QTimer::singleShot(5000, this, [this, reqId]() {
        timeoutUnsentPrompt(reqId);
    });
}

void PortalBackend::timeoutUnsentPrompt(const QString &reqId)
{
    const auto it = m_pendingPrompts.constFind(reqId);
    if (it != m_pendingPrompts.constEnd() && !it->sent) {
        PortalStores::portalLog(QStringLiteral("shell UI unavailable for prompt %1; cancelling").arg(reqId));
        cancelPrompt(reqId, false);
    }
}

void PortalBackend::cancelPrompt(const QString &reqId, bool notifyShell)
{
    QList<QJsonObject> kept;
    kept.reserve(m_queuedMessages.size());
    for (const QJsonObject &m : std::as_const(m_queuedMessages)) {
        if (m.value(QStringLiteral("requestId")).toString() != reqId)
            kept.append(m);
    }
    m_queuedMessages = std::move(kept);

    auto pend = takePendingPrompt(reqId);
    if (!pend)
        return;
    if (notifyShell) {
        sendShell(QJsonObject{
            {QStringLiteral("type"), QStringLiteral("close_prompt")},
            {QStringLiteral("requestId"), reqId},
        });
    }
    replyPortal(pend->invocation, 1);
}

QJsonArray PortalBackend::activeBindingsList() const
{
    QMap<QString, QJsonObject> seen;
    for (auto it = m_gsSessions.constBegin(); it != m_gsSessions.constEnd(); ++it) {
        const QString &appId = it->appId;
        for (auto sit = it->shortcuts.constBegin(); sit != it->shortcuts.constEnd(); ++sit) {
            const auto parsed = PortalKeymaps::parseTrigger(sit->trigger);
            if (parsed.hypr.isEmpty())
                continue;
            const QString gkey = PortalKeymaps::safeGlobalKey(appId, sit.key());
            seen.insert(gkey, QJsonObject{
                {QStringLiteral("key"), gkey},
                {QStringLiteral("appId"), appId},
                {QStringLiteral("shortcutId"), sit.key()},
                {QStringLiteral("description"), sit->description.isEmpty() ? sit.key() : sit->description},
                {QStringLiteral("trigger"), parsed.xdg},
                {QStringLiteral("hyprChord"), parsed.hypr},
                {QStringLiteral("display"), parsed.display},
            });
        }
    }
    QJsonArray out;
    for (auto it = seen.constBegin(); it != seen.constEnd(); ++it)
        out.append(it.value());
    return out;
}

void PortalBackend::syncHyprland(const QJsonArray &bindings)
{
    QMap<QString, QString> desired;
    QSet<QString> desiredChords;
    for (const QJsonValue &v : bindings) {
        const QJsonObject b = v.toObject();
        const QString k = b.value(QStringLiteral("key")).toString();
        const QString chord = b.value(QStringLiteral("hyprChord")).toString();
        desired.insert(k, chord);
        desiredChords.insert(chord);
    }

    for (const QString &gkey : m_boundChords.keys()) {
        const QString oldChord = m_boundChords.value(gkey);
        if (desired.value(gkey) != oldChord) {
            if (!desiredChords.contains(oldChord)) {
                PortalStores::hyprRequest(
                    QStringLiteral("eval hl.unbind(%1)").arg(PortalKeymaps::luaQuote(oldChord)));
            }
            m_boundChords.remove(gkey);
        }
    }

    for (auto it = desired.constBegin(); it != desired.constEnd(); ++it) {
        const QString &gkey = it.key();
        const QString &newChord = it.value();
        if (m_boundChords.value(gkey) != newChord) {
            const QString target = QString::fromLatin1(PortalDbus::kGlobalAppId) + QLatin1Char(':') + gkey;
            const QString res = PortalStores::hyprRequest(
                QStringLiteral("eval hl.bind(%1, hl.dsp.global(%2))")
                    .arg(PortalKeymaps::luaQuote(newChord), PortalKeymaps::luaQuote(target)));
            if (res != QLatin1String("ok")) {
                PortalStores::portalLog(
                    QStringLiteral("hl.bind(%1 -> %2) returned: %3").arg(newChord, target, res));
            }
            m_boundChords.insert(gkey, newChord);
        }
    }
}

void PortalBackend::syncToShell()
{
    const QJsonArray bindings = activeBindingsList();
    syncHyprland(bindings);
    sendShell(QJsonObject{
        {QStringLiteral("type"), QStringLiteral("sync")},
        {QStringLiteral("bindings"), bindings},
    });
}

PortalShortcutList PortalBackend::formatDbusShortcuts(const QMap<QString, PortalStores::ShortcutEntry> &map)
{
    PortalShortcutList list;
    for (auto it = map.constBegin(); it != map.constEnd(); ++it) {
        PortalShortcut sc;
        sc.id = it.key();
        sc.props.insert(QStringLiteral("description"),
                        it->description.isEmpty() ? it.key() : it->description);
        sc.props.insert(QStringLiteral("trigger_description"),
                        PortalKeymaps::parseTrigger(it->trigger).display);
        list.append(sc);
    }
    return list;
}

void PortalBackend::handleGlobalShortcutsCall(const QString &method,
                                              const QVariantList &args,
                                              const PortalInvocationPtr &inv)
{
    if (method == QLatin1String("CreateSession")) {
        if (requireArgs(args, 4, method, inv))
            gsCreateSession(extractObjectPath(args.at(1)), args.at(2).toString(), inv);
    } else if (method == QLatin1String("ListShortcuts")) {
        if (requireArgs(args, 2, method, inv))
            gsListShortcuts(extractObjectPath(args.at(1)), inv);
    } else if (method == QLatin1String("BindShortcuts")) {
        if (requireArgs(args, 5, method, inv)) {
            gsBindShortcuts(extractObjectPath(args.at(0)),
                            extractObjectPath(args.at(1)),
                            extractShortcutList(args.at(2)),
                            inv);
        }
    } else if (method == QLatin1String("ConfigureShortcuts")) {
        if (requireArgs(args, 3, method, inv))
            gsConfigureShortcuts(extractObjectPath(args.at(0)), inv);
    } else {
        replyUnknownMethod(inv, method);
    }
}

void PortalBackend::gsCreateSession(const QString &sessionHandle,
                                    const QString &appId,
                                    const PortalInvocationPtr &inv)
{
    const QString appKey = appId.isEmpty() ? QStringLiteral("default") : appId;
    GsSession sess;
    sess.appId = appKey;
    const auto saved = m_store.getApp(appKey);
    for (auto it = saved.constBegin(); it != saved.constEnd(); ++it) {
        sess.shortcuts.insert(it.key(), {
            it->description.isEmpty() ? it.key() : it->description,
            it->trigger,
        });
    }
    m_gsSessions.insert(sessionHandle, std::move(sess));
    registerSessionObj(sessionHandle, QStringLiteral("gs"));
    syncToShell();
    replyPortal(inv, 0);
}

void PortalBackend::gsListShortcuts(const QString &sessionHandle, const PortalInvocationPtr &inv)
{
    const auto it = m_gsSessions.constFind(sessionHandle);
    if (it == m_gsSessions.constEnd()) {
        replyPortal(inv, 2);
        return;
    }
    replyPortal(inv, 0, {{QStringLiteral("shortcuts"), QVariant::fromValue(formatDbusShortcuts(it->shortcuts))}});
}

void PortalBackend::gsBindShortcuts(const QString &handle,
                                    const QString &sessionHandle,
                                    const PortalShortcutList &shortcuts,
                                    const PortalInvocationPtr &inv)
{
    auto it = m_gsSessions.find(sessionHandle);
    if (it == m_gsSessions.end()) {
        replyPortal(inv, 2);
        return;
    }
    if (shortcuts.isEmpty()) {
        replyPortal(inv, 0, {{QStringLiteral("shortcuts"), QVariant::fromValue(formatDbusShortcuts(it->shortcuts))}});
        return;
    }

    const QString appId = it->appId;
    const auto saved = m_store.getApp(appId);
    QList<RequestedShortcut> requested;
    bool hasNew = false;

    for (const PortalShortcut &sc : shortcuts) {
        const QString desc = sc.props.value(QStringLiteral("description")).toString();
        const QString effectiveDesc = desc.isEmpty() ? sc.id : desc;
        const QString prefXdg = PortalKeymaps::parseTrigger(
            sc.props.value(QStringLiteral("preferred_trigger")).toString()).xdg;
        QString curXdg;
        if (saved.contains(sc.id)) {
            curXdg = PortalKeymaps::parseTrigger(saved.value(sc.id).trigger).xdg;
        } else {
            hasNew = true;
            curXdg = prefXdg;
        }
        requested.append({sc.id, effectiveDesc, curXdg, prefXdg});
    }

    if (!hasNew && !requested.isEmpty()) {
        QMap<QString, PortalStores::ShortcutEntry> newMap;
        for (const auto &item : requested)
            newMap.insert(item.id, {item.description, item.trigger});
        m_store.replaceApp(appId, newMap);
        m_store.save();
        it->shortcuts = std::move(newMap);
        syncToShell();
        replyPortal(inv, 0, {{QStringLiteral("shortcuts"), QVariant::fromValue(formatDbusShortcuts(it->shortcuts))}});
        return;
    }

    PendingPrompt pend;
    pend.kind = QStringLiteral("gs");
    pend.invocation = inv;
    pend.requestPath = handle;
    pend.sessionHandle = sessionHandle;
    pend.appId = appId;
    pend.shortcuts = std::move(requested);
    beginPrompt(std::move(pend));
}

void PortalBackend::gsConfigureShortcuts(const QString &sessionHandle, const PortalInvocationPtr &inv)
{
    inv->returnValue({});
    const auto it = m_gsSessions.constFind(sessionHandle);
    if (it == m_gsSessions.constEnd() || it->shortcuts.isEmpty())
        return;

    PendingPrompt pend;
    pend.kind = QStringLiteral("gs");
    pend.sessionHandle = sessionHandle;
    pend.appId = it->appId;
    pend.configureOnly = true;
    for (auto sit = it->shortcuts.constBegin(); sit != it->shortcuts.constEnd(); ++sit) {
        pend.shortcuts.append({
            sit.key(),
            sit->description.isEmpty() ? sit.key() : sit->description,
            sit->trigger,
            QString(),
        });
    }
    beginPrompt(std::move(pend));
}

void PortalBackend::finishGsPrompt(const QString &reqId, bool accepted, const QJsonObject &triggers)
{
    auto pend = takePendingPrompt(reqId);
    if (!pend)
        return;

    auto sit = m_gsSessions.find(pend->sessionHandle);
    if (!accepted || sit == m_gsSessions.end()) {
        replyPortal(pend->invocation, 1);
        return;
    }

    QMap<QString, PortalStores::ShortcutEntry> newMap = pend->configureOnly
        ? sit->shortcuts
        : QMap<QString, PortalStores::ShortcutEntry>();
    for (const auto &item : std::as_const(pend->shortcuts)) {
        const QString rawTrig = triggers.contains(item.id)
            ? triggers.value(item.id).toString()
            : item.trigger;
        newMap.insert(item.id, {item.description, PortalKeymaps::parseTrigger(rawTrig).xdg});
    }

    if (pend->configureOnly) {
        for (auto it = newMap.constBegin(); it != newMap.constEnd(); ++it)
            m_store.setAppShortcut(pend->appId, it.key(), it->description, it->trigger);
    } else {
        m_store.replaceApp(pend->appId, newMap);
    }
    m_store.save();
    sit->shortcuts = std::move(newMap);
    syncToShell();

    const PortalShortcutList scList = formatDbusShortcuts(sit->shortcuts);
    if (pend->invocation) {
        replyPortal(pend->invocation, 0, {{QStringLiteral("shortcuts"), QVariant::fromValue(scList)}});
    } else if (m_transport) {
        m_transport->emitSignal(QString::fromLatin1(PortalDbus::kObjectPath),
                                QString::fromLatin1(PortalDbus::kGsIface),
                                QStringLiteral("ShortcutsChanged"),
                                {QVariant::fromValue(QDBusObjectPath(pend->sessionHandle)),
                                 QVariant::fromValue(scList)});
    }
}

void PortalBackend::emitShortcutEvent(const QString &appId,
                                      const QString &shortcutId,
                                      bool pressed,
                                      quint64 timestamp)
{
    if (!m_transport)
        return;
    const QString sig = pressed ? QStringLiteral("Activated") : QStringLiteral("Deactivated");
    for (const QString &handle : m_gsSessions.keys()) {
        const auto it = m_gsSessions.constFind(handle);
        if (it != m_gsSessions.constEnd() && it->appId == appId && it->shortcuts.contains(shortcutId)) {
            m_transport->emitSignal(QString::fromLatin1(PortalDbus::kObjectPath),
                                    QString::fromLatin1(PortalDbus::kGsIface),
                                    sig,
                                    {QVariant::fromValue(QDBusObjectPath(handle)),
                                     shortcutId,
                                     QVariant::fromValue<quint64>(timestamp),
                                     QVariantMap()});
        }
    }
}

void PortalBackend::handleRemoteDesktopCall(const QString &method,
                                            const QVariantList &args,
                                            const PortalInvocationPtr &inv)
{
    if (method == QLatin1String("CreateSession")) {
        if (!requireArgs(args, 4, method, inv))
            return;
        const QString sessionHandle = extractObjectPath(args.at(1));
        const QString appId = args.at(2).toString();
        RdSession sess;
        sess.appId = appId.isEmpty() ? QStringLiteral("default") : appId;
        m_rdSessions.insert(sessionHandle, std::move(sess));
        registerSessionObj(sessionHandle, QStringLiteral("rd"));
        replyPortal(inv, 0);
    } else if (method == QLatin1String("SelectDevices")) {
        if (!requireArgs(args, 4, method, inv))
            return;
        auto it = m_rdSessions.find(extractObjectPath(args.at(1)));
        if (it == m_rdSessions.end()) {
            replyPortal(inv, 2);
            return;
        }
        const QVariantMap options = extractVariantMap(args.at(3));
        it->requestedTypes = kKeyboardDevice;
        it->persistMode = options.value(QStringLiteral("persist_mode"), 0U).toUInt();
        it->restoreToken = options.value(QStringLiteral("restore_token")).toString();
        replyPortal(inv, 0);
    } else if (method == QLatin1String("Start")) {
        if (!requireArgs(args, 5, method, inv))
            return;
        const QString handle = extractObjectPath(args.at(0));
        const QString sessionHandle = extractObjectPath(args.at(1));
        const QString appId = args.at(2).toString();
        auto it = m_rdSessions.find(sessionHandle);
        if (it == m_rdSessions.end()) {
            replyPortal(inv, 2);
            return;
        }
        const QString effectiveApp = appId.isEmpty() ? it->appId : appId;
        it->appId = effectiveApp;
        if (m_rdGrants.lookup(it->restoreToken, effectiveApp) != 0) {
            it->started = true;
            replyPortal(inv, 0, {
                {QStringLiteral("devices"), QVariant::fromValue<quint32>(kKeyboardDevice)},
                {QStringLiteral("restore_token"), it->restoreToken},
            });
            return;
        }

        PendingPrompt pend;
        pend.kind = QStringLiteral("rd");
        pend.invocation = inv;
        pend.requestPath = handle;
        pend.sessionHandle = sessionHandle;
        pend.appId = effectiveApp;
        pend.devices = it->requestedTypes;
        pend.persistMode = it->persistMode;
        beginPrompt(std::move(pend));
    } else if (method == QLatin1String("NotifyKeyboardKeysym")) {
        if (!requireArgs(args, 4, method, inv))
            return;
        inv->returnValue({});
        if (!isLockActive()) {
            rdKeyboardKeysym(extractObjectPath(args.at(0)),
                             args.at(2).toInt(),
                             static_cast<int>(args.at(3).toUInt()));
        }
    } else if (method == QLatin1String("NotifyKeyboardKeycode")) {
        if (!requireArgs(args, 4, method, inv))
            return;
        inv->returnValue({});
        if (!isLockActive()) {
            rdKeyboardKeycode(extractObjectPath(args.at(0)),
                              args.at(2).toInt(),
                              static_cast<int>(args.at(3).toUInt()));
        }
    } else if (PortalDbus::isRdNoopMethod(method)) {
        inv->returnValue({});
        if (isLockActive())
            return;
    } else {
        replyUnknownMethod(inv, method);
    }
}

void PortalBackend::finishRdPrompt(const QString &reqId, bool accepted, bool remember)
{
    auto pend = takePendingPrompt(reqId);
    if (!pend)
        return;

    auto sit = m_rdSessions.find(pend->sessionHandle);
    if (!accepted || sit == m_rdSessions.end()) {
        replyPortal(pend->invocation, 1);
        return;
    }

    sit->started = true;
    QVariantMap res{{QStringLiteral("devices"), QVariant::fromValue<quint32>(kKeyboardDevice)}};
    if (remember && pend->persistMode > 0) {
        res.insert(QStringLiteral("restore_token"),
                   m_rdGrants.create(pend->appId, static_cast<int>(kKeyboardDevice)));
    }
    replyPortal(pend->invocation, 0, res);
}

void PortalBackend::doWtypeInject(const QSet<QString> &heldMods,
                                  const QString &xkbKey,
                                  const QString &text,
                                  bool hasText)
{
    if (m_wtypeHook) {
        m_wtypeHook(heldMods, xkbKey, text, hasText);
        return;
    }
    m_wtype.inject(heldMods, xkbKey, text, hasText);
}

bool PortalBackend::isLockActive() const
{
    return m_lockActiveHook && m_lockActiveHook();
}

PortalBackend::RdSession *PortalBackend::findStartedRdSession(const QString &sessionHandle)
{
    auto it = m_rdSessions.find(sessionHandle);
    return (it != m_rdSessions.end() && it->started) ? &(*it) : nullptr;
}

void PortalBackend::rdKeyboardKeysym(const QString &sessionHandle, int keysym, int state)
{
    if (isLockActive())
        return;
    RdSession *sess = findStartedRdSession(sessionHandle);
    if (!sess)
        return;
    QSet<QString> &held = sess->heldMods;
    if (updateHeldMod(held, PortalKeymaps::keysymMod(keysym), state) || state == 0)
        return;

    const QString named = PortalKeymaps::keysymName(keysym);
    if (!named.isEmpty()) {
        doWtypeInject(held, named, QString(), false);
        return;
    }
    if (keysym > 0x20 && keysym <= 0x7E) {
        const QChar ch(keysym);
        if (!held.isEmpty()) {
            QString xkb = PortalKeymaps::asciiPunctKeysym(keysym);
            if (xkb.isEmpty())
                xkb = ch.isLetter() ? QString(ch.toLower()) : QString(ch);
            doWtypeInject(held, xkb, QString(), false);
        } else {
            doWtypeInject({}, QString(), QString(ch), true);
        }
        return;
    }
    if ((keysym & 0x01000000) != 0) {
        const char32_t cp = static_cast<char32_t>(keysym & 0x00FFFFFF);
        if (cp > 0 && cp <= 0x10FFFF)
            doWtypeInject({}, QString(), QString::fromUcs4(&cp, 1), true);
    }
}

void PortalBackend::rdKeyboardKeycode(const QString &sessionHandle, int keycode, int state)
{
    if (isLockActive())
        return;
    RdSession *sess = findStartedRdSession(sessionHandle);
    if (!sess)
        return;
    QSet<QString> &held = sess->heldMods;
    if (updateHeldMod(held, PortalKeymaps::evdevMod(keycode), state) || state == 0)
        return;
    const QString key = PortalKeymaps::evdevKey(keycode);
    if (!key.isEmpty())
        doWtypeInject(held, key, QString(), false);
}

void PortalBackend::handleWallpaperCall(const QString &method,
                                        const QVariantList &args,
                                        const PortalInvocationPtr &inv)
{
    if (method != QLatin1String("SetWallpaperURI")) {
        replyUnknownMethod(inv, method);
        return;
    }
    if (!requireArgs(args, 5, method, inv))
        return;

    const QUrl parsed(args.at(3).toString());
    const QString imgPath = (parsed.scheme() == QLatin1String("file")) ? parsed.toLocalFile() : QString();
    if (imgPath.isEmpty() || !QFileInfo(imgPath).isFile()
        || QStandardPaths::findExecutable(QStringLiteral("awww")).isEmpty()) {
        inv->returnValue({QVariant::fromValue<quint32>(2)});
        return;
    }

    // Persist FIRST via lerp-settingsd QDBusServer peer bus (authenticated with 0600 token),
    // and only apply visibly via `awww img` once persistence succeeds so a failed portal
    // response never leaves the desktop visually mutated.
    QString adminBus = qEnvironmentVariable("LERP_SETTINGS_ADMIN_BUS").trimmed();
    if (adminBus.isEmpty()) {
        const QString rt = qEnvironmentVariable("XDG_RUNTIME_DIR").trimmed();
        if (!rt.isEmpty())
            adminBus = rt + QStringLiteral("/lerp-admin/bus");
    }
    bool persisted = false;
    if (!adminBus.isEmpty()) {
        QFile tokFile(adminBus + QStringLiteral(".token"));
        const QString token = tokFile.open(QIODevice::ReadOnly)
                                  ? QString::fromUtf8(tokFile.read(256)).trimmed()
                                  : QString();
        if (!token.isEmpty()) {
            const QString connName = QStringLiteral("lerp-portal-wallpaper-peer");
            QDBusConnection peer = QDBusConnection::connectToPeer(
                QStringLiteral("unix:path=") + adminBus, connName);
            if (peer.isConnected()) {
                QDBusMessage authMsg = QDBusMessage::createMethodCall(
                    QString(), QStringLiteral("/org/lerp/Settings/Admin"),
                    QStringLiteral("org.lerp.Settings.Admin"), QStringLiteral("Authenticate"));
                authMsg << token;
                const QDBusMessage authReply = peer.call(authMsg, QDBus::Block, 1500);
                bool authed = false;
                if (authReply.type() == QDBusMessage::ReplyMessage && !authReply.arguments().isEmpty()) {
                    const QJsonDocument adoc =
                        QJsonDocument::fromJson(authReply.arguments().at(0).toString().toUtf8());
                    authed = adoc.isObject() && adoc.object().value(QStringLiteral("ok")).toBool(false);
                }
                if (authed) {
                    QDBusMessage msg = QDBusMessage::createMethodCall(
                        QString(), QStringLiteral("/org/lerp/Settings/Admin"),
                        QStringLiteral("org.lerp.Settings.Admin"), QStringLiteral("Patch"));
                    const QString vals = QString::fromUtf8(
                        QJsonDocument(QJsonObject{{QStringLiteral("wallpaperPath"), imgPath}})
                            .toJson(QJsonDocument::Compact));
                    msg << QStringLiteral("bar") << vals;
                    const QDBusMessage reply = peer.call(msg, QDBus::Block, 2000);
                    if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()) {
                        const QJsonDocument rdoc =
                            QJsonDocument::fromJson(reply.arguments().at(0).toString().toUtf8());
                        persisted = rdoc.isObject()
                            && rdoc.object().value(QStringLiteral("ok")).toBool(false);
                    }
                }
            }
            QDBusConnection::disconnectFromPeer(connName);
        }
    }
    if (!persisted) {
        inv->returnValue({QVariant::fromValue<quint32>(2U)});
        return;
    }

    PortalStores::runAsync(
        {QStringLiteral("awww"), QStringLiteral("img"),
         QStringLiteral("--transition-type"), QStringLiteral("fade"),
         QStringLiteral("--transition-duration"), QStringLiteral("0.5"),
         QStringLiteral("--"), imgPath},
        5000,
        [inv](int rc) {
            inv->returnValue({QVariant::fromValue<quint32>(rc == 0 ? 0U : 2U)});
        });
}

// ---------------- org.freedesktop.impl.portal.Settings v2 (Thin RO Adapter) ----------------

namespace {

PortalColor parsePortalAccentColor(const QString &hexRaw)
{
    QString s = hexRaw.trimmed();
    if (s.startsWith(QLatin1Char('#')))
        s.remove(0, 1);
    if (s.size() == 6) {
        bool okR = false, okG = false, okB = false;
        const int r = s.mid(0, 2).toInt(&okR, 16);
        const int g = s.mid(2, 2).toInt(&okG, 16);
        const int b = s.mid(4, 2).toInt(&okB, 16);
        if (okR && okG && okB)
            return PortalColor{r / 255.0, g / 255.0, b / 255.0};
    }
    // Canonical Lerp Scarlet (#FF402C) default when accent is empty/unset.
    return PortalColor{1.0, 64.0 / 255.0, 44.0 / 255.0};
}

bool namespaceMatchesPattern(const QString &ns, const QString &pattern)
{
    if (pattern.isEmpty() || pattern == QLatin1String("*"))
        return true;
    if (pattern.endsWith(QLatin1String(".*"))) {
        const QString prefix = pattern.left(pattern.size() - 1);
        return ns.startsWith(prefix);
    }
    return ns == pattern;
}

} // namespace

void PortalBackend::initSettingsPortalAdapter()
{
    loadSettingsAppearanceFromDisk();

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return;

    const QString svc = QStringLiteral("org.lerp.Settings");
    bus.connect(svc, QStringLiteral("/org/lerp/Settings"), svc,
                QStringLiteral("AppearanceChanged"),
                this, SLOT(onLerpSettingsAppearanceChanged(QVariantMap)));

    auto *watcher = new QDBusServiceWatcher(
        svc, bus, QDBusServiceWatcher::WatchForOwnerChange, this);
    connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
            [this](const QString &, const QString &oldOwner, const QString &newOwner) {
                if (!newOwner.isEmpty() && newOwner != oldOwner)
                    hydrateSettingsAppearanceAsync();
            });

    hydrateSettingsAppearanceAsync();
}

void PortalBackend::loadSettingsAppearanceFromDisk()
{
    const QString cacheEnv = qEnvironmentVariable("XDG_CACHE_HOME").trimmed();
    const QString themeCache = (cacheEnv.isEmpty() ? (QDir::homePath() + QStringLiteral("/.cache")) : cacheEnv)
        + QStringLiteral("/lerp/theme.json");
    QFile cf(themeCache);
    if (cf.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(cf.read(256 * 1024));
        if (doc.isObject()) {
            const QJsonObject obj = doc.object();
            m_portalDark = obj.value(QStringLiteral("dark")).toBool(true);
            m_portalAccent = obj.value(QStringLiteral("accent")).toString();
            m_portalHighContrast = obj.value(QStringLiteral("highContrast")).toBool(false);
            m_portalReduceMotion = obj.value(QStringLiteral("reduceMotion")).toBool(false);
            m_portalVariant = obj.value(QStringLiteral("variant")).toString(QStringLiteral("mac"));
            return;
        }
    }

    QFile f(PortalStores::configDir() + QStringLiteral("/lerp/config.json"));
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(f.read(256 * 1024));
        if (doc.isObject()) {
            const QJsonObject app = doc.object().value(QStringLiteral("appearance")).toObject();
            m_portalDark = app.value(QStringLiteral("darkMode")).toBool(true);
            m_portalAccent = app.value(QStringLiteral("accent")).toString();
            m_portalHighContrast = app.value(QStringLiteral("highContrast")).toBool(false);
            m_portalReduceMotion = app.value(QStringLiteral("reduceMotion")).toBool(false);
            m_portalVariant = app.value(QStringLiteral("variant")).toString(QStringLiteral("mac"));
        }
    }
}

void PortalBackend::hydrateSettingsAppearanceAsync()
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return;

    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.lerp.Settings"),
        QStringLiteral("/org/lerp/Settings"),
        QStringLiteral("org.lerp.Settings"),
        QStringLiteral("GetTheme"));
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(msg, 1500), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this](QDBusPendingCallWatcher *w) {
                w->deleteLater();
                const QDBusMessage reply = w->reply();
                if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
                    return;
                const QJsonDocument doc = QJsonDocument::fromJson(reply.arguments().at(0).toString().toUtf8());
                if (!doc.isObject())
                    return;
                applySettingsAppearance(doc.object().toVariantMap(), true);
            });
}

void PortalBackend::onLerpSettingsAppearanceChanged(const QVariantMap &delta)
{
    applySettingsAppearance(delta, true);
}

void PortalBackend::applySettingsAppearance(const QVariantMap &delta, bool emitSignals)
{
    auto emitChange = [this, emitSignals](const QString &ns, const QString &key) {
        if (!emitSignals || !m_transport)
            return;
        m_transport->emitSignal(
            QString::fromLatin1(PortalDbus::kObjectPath),
            QString::fromLatin1(PortalDbus::kSettingsIface),
            QStringLiteral("SettingChanged"),
            {ns, key, QVariant::fromValue(QDBusVariant(portalSettingValue(ns, key)))});
    };

    const QString appNs = QStringLiteral("org.freedesktop.appearance");
    if (delta.contains(QStringLiteral("dark"))) {
        const bool nextDark = delta.value(QStringLiteral("dark"), true).toBool();
        if (nextDark != m_portalDark) {
            m_portalDark = nextDark;
            emitChange(appNs, QStringLiteral("color-scheme"));
        }
    }
    if (delta.contains(QStringLiteral("accent"))) {
        const QString nextAccent = delta.value(QStringLiteral("accent")).toString();
        if (nextAccent != m_portalAccent) {
            m_portalAccent = nextAccent;
            emitChange(appNs, QStringLiteral("accent-color"));
        }
    }
    if (delta.contains(QStringLiteral("highContrast"))) {
        const bool nextHc = delta.value(QStringLiteral("highContrast"), false).toBool();
        if (nextHc != m_portalHighContrast) {
            m_portalHighContrast = nextHc;
            emitChange(appNs, QStringLiteral("contrast"));
        }
    }
    if (delta.contains(QStringLiteral("reduceMotion"))) {
        const bool nextRm = delta.value(QStringLiteral("reduceMotion"), false).toBool();
        if (nextRm != m_portalReduceMotion) {
            m_portalReduceMotion = nextRm;
            emitChange(appNs, QStringLiteral("reduced-motion"));
        }
    }
    if (delta.contains(QStringLiteral("variant"))) {
        const QString nextVar = delta.value(QStringLiteral("variant")).toString();
        if (!nextVar.isEmpty() && nextVar != m_portalVariant) {
            m_portalVariant = nextVar;
            emitChange(QStringLiteral("org.freedesktop.window-management"),
                       QStringLiteral("button-layout"));
        }
    }
}

QVariant PortalBackend::portalSettingValue(const QString &ns, const QString &key) const
{
    if (ns == QLatin1String("org.freedesktop.appearance")) {
        if (key == QLatin1String("color-scheme"))
            return QVariant::fromValue<quint32>(m_portalDark ? 1U : 2U);
        if (key == QLatin1String("accent-color"))
            return QVariant::fromValue(parsePortalAccentColor(m_portalAccent));
        if (key == QLatin1String("contrast"))
            return QVariant::fromValue<quint32>(m_portalHighContrast ? 1U : 0U);
        if (key == QLatin1String("reduced-motion"))
            return QVariant::fromValue<quint32>(m_portalReduceMotion ? 1U : 0U);
    } else if (ns == QLatin1String("org.freedesktop.window-management")) {
        if (key == QLatin1String("button-layout")) {
            return m_portalVariant == QLatin1String("mac")
                ? QStringLiteral("close,minimize,maximize:")
                : QStringLiteral(":minimize,maximize,close");
        }
    }
    return {};
}

PortalSettingsMap PortalBackend::buildPortalSettingsAll(const QStringList &patterns) const
{
    const QStringList effective = patterns.isEmpty() ? QStringList{QString()} : patterns;
    PortalSettingsMap out;

    auto matchesAny = [&effective](const QString &ns) {
        for (const QString &p : effective) {
            if (namespaceMatchesPattern(ns, p))
                return true;
        }
        return false;
    };

    const QString appNs = QStringLiteral("org.freedesktop.appearance");
    if (matchesAny(appNs)) {
        QVariantMap m;
        m.insert(QStringLiteral("color-scheme"), portalSettingValue(appNs, QStringLiteral("color-scheme")));
        m.insert(QStringLiteral("accent-color"), portalSettingValue(appNs, QStringLiteral("accent-color")));
        m.insert(QStringLiteral("contrast"), portalSettingValue(appNs, QStringLiteral("contrast")));
        m.insert(QStringLiteral("reduced-motion"), portalSettingValue(appNs, QStringLiteral("reduced-motion")));
        out.insert(appNs, m);
    }

    const QString wmNs = QStringLiteral("org.freedesktop.window-management");
    if (matchesAny(wmNs)) {
        QVariantMap m;
        m.insert(QStringLiteral("button-layout"), portalSettingValue(wmNs, QStringLiteral("button-layout")));
        out.insert(wmNs, m);
    }

    return out;
}

void PortalBackend::handleSettingsCall(const QString &method,
                                       const QVariantList &args,
                                       const PortalInvocationPtr &inv)
{
    if (method == QLatin1String("ReadAll")) {
        const QStringList patterns = args.isEmpty() ? QStringList{} : extractStringList(args.at(0));
        inv->returnValue({QVariant::fromValue(buildPortalSettingsAll(patterns))});
        return;
    }
    if (method == QLatin1String("ReadOne") || method == QLatin1String("Read")) {
        if (!requireArgs(args, 2, method, inv))
            return;
        const QString ns = args.at(0).toString();
        const QString key = args.at(1).toString();
        const QVariant val = portalSettingValue(ns, key);
        if (!val.isValid()) {
            inv->returnError(QStringLiteral("org.freedesktop.portal.Error.NotFound"),
                             QStringLiteral("Requested setting not found"));
            return;
        }
        // ReadOne returns v; legacy Read returns v wrapping v (handled by xdg-desktop-portal).
        inv->returnValue({QVariant::fromValue(QDBusVariant(val))});
        return;
    }
    replyUnknownMethod(inv, method);
}

void PortalBackend::handleBackgroundCall(const QString &method,
                                         const QVariantList &args,
                                         const PortalInvocationPtr &inv)
{
    if (method == QLatin1String("GetAppState")) {
        inv->returnValue({QVariantMap()});
    } else if (method == QLatin1String("NotifyBackground")) {
        replyPortal(inv, 0, {{QStringLiteral("result"), QVariant::fromValue<quint32>(1)}});
    } else if (method == QLatin1String("EnableAutostart")) {
        if (!requireArgs(args, 4, method, inv))
            return;
        const bool ok = PortalBackground::enableAutostart(
            args.at(0).toString(), args.at(1).toBool(), extractStringList(args.at(2)));
        inv->returnValue({ok});
    } else {
        replyUnknownMethod(inv, method);
    }
}

void PortalBackend::handleAppChooserCall(const QString &method,
                                         const QVariantList &args,
                                         const PortalInvocationPtr &inv)
{
    if (method == QLatin1String("UpdateChoices")) {
        inv->returnValue({});
        return;
    }
    if (method != QLatin1String("ChooseApplication")) {
        replyUnknownMethod(inv, method);
        return;
    }
    if (!requireArgs(args, 5, method, inv))
        return;

    const QVariantMap options = extractVariantMap(args.at(4));
    QJsonArray resolved;
    for (const QString &rawId : extractStringList(args.at(3))) {
        const QString cid = rawId.trimmed();
        if (cid.isEmpty())
            continue;
        const auto info = PortalStores::resolveAppInfo(cid);
        resolved.append(QJsonObject{
            {QStringLiteral("id"), cid},
            {QStringLiteral("name"), info.name.isEmpty() ? cid : info.name},
            {QStringLiteral("icon"), info.icon.isEmpty() ? cid : info.icon},
        });
    }

    PendingPrompt pend;
    pend.kind = QStringLiteral("ac");
    pend.requestPath = extractObjectPath(args.at(0));
    pend.invocation = inv;
    pend.appId = args.at(1).toString();
    pend.filename = options.value(QStringLiteral("filename")).toString();
    pend.contentType = options.value(QStringLiteral("content_type")).toString();
    pend.lastChoice = options.value(QStringLiteral("last_choice")).toString();
    pend.choices = std::move(resolved);
    beginPrompt(std::move(pend));
}

void PortalBackend::finishAcPrompt(const QString &reqId,
                                   bool accepted,
                                   const QString &appId,
                                   bool remember)
{
    auto pend = takePendingPrompt(reqId);
    if (!pend)
        return;

    const QString chosen = appId.trimmed();
    if (!accepted || chosen.isEmpty()) {
        replyPortal(pend->invocation, 1);
        return;
    }

    const QString ctype = pend->contentType.trimmed();
    if (remember && !ctype.isEmpty()
        && !QStandardPaths::findExecutable(QStringLiteral("xdg-mime")).isEmpty()) {
        const QString desktop = chosen.endsWith(QLatin1String(".desktop"))
            ? chosen
            : (chosen + QStringLiteral(".desktop"));
        PortalStores::runAsync({QStringLiteral("xdg-mime"), QStringLiteral("default"), desktop, ctype}, 3000);
    }
    replyPortal(pend->invocation, 0, {{QStringLiteral("choice"), chosen}});
}

void PortalBackend::handleScreenshotCall(const QString &method,
                                         const QVariantList &args,
                                         const PortalInvocationPtr &inv)
{
    if (method != QLatin1String("Screenshot") && method != QLatin1String("PickColor")) {
        replyUnknownMethod(inv, method);
        return;
    }
    if (!requireArgs(args, 4, method, inv))
        return;

    const QVariantMap options = extractVariantMap(args.at(3));
    PendingPrompt pend;
    pend.kind = (method == QLatin1String("PickColor"))
        ? QStringLiteral("pc")
        : QStringLiteral("sc");
    pend.requestPath = extractObjectPath(args.at(0));
    pend.invocation = inv;
    pend.appId = args.at(1).toString();
    pend.interactive = options.value(QStringLiteral("interactive")).toBool();
    beginPrompt(std::move(pend));
}

void PortalBackend::finishScPrompt(const QString &reqId, bool accepted, const QString &uri)
{
    auto pend = takePendingPrompt(reqId);
    if (!pend)
        return;

    const QString cleaned = uri.trimmed();
    if (!accepted || cleaned.isEmpty()) {
        replyPortal(pend->invocation, 1);
        return;
    }
    replyPortal(pend->invocation, 0, {{QStringLiteral("uri"), cleaned}});
}

void PortalBackend::finishPcPrompt(const QString &reqId, bool accepted, double r, double g, double b)
{
    auto pend = takePendingPrompt(reqId);
    if (!pend)
        return;

    if (!accepted) {
        replyPortal(pend->invocation, 1);
        return;
    }
    const PortalColor color{
        std::clamp(r, 0.0, 1.0),
        std::clamp(g, 0.0, 1.0),
        std::clamp(b, 0.0, 1.0),
    };
    replyPortal(pend->invocation, 0, {{QStringLiteral("color"), QVariant::fromValue(color)}});
}

namespace {

QString decodePortalBytePath(const QVariant &v)
{
    if (!v.isValid())
        return {};
    QByteArray raw;
    if (v.typeId() == QMetaType::QByteArray) {
        raw = v.toByteArray();
    } else if (v.canConvert<QDBusArgument>()) {
        const QDBusArgument arg = v.value<QDBusArgument>();
        if (arg.currentType() == QDBusArgument::ArrayType) {
            arg.beginArray();
            while (!arg.atEnd()) {
                uchar b = 0;
                arg >> b;
                raw.append(static_cast<char>(b));
            }
            arg.endArray();
        }
    } else {
        return v.toString();
    }
    while (raw.endsWith('\0'))
        raw.chop(1);
    return QString::fromUtf8(raw);
}

QStringList decodePortalBytePathList(const QVariant &v)
{
    QStringList out;
    if (!v.isValid())
        return out;
    if (v.canConvert<QDBusArgument>()) {
        const QDBusArgument arg = v.value<QDBusArgument>();
        if (arg.currentType() == QDBusArgument::ArrayType) {
            arg.beginArray();
            while (!arg.atEnd()) {
                QByteArray item;
                arg >> item;
                while (item.endsWith('\0'))
                    item.chop(1);
                if (!item.isEmpty())
                    out.append(QString::fromUtf8(item));
            }
            arg.endArray();
        }
    } else if (v.typeId() == QMetaType::QStringList) {
        out = v.toStringList();
    }
    return out;
}

QJsonObject filterToJson(const PortalFileFilter &f)
{
    QJsonObject obj;
    obj.insert(QStringLiteral("name"), f.name);
    QJsonArray pats;
    for (const PortalFilterRule &r : f.rules) {
        QJsonObject po;
        po.insert(QStringLiteral("type"), static_cast<int>(r.type));
        po.insert(QStringLiteral("pattern"), r.pattern);
        pats.append(po);
    }
    obj.insert(QStringLiteral("patterns"), pats);
    return obj;
}

std::optional<PortalFileFilter> decodeSingleFilterArg(const QDBusArgument &arg)
{
    if (arg.currentType() != QDBusArgument::StructureType)
        return std::nullopt;
    PortalFileFilter f;
    arg.beginStructure();
    arg >> f.name;
    if (!arg.atEnd()) {
        arg.beginArray();
        while (!arg.atEnd()) {
            PortalFilterRule r;
            arg.beginStructure();
            arg >> r.type >> r.pattern;
            arg.endStructure();
            if (!r.pattern.isEmpty())
                f.rules.append(r);
        }
        arg.endArray();
    }
    arg.endStructure();
    if (f.name.isEmpty() && f.rules.isEmpty())
        return std::nullopt;
    return f;
}

std::optional<PortalFileFilter> decodeSingleFilter(const QVariant &v)
{
    if (!v.isValid())
        return std::nullopt;
    if (v.canConvert<PortalFileFilter>()) {
        const PortalFileFilter f = v.value<PortalFileFilter>();
        if (!f.name.isEmpty() || !f.rules.isEmpty())
            return f;
    }
    if (v.canConvert<QDBusArgument>()) {
        const QDBusArgument arg = v.value<QDBusArgument>();
        return decodeSingleFilterArg(arg);
    }
    return std::nullopt;
}

PortalFileFilterList decodePortalFilters(const QVariant &v)
{
    PortalFileFilterList out;
    if (!v.isValid())
        return out;
    if (v.canConvert<PortalFileFilterList>()) {
        return v.value<PortalFileFilterList>();
    }
    if (v.canConvert<QDBusArgument>()) {
        const QDBusArgument arg = v.value<QDBusArgument>();
        if (arg.currentType() == QDBusArgument::ArrayType) {
            arg.beginArray();
            while (!arg.atEnd()) {
                if (auto f = decodeSingleFilterArg(arg))
                    out.append(*f);
            }
            arg.endArray();
        }
    }
    return out;
}

bool filtersEqual(const PortalFileFilter &a, const PortalFileFilter &b)
{
    if (a.name != b.name || a.rules.size() != b.rules.size())
        return false;
    for (int i = 0; i < a.rules.size(); ++i) {
        if (a.rules[i].type != b.rules[i].type || a.rules[i].pattern != b.rules[i].pattern)
            return false;
    }
    return true;
}

QJsonArray decodePortalChoices(const QVariant &v)
{
    QJsonArray out;
    if (!v.isValid() || !v.canConvert<QDBusArgument>())
        return out;
    const QDBusArgument arg = v.value<QDBusArgument>();
    if (arg.currentType() != QDBusArgument::ArrayType)
        return out;
    arg.beginArray();
    while (!arg.atEnd()) {
        QString id;
        QString label;
        QJsonArray opts;
        QString initial;
        arg.beginStructure();
        arg >> id >> label;
        arg.beginArray();
        while (!arg.atEnd()) {
            QString optId;
            QString optLabel;
            arg.beginStructure();
            arg >> optId >> optLabel;
            arg.endStructure();
            QJsonObject oo;
            oo.insert(QStringLiteral("id"), optId);
            oo.insert(QStringLiteral("label"), optLabel);
            opts.append(oo);
        }
        arg.endArray();
        arg >> initial;
        arg.endStructure();

        if (!id.isEmpty()) {
            QJsonObject co;
            co.insert(QStringLiteral("id"), id);
            co.insert(QStringLiteral("label"), label);
            co.insert(QStringLiteral("options"), opts);
            co.insert(QStringLiteral("initial"), initial);
            out.append(co);
        }
    }
    arg.endArray();
    return out;
}

QString resolveLerpKitPoolSocketPath()
{
    const QString envPath = qEnvironmentVariable("LERPKIT_POOL_SOCKET");
    if (!envPath.isEmpty())
        return envPath;
    const QString rt = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (!rt.isEmpty())
        return rt + QStringLiteral("/lerpkit-pool/pool.sock");
    return QStringLiteral("/run/user/%1/lerpkit-pool/pool.sock").arg(::getuid());
}

} // namespace

void PortalBackend::handleFileChooserCall(const QString &method,
                                          const QVariantList &args,
                                          const PortalInvocationPtr &inv)
{
    QString mode;
    if (method == QLatin1String("OpenFile")) {
        mode = QStringLiteral("open");
    } else if (method == QLatin1String("SaveFile")) {
        mode = QStringLiteral("save");
    } else if (method == QLatin1String("SaveFiles")) {
        mode = QStringLiteral("save-files");
    } else {
        replyUnknownMethod(inv, method);
        return;
    }

    if (!requireArgs(args, 5, method, inv))
        return;

    const QString requestPath = extractObjectPath(args.at(0));
    const QString appId = args.at(1).toString();
    const QString title = args.at(3).toString();
    const QVariantMap options = extractVariantMap(args.at(4));

    QJsonObject spec;
    spec.insert(QStringLiteral("mode"), mode);
    spec.insert(QStringLiteral("app_id"), appId);
    spec.insert(QStringLiteral("title"), title);
    spec.insert(QStringLiteral("accept_label"), options.value(QStringLiteral("accept_label")).toString());
    spec.insert(QStringLiteral("multiple"), options.value(QStringLiteral("multiple")).toBool());
    spec.insert(QStringLiteral("directory"), options.value(QStringLiteral("directory")).toBool());

    QString folder = decodePortalBytePath(options.value(QStringLiteral("current_folder")));
    const QString currentFile = decodePortalBytePath(options.value(QStringLiteral("current_file")));
    QString currentName = options.value(QStringLiteral("current_name")).toString();
    if (!currentFile.isEmpty()) {
        const QFileInfo fi(currentFile);
        if (folder.isEmpty())
            folder = fi.absolutePath();
        if (currentName.isEmpty())
            currentName = fi.fileName();
    }
    if (!folder.isEmpty())
        spec.insert(QStringLiteral("current_folder"), folder);
    if (!currentName.isEmpty())
        spec.insert(QStringLiteral("current_name"), currentName);

    const QStringList saveFiles = decodePortalBytePathList(options.value(QStringLiteral("files")));
    if (!saveFiles.isEmpty()) {
        QJsonArray arr;
        for (const QString &f : saveFiles)
            arr.append(f);
        spec.insert(QStringLiteral("files"), arr);
    }

    PortalFileFilterList parsedFilters = decodePortalFilters(options.value(QStringLiteral("filters")));
    int currentFilterIndex = -1;
    if (auto cur = decodeSingleFilter(options.value(QStringLiteral("current_filter")))) {
        for (int i = 0; i < parsedFilters.size(); ++i) {
            if (filtersEqual(parsedFilters[i], *cur)) {
                currentFilterIndex = i;
                break;
            }
        }
        if (currentFilterIndex < 0) {
            parsedFilters.prepend(*cur);
            currentFilterIndex = 0;
        }
    }
    if (!parsedFilters.isEmpty()) {
        QJsonArray filterArr;
        for (const PortalFileFilter &f : parsedFilters)
            filterArr.append(filterToJson(f));
        spec.insert(QStringLiteral("filters"), filterArr);
        spec.insert(QStringLiteral("current_filter_index"),
                    currentFilterIndex >= 0 ? currentFilterIndex : 0);
    }

    const QJsonArray parsedChoices = decodePortalChoices(options.value(QStringLiteral("choices")));
    if (!parsedChoices.isEmpty()) {
        spec.insert(QStringLiteral("choices"), parsedChoices);
    }

    auto *sock = new QLocalSocket(this);
    const QString poolSock = resolveLerpKitPoolSocketPath();
    QLocalSocket allocSock;
    allocSock.connectToServer(poolSock);
    if (allocSock.state() != QLocalSocket::ConnectedState && !allocSock.waitForConnected(250)) {
        const QString poolBin = QDir::homePath() + QStringLiteral("/.local/bin/lerpkit-pool");
        if (qEnvironmentVariableIntValue("LERP_PORTAL_NO_SPAWN_POOL") != 1
            && QFileInfo::exists(poolBin)
            && QProcess::startDetached(poolBin, {})) {
            for (int i = 0; i < 25; ++i) {
                QThread::msleep(60);
                allocSock.connectToServer(poolSock);
                if (allocSock.state() == QLocalSocket::ConnectedState || allocSock.waitForConnected(100))
                    break;
            }
        }
    }
    QString workerSock;
    if (allocSock.state() == QLocalSocket::ConnectedState) {
        allocSock.write("alloc\tchooser\n");
        allocSock.flush();
        QByteArray resp;
        while (resp.indexOf('\n') == -1 && allocSock.waitForReadyRead(2000)) {
            resp.append(allocSock.readAll());
            if (resp.size() > 1024) break;
        }
        const QByteArray line = resp.left(resp.indexOf('\n')).trimmed();
        if (line.startsWith("SOCK ")) {
            workerSock = QString::fromUtf8(line.mid(5));
        }
        allocSock.disconnectFromServer();
    }
    if (!workerSock.isEmpty()) {
        sock->connectToServer(workerSock);
        if (sock->state() != QLocalSocket::ConnectedState) {
            sock->waitForConnected(500);
        }
    }
    if (sock->state() != QLocalSocket::ConnectedState) {
        PortalStores::portalLog(QStringLiteral("FileChooser: lerpkit-pool unavailable at %1").arg(poolSock));
        sock->deleteLater();
        replyPortal(inv, 2);
        return;
    }

    const QString reqId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_fileChooserSockets.insert(reqId, sock);

    auto done = std::make_shared<bool>(false);
    auto finish = [this, reqId, requestPath, inv, sock, done](quint32 code, const QVariantMap &results) {
        if (*done)
            return;
        *done = true;
        m_fileChooserSockets.remove(reqId);
        unregisterRequestObj(requestPath);
        if (sock) {
            sock->disconnect(this);
            sock->abort();
            sock->deleteLater();
        }
        replyPortal(inv, code, results);
    };

    if (m_transport && !requestPath.isEmpty()) {
        m_requestRegs.insert(requestPath);
        m_transport->registerRequestObject(requestPath, [finish]() {
            finish(2, {});
        });
    }

    auto buf = std::make_shared<QByteArray>();
    connect(sock, &QLocalSocket::readyRead, this, [sock, buf, finish, parsedFilters]() {
        buf->append(sock->readAll());
        const int nl = buf->indexOf('\n');
        if (nl == -1)
            return;
        QByteArray line = buf->left(nl).trimmed();
        if (line == "CANCEL") {
            finish(1, {});
            return;
        }
        if (line.startsWith("RESULT ")) {
            line = line.mid(7).trimmed();
        } else if (line.startsWith("ERR ")) {
            finish(2, {});
            return;
        }
        const QJsonObject obj = QJsonDocument::fromJson(line).object();
        const bool accepted = obj.value(QStringLiteral("accepted")).toBool(false);
        QStringList uris;
        for (const QJsonValue &v : obj.value(QStringLiteral("uris")).toArray()) {
            const QString u = v.toString().trimmed();
            if (!u.isEmpty())
                uris.append(u);
        }
        if (!accepted || uris.isEmpty()) {
            finish(1, {});
            return;
        }
        QVariantMap res;
        res.insert(QStringLiteral("uris"), uris);

        const int filterIdx = obj.value(QStringLiteral("current_filter_index")).toInt(-1);
        if (filterIdx >= 0 && filterIdx < parsedFilters.size()) {
            res.insert(QStringLiteral("current_filter"),
                       QVariant::fromValue(parsedFilters.at(filterIdx)));
        }

        const QJsonObject choicesObj = obj.value(QStringLiteral("choices")).toObject();
        if (!choicesObj.isEmpty()) {
            PortalChoicePairList choicePairs;
            for (auto it = choicesObj.constBegin(); it != choicesObj.constEnd(); ++it) {
                choicePairs.append(PortalChoicePair{it.key(), it.value().toString()});
            }
            res.insert(QStringLiteral("choices"), QVariant::fromValue(choicePairs));
        }

        finish(0, res);
    });

    connect(sock, &QLocalSocket::disconnected, this, [finish]() {
        finish(1, {});
    });

    QByteArray jsonBytes = QJsonDocument(spec).toJson(QJsonDocument::Compact);
    jsonBytes.replace('\t', ' ').replace('\n', ' ').replace('\r', ' ');
    const QByteArray wire = QByteArrayLiteral("wait\tchooser\t") + jsonBytes + '\n';
    sock->write(wire);
    sock->flush();
}

bool PortalBackend::isPromptSent(const QString &reqId) const
{
    const auto it = m_pendingPrompts.constFind(reqId);
    return it != m_pendingPrompts.constEnd() && it->sent;
}

QString PortalBackend::promptKind(const QString &reqId) const
{
    const auto it = m_pendingPrompts.constFind(reqId);
    return it != m_pendingPrompts.constEnd() ? it->kind : QString();
}

QString PortalBackend::promptSessionHandle(const QString &reqId) const
{
    const auto it = m_pendingPrompts.constFind(reqId);
    return it != m_pendingPrompts.constEnd() ? it->sessionHandle : QString();
}

void PortalBackend::insertStartedRdSessionForTest(const QString &sessionHandle, const QString &appId)
{
    RdSession sess;
    sess.appId = appId;
    sess.started = true;
    m_rdSessions.insert(sessionHandle, std::move(sess));
}

void PortalBackend::injectRdKeysym(const QString &sessionHandle, int keysym, int state)
{
    rdKeyboardKeysym(sessionHandle, keysym, state);
}

void PortalBackend::injectRdKeycode(const QString &sessionHandle, int keycode, int state)
{
    rdKeyboardKeycode(sessionHandle, keycode, state);
}
