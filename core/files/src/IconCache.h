#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>

class QProcess;
class QTimer;

// Serves pre-rendered themed icon PNGs without loading QIcon/QtSvg in the
// shell process; misses queue an out-of-process lerp-icon-cache batch.
class IconCache : public QObject
{
    Q_OBJECT

public:
    explicit IconCache(QObject *parent = nullptr);
    ~IconCache() override;

    QString url(const QString &name, int px);
    void setTheme(const QString &theme);
    QString setThemeForDark(bool dark);
    QString setThemeForStyle(const QString &style, bool dark);
    void refresh();
    void ensureClearThemes();
    int revision() const { return m_revision; }
    QString theme() const { return m_theme; }
    QString cacheDir() const;

    static QString findHelper();

signals:
    void revisionChanged();
    void themeChanged();
    void clearThemesSynced();

private:
    struct Request
    {
        QString name;
        int px = 0;
        qint64 stamp = 0;
    };

    void queue(const Request &request);
    void flush();
    void helperFinished();

    QString m_theme;
    QString m_helper;
    QSet<QString> m_queued;
    QHash<QString, qint64> m_inFlightStamps;
    QList<Request> m_inFlight;
    QHash<QString, qint64> m_failed;
    QList<Request> m_queue;
    QPointer<QProcess> m_process;
    QPointer<QProcess> m_clearProcess;
    QTimer *m_flushTimer = nullptr;
    int m_revision = 0;
    bool m_warnedMissingHelper = false;
};
