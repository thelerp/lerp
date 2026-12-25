#pragma once

#include "LerpQmlCompat.h"
#include "SettingsClient.h"

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVariant>
#include <QVariantMap>

namespace SettingsCore {

// Thin reactive QML singleton proxy (`StateStore`) backed 100% by lerp-settingsd.
// Zero direct writes to state.json (eliminates competing shell vs daemon writers).
class StateStore : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QString path READ path CONSTANT)
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
    Q_PROPERTY(int generation READ generation NOTIFY generationChanged)
    Q_PROPERTY(QVariantMap appUsage READ appUsage NOTIFY appUsageChanged)

public:
    explicit StateStore(QObject *parent = nullptr);
    ~StateStore() override = default;

    QString path() const;
    bool ready() const;
    int generation() const;
    QVariantMap appUsage() const;

    Q_INVOKABLE QVariant get(const QString &key) const;
    Q_INVOKABLE bool set(const QString &key, const QVariant &value);
    Q_INVOKABLE bool patch(const QVariantMap &values);
    Q_INVOKABLE bool remove(const QString &key);
    Q_INVOKABLE bool reload();
    Q_INVOKABLE void flush() {}

signals:
    void appUsageChanged();
    void changed();
    void readyChanged();
    void generationChanged();

private:
    void loadColdFromDisk();
    void applyStateObject(const QJsonObject &obj);

    QString m_path;
    SettingsAdminClient m_client;
    QVariantMap m_state;
    int m_generation = 0;
    bool m_ready = false;
};

} // namespace SettingsCore
