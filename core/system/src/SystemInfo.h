#pragma once

#include "AsyncTask.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

// SystemInfo: native hardware and OS facts.
class SystemInfo : public QObject
{
    Q_OBJECT

public:
    explicit SystemInfo(QObject *parent = nullptr);
    ~SystemInfo() override = default;

    QVariantMap aboutInfo() const;
    void refreshAboutInfo();
    QVariantList xkbLayouts() const;
    void refreshXkbLayouts();
    void cancelPending();

    static bool isJunkDmi(const QString &value);
    static QString cleanVendor(const QString &vendor);
    static QString cleanCpuName(const QString &raw);
    static int roundMemTotalGb(quint64 memTotalKiB);
    static QString formatStorageBytes(double bytes);
    static QHash<QString, QString> parseOsRelease(const QString &contents);
    static QVariantList parseEvdevLayouts(const QString &path);

signals:
    void aboutInfoReady(const QVariantMap &info);
    void xkbLayoutsReady(const QVariantList &layouts);

private:
    lerp::core::async::Runner m_async{this};
};
