#pragma once

#include "AsyncTask.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

// LerpSystem.SystemInfo: native hardware and OS facts.
class SystemInfo : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit SystemInfo(QObject *parent = nullptr);
    ~SystemInfo() override = default;

    Q_INVOKABLE QVariantMap aboutInfo() const;
    Q_INVOKABLE void refreshAboutInfo();
    Q_INVOKABLE QVariantList xkbLayouts() const;
    Q_INVOKABLE void refreshXkbLayouts();
    Q_INVOKABLE void cancelPending();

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
    LerpAsync::Runner m_async{this};
};
