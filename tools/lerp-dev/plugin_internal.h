#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

namespace plugin_detail {

struct Descriptor {
    QString dir;
    bool builtin = false;
    QJsonObject manifest;
    QString error;
    QJsonArray ipc;
};

const QStringList &kinds();
const QStringList &capabilities();
const QHash<QString, QString> &entryKeys();
const QSet<QString> &tileSizes();
const QSet<QString> &reservedIpc();

// Manifest discovery & validation (plugin_manifest.cpp)
bool safeRelative(const QString &path);
QStringList validateManifest(const QJsonValue &value, bool builtin);
QStringList unknownManifestKeys(const QJsonObject &manifest);
QJsonObject readManifest(const QString &directory, QJsonValue *raw, QString *error);
QJsonArray ipcTargetDetails(const QString &directory, const QJsonObject &manifest);
QStringList folderSymlinks(const QString &path);
QList<Descriptor> scan();
QString manifestId(const Descriptor &descriptor);
QStringList validateDir(const QString &path, bool builtin, bool checkDuplicate,
                        bool checkIpcDuplicate, const QString &ignoreDir = {});
QList<QJsonObject> lintPluginDir(const QString &directory, bool builtin,
                                 QJsonObject *info = nullptr);

// Paths, IPC & config state (plugin_state.cpp)
QString userDir();
QString configPath();
QString shellDir();
QString builtinDir();
bool ipc(const QStringList &arguments, QString *output = nullptr);
bool configIpc(const QStringList &arguments, QString *output = nullptr);
QJsonObject loadConfig();
QJsonObject currentPlugins();
QStringList stringArray(const QJsonValue &value);
bool writePlugins(const QJsonObject &plugins);
bool isEnabled(const Descriptor &descriptor, const QStringList &enabled,
               const QStringList &disabled);
QJsonObject installedPin(const QString &directory);
void writePin(const QString &directory, const QString &url, const QString &rev);
QJsonArray uniqueArray(const QStringList &values);
bool setEnabledState(const QString &id, bool on);
void clonePlacement(const QString &sourceId, const QString &newId);
void recordTrustedClone(const QString &id);
void removeTrustedClone(const QString &id);
bool isTrustedClone(const QString &id);

// Git & filesystem operations (plugin_ops.cpp)
QStringList gitSafeArgs(bool allowLocal = false);
bool validGitRev(const QString &rev);
bool validPluginUrl(const QString &url, bool allowLocal, QString *error);
void stripGitHooks(const QString &repoDir);
QString gitHead(const QString &path);
bool copyTree(const QString &source, const QString &destination, QString *error);
int pluginAdd(const QString &url, bool enable, bool assumeYes, const QString &rev,
              const QString &expectId, bool allowLocal);
int pluginRemove(const QString &id);
int pluginClone(const QString &sourceId);
int pluginUpdate(const QString &id, const QString &rev);
int pluginCreate(const QString &id, const QString &kind, const QString &name,
                 const QString &destDir);
int pluginLock(const QString &lockPath);
int pluginRestore(const QString &lockPath, bool prune, bool assumeYes, bool allowLocal);
int pluginLook(const QStringList &arguments);

} // namespace plugin_detail
