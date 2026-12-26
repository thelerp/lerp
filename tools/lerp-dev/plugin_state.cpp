#include "plugin_internal.h"

#include "io.h"
#include "jsonutil.h"
#include "manifest.h"
#include "util.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QSaveFile>

#include <algorithm>

namespace plugin_detail {
using namespace Qt::StringLiterals;

namespace {

QString shellSocketPath()
{
    if (const QString p = qEnvironmentVariable("LERP_SHELL_SOCKET").trimmed(); !p.isEmpty())
        return p;
    const QString rt = qEnvironmentVariable("XDG_RUNTIME_DIR").trimmed();
    return rt.isEmpty() ? u"/tmp/lerp-shell.sock"_s : rt + u"/lerp-shell.sock"_s;
}

QString quoteArg(const QString &arg)
{
    const bool needs = arg.isEmpty() || std::any_of(arg.cbegin(), arg.cend(), [](QChar c) {
        return c.isSpace() || c == u'"' || c == u'\'' || c == u'\\';
    });
    if (!needs) return arg;
    QString out(u'"');
    for (const QChar c : arg) {
        if (c == u'"' || c == u'\\') out.append(u'\\');
        out.append(c);
    }
    return out + u'"';
}

bool ipcCall(const QString &target, const QStringList &arguments, int timeoutMs, QString *output)
{
    QLocalSocket sock;
    sock.connectToServer(shellSocketPath());
    if (!sock.waitForConnected(std::min(timeoutMs, 2000))) return false;
    QStringList wire{quoteArg(target)};
    for (const QString &a : arguments) wire << quoteArg(a);
    sock.write(wire.join(u' ').toUtf8() + '\n');
    if (!sock.waitForBytesWritten(timeoutMs)) return false;

    QByteArray response;
    QElapsedTimer timer;
    timer.start();
    while (!response.contains('\n')) {
        const int rem = timeoutMs - int(timer.elapsed());
        if (rem <= 0 || !sock.waitForReadyRead(rem)) break;
        response.append(sock.readAll());
    }
    response.append(sock.readAll());
    const qsizetype nl = response.indexOf('\n');
    const QString line = QString::fromUtf8(nl >= 0 ? response.left(nl) : response).trimmed();
    if (line == "OK"_L1) { if (output) output->clear(); return true; }
    if (line.startsWith("OK "_L1)) { if (output) *output = line.mid(3); return true; }
    return false;
}

QJsonObject readJsonObject(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject{};
}

bool onByDefault(const Descriptor &d)
{
    return d.builtin && (!d.manifest.value(u"defaultEnabled"_s).isBool()
                         || d.manifest.value(u"defaultEnabled"_s).toBool());
}

QJsonObject findPlacement(const QJsonArray &arr, const QString &id)
{
    for (const QJsonValue &v : arr)
        if (const QJsonObject o = v.toObject(); o.value(u"id"_s).toString() == id) return o;
    return {};
}

} // namespace

QString userDir() { return configHome() + u"/lerp/plugins"_s; }
QString configPath() { return configHome() + u"/lerp/config.json"_s; }
QString shellDir() { return findShellDir(Manifest::rootFromExecutable()); }
QString builtinDir() { return shellDir() + u"/plugins/builtin"_s; }

bool ipc(const QStringList &arguments, QString *output) { return ipcCall(u"plugins"_s, arguments, 4000, output); }
bool configIpc(const QStringList &arguments, QString *output) { return ipcCall(u"config"_s, arguments, 6000, output); }
QJsonObject loadConfig() { return readJsonObject(configPath()); }
QJsonObject installedPin(const QString &directory) { return readJsonObject(directory + u"/.installed-rev.json"_s); }

QJsonObject currentPlugins()
{
    QString output;
    if (configIpc({u"getSection"_s, u"plugins"_s}, &output) && !output.isEmpty())
        if (const QJsonDocument doc = QJsonDocument::fromJson(output.toUtf8()); doc.isObject())
            return doc.object();
    return loadConfig().value(u"plugins"_s).toObject();
}

QStringList stringArray(const QJsonValue &value)
{
    QStringList out;
    for (const QJsonValue &v : value.toArray())
        if (v.isString()) out << v.toString();
    return out;
}

bool writePlugins(const QJsonObject &plugins)
{
    if (configIpc({u"patch"_s, u"plugins"_s,
                   QString::fromUtf8(QJsonDocument(plugins).toJson(QJsonDocument::Compact))}))
        return true;
    err() << "Lerp is not running; start it with lerp-start before changing plugin state\n";
    return false;
}

bool isEnabled(const Descriptor &d, const QStringList &enabled, const QStringList &disabled)
{
    if (!d.error.isEmpty()) return false;
    const QString id = d.manifest.value(u"id"_s).toString();
    return onByDefault(d) ? !disabled.contains(id) : enabled.contains(id);
}

void writePin(const QString &directory, const QString &url, const QString &rev)
{
    const QJsonObject pin{{u"url"_s, url}, {u"rev"_s, rev}, {u"at"_s, qint64(QDateTime::currentSecsSinceEpoch())}};
    QSaveFile file(directory + u"/.installed-rev.json"_s);
    if (!file.open(QIODevice::WriteOnly)) return;
    const QByteArray payload = (jsonPretty(pin) + u'\n').toUtf8();
    if (file.write(payload) != payload.size()) { file.cancelWriting(); return; }
    file.commit();
}

QJsonArray uniqueArray(const QStringList &values)
{
    QJsonArray array;
    QSet<QString> seen;
    for (const QString &v : values)
        if (!seen.contains(v)) { seen.insert(v); array.append(v); }
    return array;
}

bool setEnabledState(const QString &id, bool on)
{
    bool scanned = false, defOn = false;
    if (!on) {
        scanned = true;
        for (const Descriptor &d : scan()) {
            if (manifestId(d) != id) continue;
            if (d.manifest.value(u"required"_s).toBool()) {
                out() << "refused: " << id << " is required by the shell\n";
                return false;
            }
            defOn = onByDefault(d);
            break;
        }
    }
    if (ipc({on ? u"enable"_s : u"disable"_s, id})) {
        out() << (on ? "enabled " : "disabled ") << id << '\n';
        return true;
    }
    if (!scanned)
        for (const Descriptor &d : scan())
            if (manifestId(d) == id) { defOn = onByDefault(d); break; }
    QJsonObject plugins = currentPlugins();
    QStringList enabled = stringArray(plugins.value(u"enabled"_s));
    QStringList disabled = stringArray(plugins.value(u"disabled"_s));
    enabled.removeAll(id);
    disabled.removeAll(id);
    if (defOn) { if (!on) disabled << id; }
    else if (on) enabled << id;
    plugins.insert(u"enabled"_s, uniqueArray(enabled));
    plugins.insert(u"disabled"_s, uniqueArray(disabled));
    if (!writePlugins(plugins)) return false;
    out() << (on ? "enabled " : "disabled ") << id << " (config only; shell reloads on next start)\n";
    return true;
}

void clonePlacement(const QString &sourceId, const QString &newId)
{
    auto tryPlace = [&](const QJsonObject &src) {
        return !src.isEmpty() && ipc({u"place"_s, newId, src.value(u"section"_s).toString(u"right"_s),
                                      QString::number(int(src.value(u"index"_s).toDouble()))});
    };
    QJsonObject source;
    QString output;
    if (ipc({u"placements"_s}, &output))
        source = findPlacement(QJsonDocument::fromJson(output.toUtf8()).array(), sourceId);
    if (tryPlace(source)) return;

    QJsonObject plugins = currentPlugins();
    QJsonArray placements = plugins.value(u"placements"_s).toArray();
    if (source.isEmpty()) source = findPlacement(placements, sourceId);
    if (source.isEmpty() || tryPlace(source) || !findPlacement(placements, newId).isEmpty()) return;
    placements.append(QJsonObject{{u"id"_s, newId},
                                  {u"section"_s, source.value(u"section"_s).toString(u"right"_s)},
                                  {u"index"_s, int(source.value(u"index"_s).toDouble())}});
    plugins.insert(u"placements"_s, placements);
    writePlugins(plugins);
}

static void updateTrustedClones(const QString &id, bool add)
{
    if (id.isEmpty()) return;
    QJsonObject plugins = currentPlugins();
    QStringList list = stringArray(plugins.value(u"trustedClones"_s));
    const bool changed = add ? (!list.contains(id) && (list << id, true)) : (list.removeAll(id) > 0);
    if (changed) {
        plugins.insert(u"trustedClones"_s, uniqueArray(list));
        writePlugins(plugins);
    }
}

void recordTrustedClone(const QString &id) { updateTrustedClones(id, true); }
void removeTrustedClone(const QString &id) { updateTrustedClones(id, false); }

bool isTrustedClone(const QString &id)
{
    return !id.isEmpty() && stringArray(currentPlugins().value(u"trustedClones"_s)).contains(id);
}

} // namespace plugin_detail
