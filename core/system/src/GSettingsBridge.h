#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QVariant>
#include <QVariantMap>

#include <memory>

// GSettingsBridge: native GLib/GIO GSettings reader, writer, and change watcher.
class GSettingsBridge : public QObject
{
    Q_OBJECT

public:
    explicit GSettingsBridge(QObject *parent = nullptr);
    ~GSettingsBridge() override;

    bool available() const { return m_available; }

    bool hasSchema(const QString &schema) const;
    bool hasKey(const QString &schema, const QString &key) const;
    QVariant get(const QString &schema, const QString &key,
                             const QVariant &fallback = QVariant());
    bool set(const QString &schema, const QString &key, const QVariant &value);
    QVariantMap a11yStatus();
    bool setOskEnabled(bool on);
    void watchSchema(const QString &schema);

    static bool isGioAvailable();
    static QVariant readKey(const QString &schema, const QString &key,
                            const QVariant &fallback = QVariant());
    static bool writeKey(const QString &schema, const QString &key, const QVariant &value);
    static bool isAllowedWriteKey(const QString &schema, const QString &key);
    static QList<qint64> findPidsByName(const QString &name,
                                        const QString &procRoot = QStringLiteral("/proc"),
                                        bool currentUserOnly = false);

Q_SIGNALS:
    void keyChanged(const QString &schema, const QString &key, const QVariant &value);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
    bool m_available = false;
};
