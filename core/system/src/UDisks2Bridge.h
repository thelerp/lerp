#pragma once

#include "AsyncTask.h"

#include <QDBusMessage>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <atomic>
#include <memory>
#include <thread>

// UDisks2Bridge: native QtDBus client for org.freedesktop.UDisks2
// plus fast in-process filesystem summary and background directory breakdown.
// Connects lazily on first UDisks2 query or mutation so idle overhead is zero.
// LERP_UDISKS_BUS=session selects the session bus for tests;
// LERP_UDISKS_SERVICE overrides the D-Bus service name for tests.
class UDisks2Bridge : public QObject
{
    Q_OBJECT

public:
    explicit UDisks2Bridge(QObject *parent = nullptr);
    ~UDisks2Bridge() override;

    bool available() const;

    // UDisks2 block/volume queries and async mutations
    QVariantList volumes();
    void refreshVolumes();
    void cancelPending();
    void mount(const QString &objectPath, const QVariantMap &options = QVariantMap());
    void unmount(const QString &objectPath, bool force = false);
    void unlock(const QString &objectPath, const QString &passphrase);
    void lock(const QString &objectPath);
    void eject(const QString &drivePath);
    void powerOff(const QString &drivePath);

    // Local storage summary and async directory breakdown
    QVariantMap diskSummary() const;
    void refreshDiskSummary();
    void refreshBreakdown();

    // Pure parsing and validation helpers exposed for unit testing.
    static bool isValidUDisksObjectPath(const QString &path,
                                        const QString &requiredPrefix = QString());
    static QString unescapeMountField(const QString &field);
    static QVariantList parseMountsFile(const QString &mountsPath = QStringLiteral("/proc/mounts"));
    static QString resolveXdgUserDir(const QString &key, const QString &fallbackSubdir,
                                     const QString &homeDir, const QString &configHome);
    static qint64 directorySizeBytes(const QString &path,
                                     const std::atomic<bool> *cancel = nullptr,
                                     int timeoutMs = 2000);

signals:
    void volumesChanged();
    void volumesReady(const QVariantList &volumes);
    void mounted(const QString &objectPath, const QString &mountPoint);
    void unlocked(const QString &objectPath, const QString &cleartextPath);
    void operationFinished(const QString &op, const QString &target, bool ok, const QString &error);
    void diskSummaryReady(const QVariantMap &summary);
    void breakdownReady(const QVariantMap &data);

private slots:
    void onObjectManagerSignal(const QDBusMessage &message);
    void onPropertiesChanged(const QString &interface,
                             const QVariantMap &changed,
                             const QStringList &invalidated);

private:
    void ensureSubscribed();
    void stopBreakdownThread();

    mutable bool m_availableChecked = false;
    mutable bool m_available = false;
    bool m_subscribed = false;

    std::atomic<quint64> m_breakdownGen{0};
    std::shared_ptr<std::atomic<bool>> m_breakdownCancel;
    std::thread m_breakdownThread;

    lerp::core::async::Runner m_async{this};
};
