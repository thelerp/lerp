#include "plugin_internal.h"

#include "io.h"
#include "jsonutil.h"
#include "manifest.h"
#include "util.h"

#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QProcess>

namespace plugin_detail {

QString userDir() { return configHome() + QStringLiteral("/lerp/plugins"); }
QString configPath() { return configHome() + QStringLiteral("/lerp/config.json"); }
QString shellDir() { return findShellDir(Manifest::rootFromExecutable()); }
QString builtinDir() { return shellDir() + QStringLiteral("/plugins/builtin"); }

bool ipc(const QStringList &arguments, QString *output)
{
    QProcess process;
    process.start(QStringLiteral("qs"),
                  QStringList{QStringLiteral("-c"), QStringLiteral("Lerp"),
                              QStringLiteral("ipc"), QStringLiteral("call"),
                              QStringLiteral("plugins")}
                      + arguments);
    if (!process.waitForFinished(4000)) {
        process.kill();
        return false;
    }
    if (output)
        *output = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
    return process.exitCode() == 0;
}

bool configIpc(const QStringList &arguments, QString *output)
{
    QProcess process;
    process.start(QStringLiteral("qs"),
                  QStringList{QStringLiteral("-c"), QStringLiteral("Lerp"),
                              QStringLiteral("ipc"), QStringLiteral("call"),
                              QStringLiteral("config")}
                      + arguments);
    if (!process.waitForFinished(6000)) {
        process.kill();
        return false;
    }
    if (output)
        *output = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
    return process.exitCode() == 0;
}

QJsonObject loadConfig()
{
    QFile file(configPath());
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

QJsonObject currentPlugins()
{
    QString output;
    if (configIpc({QStringLiteral("getSection"), QStringLiteral("plugins")}, &output)
        && !output.isEmpty()) {
        const QJsonDocument document = QJsonDocument::fromJson(output.toUtf8());
        if (document.isObject())
            return document.object();
    }
    return loadConfig().value(QStringLiteral("plugins")).toObject();
}

QStringList stringArray(const QJsonValue &value)
{
    QStringList result;
    for (const QJsonValue &item : value.toArray())
        if (item.isString())
            result << item.toString();
    return result;
}

bool writePlugins(const QJsonObject &plugins)
{
    if (!configIpc({QStringLiteral("patch"), QStringLiteral("plugins"),
                    QString::fromUtf8(QJsonDocument(plugins).toJson(QJsonDocument::Compact))})) {
        err() << "Lerp is not running; start it with lerp-start before changing plugin state\n";
        return false;
    }
    return true;
}

bool isEnabled(const Descriptor &descriptor, const QStringList &enabled,
               const QStringList &disabled)
{
    const QString id = descriptor.manifest.value(QStringLiteral("id")).toString();
    if (!descriptor.error.isEmpty())
        return false;
    if (descriptor.builtin) {
        if (descriptor.manifest.value(QStringLiteral("defaultEnabled")).isBool()
            && !descriptor.manifest.value(QStringLiteral("defaultEnabled")).toBool())
            return enabled.contains(id);
        return !disabled.contains(id);
    }
    return enabled.contains(id);
}

QJsonObject installedPin(const QString &directory)
{
    QFile file(directory + QStringLiteral("/.installed-rev.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

void writePin(const QString &directory, const QString &url, const QString &rev)
{
    QJsonObject pin{{QStringLiteral("url"), url}, {QStringLiteral("rev"), rev},
                    {QStringLiteral("at"), qint64(QDateTime::currentSecsSinceEpoch())}};
    QFile file(directory + QStringLiteral("/.installed-rev.json"));
    if (file.open(QIODevice::WriteOnly))
        file.write((jsonPretty(pin) + QLatin1Char('\n')).toUtf8());
}

QJsonArray uniqueArray(const QStringList &values)
{
    QJsonArray array;
    QSet<QString> seen;
    for (const QString &value : values)
        if (!seen.contains(value)) {
            seen.insert(value);
            array.append(value);
        }
    return array;
}

bool setEnabledState(const QString &id, bool on)
{
    for (const Descriptor &descriptor : scan())
        if (manifestId(descriptor) == id
            && descriptor.manifest.value(QStringLiteral("required")).toBool() && !on) {
            out() << "refused: " << id << " is required by the shell\n";
            return false;
        }
    if (ipc({on ? QStringLiteral("enable") : QStringLiteral("disable"), id})) {
        out() << (on ? "enabled " : "disabled ") << id << '\n';
        return true;
    }
    QJsonObject plugins = currentPlugins();
    QStringList enabled = stringArray(plugins.value(QStringLiteral("enabled")));
    QStringList disabled = stringArray(plugins.value(QStringLiteral("disabled")));
    if (on) {
        if (!enabled.contains(id)) enabled << id;
        disabled.removeAll(id);
    } else {
        if (!disabled.contains(id)) disabled << id;
        enabled.removeAll(id);
    }
    plugins.insert(QStringLiteral("enabled"), uniqueArray(enabled));
    plugins.insert(QStringLiteral("disabled"), uniqueArray(disabled));
    if (!writePlugins(plugins))
        return false;
    out() << (on ? "enabled " : "disabled ") << id
          << " (config only; shell reloads on next start)\n";
    return true;
}

void clonePlacement(const QString &sourceId, const QString &newId)
{
    QJsonObject source;
    QString output;
    if (ipc({QStringLiteral("placements")}, &output)) {
        for (const QJsonValue &value : QJsonDocument::fromJson(output.toUtf8()).array())
            if (value.toObject().value(QStringLiteral("id")).toString() == sourceId) {
                source = value.toObject();
                break;
            }
    }
    QJsonObject plugins = currentPlugins();
    QJsonArray placements = plugins.value(QStringLiteral("placements")).toArray();
    if (source.isEmpty())
        for (const QJsonValue &value : placements)
            if (value.toObject().value(QStringLiteral("id")).toString() == sourceId) {
                source = value.toObject();
                break;
            }
    if (source.isEmpty())
        return;
    const QString section = source.value(QStringLiteral("section")).toString(
        QStringLiteral("right"));
    const int index = int(source.value(QStringLiteral("index")).toDouble());
    if (ipc({QStringLiteral("place"), newId, section, QString::number(index)}))
        return;
    for (const QJsonValue &value : placements)
        if (value.toObject().value(QStringLiteral("id")).toString() == newId)
            return;
    placements.append(QJsonObject{{QStringLiteral("id"), newId},
                                  {QStringLiteral("section"), section},
                                  {QStringLiteral("index"), index}});
    plugins.insert(QStringLiteral("placements"), placements);
    writePlugins(plugins);
}

void recordTrustedClone(const QString &id)
{
    if (id.isEmpty())
        return;
    QJsonObject plugins = currentPlugins();
    QStringList list = stringArray(plugins.value(QStringLiteral("trustedClones")));
    if (!list.contains(id)) {
        list << id;
        plugins.insert(QStringLiteral("trustedClones"), uniqueArray(list));
        writePlugins(plugins);
    }
}

void removeTrustedClone(const QString &id)
{
    if (id.isEmpty())
        return;
    QJsonObject plugins = currentPlugins();
    QStringList list = stringArray(plugins.value(QStringLiteral("trustedClones")));
    if (list.removeAll(id) > 0) {
        plugins.insert(QStringLiteral("trustedClones"), uniqueArray(list));
        writePlugins(plugins);
    }
}

bool isTrustedClone(const QString &id)
{
    if (id.isEmpty())
        return false;
    return stringArray(currentPlugins().value(QStringLiteral("trustedClones"))).contains(id);
}

} // namespace plugin_detail
