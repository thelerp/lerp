#include "StateStore.h"

#include <QDir>
#include <QFile>
#include <QJSValue>
#include <QJsonDocument>

namespace SettingsCore {
namespace {

QString xdgStateHome()
{
    const QString env = qEnvironmentVariable("XDG_STATE_HOME").trimmed();
    return env.isEmpty() ? (QDir::homePath() + QStringLiteral("/.local/state")) : env;
}

QVariant normalizeQmlVariant(const QVariant &v)
{
    if (v.userType() == qMetaTypeId<QJSValue>())
        return v.value<QJSValue>().toVariant();
    return v;
}

} // namespace

StateStore::StateStore(QObject *parent)
    : QObject(parent)
    , m_path(xdgStateHome() + QStringLiteral("/lerp/state.json"))
    , m_client(this)
{
    loadColdFromDisk();

    connect(&m_client, &SettingsReader::daemonAvailabilityChanged, this, [this](bool avail) {
        if (avail) {
            bool ok = false;
            const QJsonObject st = m_client.getState(&ok);
            if (ok)
                applyStateObject(st);
        }
    });
    connect(&m_client, &SettingsReader::stateChanged, this, &StateStore::applyStateObject);

    m_client.start();
    if (m_client.daemonAvailable()) {
        bool ok = false;
        const QJsonObject st = m_client.getState(&ok);
        if (ok)
            applyStateObject(st);
    }

    m_ready = true;
    emit readyChanged();
}

void StateStore::loadColdFromDisk()
{
    QFile f(m_path);
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(f.read(2 * 1024 * 1024));
    if (doc.isObject())
        m_state = doc.object().toVariantMap();
}

void StateStore::applyStateObject(const QJsonObject &obj)
{
    const QVariantMap next = obj.toVariantMap();
    if (next == m_state)
        return;
    const bool usageChanged = next.value(QStringLiteral("appUsage")) != m_state.value(QStringLiteral("appUsage"));
    m_state = next;
    if (usageChanged)
        emit appUsageChanged();
    ++m_generation;
    emit generationChanged();
    emit changed();
}

QString StateStore::path() const { return m_path; }
bool StateStore::ready() const { return m_ready; }
int StateStore::generation() const { return m_generation; }
QVariantMap StateStore::appUsage() const { return m_state.value(QStringLiteral("appUsage")).toMap(); }
QVariant StateStore::get(const QString &key) const { return m_state.value(key); }

bool StateStore::set(const QString &key, const QVariant &value)
{
    return patch({{key, normalizeQmlVariant(value)}});
}

bool StateStore::patch(const QVariantMap &values)
{
    QString err;
    if (!m_client.patchState(QJsonObject::fromVariantMap(values), &err))
        return false;
    QVariantMap next = m_state;
    for (auto it = values.cbegin(); it != values.cend(); ++it)
        next.insert(it.key(), it.value());
    applyStateObject(QJsonObject::fromVariantMap(next));
    return true;
}

bool StateStore::remove(const QString &key)
{
    QString err;
    if (!m_client.removeStateKey(key, &err))
        return false;
    if (m_state.remove(key) > 0) {
        if (key == QLatin1String("appUsage"))
            emit appUsageChanged();
        ++m_generation;
        emit generationChanged();
        emit changed();
    }
    return true;
}

bool StateStore::reload()
{
    bool ok = false;
    const QJsonObject st = m_client.getState(&ok);
    if (ok)
        applyStateObject(st);
    return m_ready;
}

} // namespace SettingsCore
