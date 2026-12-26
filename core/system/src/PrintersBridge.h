#pragma once

#include "AsyncTask.h"

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <memory>

class QThread;

// PrintersBridge: direct local-socket CUPS IPP client, native
// paper-size preference manager, and async libsane scanner discovery. Avoids
// cupsGetDests() so zero-printer hosts never stall on Avahi/mDNS discovery.
class PrintersBridge : public QObject
{
    Q_OBJECT

public:
    explicit PrintersBridge(QObject *parent = nullptr);
    ~PrintersBridge() override;

    QVariantList scanners() const;
    bool scanning() const;

    QVariantMap status();
    void refreshStatus();
    QVariantList jobs(const QString &queueName);
    void refreshJobs(const QString &queueName);
    QString detectPaperSize();
    void refreshScanners();
    void cancelPending();

    void setPaperSize(const QString &size);
    void setDefaultPrinter(const QString &queueName);
    void setPrinterPaused(const QString &queueName, bool paused);
    void cancelAllJobs(const QString &queueName);

    // Pure parsing and validation helpers exposed for unit testing.
    static QString normalizePaperSize(const QString &raw);
    static bool isValidQueueName(const QString &queueName);
    static QString formatScannerName(const QString &vendor,
                                     const QString &model,
                                     const QString &type,
                                     const QString &device);
    static bool updateUserLpoptions(const QString &defaultQueue,
                                    const QString &mediaValue,
                                    QString *errorOut = nullptr);

signals:
    void printersChanged();
    void statusReady(const QVariantMap &info);
    void jobsReady(const QString &queueName, const QVariantList &jobs);
    void scannersChanged();
    void scanningChanged();
    void operationFinished(const QString &op, bool ok, const QString &error);

private:
    struct ShutdownGuard;

    void runAsyncOperation(const QString &op, std::function<bool(QString *errorOut)> work);

    lerp::core::async::Runner m_async{this};
    std::shared_ptr<ShutdownGuard> m_shutdown;
    QList<QPointer<QThread>> m_workers;
    QVariantList m_scanners;
    bool m_scanning = false;
};
