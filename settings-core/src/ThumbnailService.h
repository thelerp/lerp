#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>

class QProcess;

// Internal freedesktop thumbnail subsystem used by PathInfo. Not a QML type.
class ThumbnailService : public QObject
{
    Q_OBJECT

public:
    struct Thumbnailer {
        QString exec;
        QStringList mimeTypes;
    };

    explicit ThumbnailService(QObject *parent = nullptr);
    ~ThumbnailService() override;

    static QString fileUri(const QString &path);
    static QString thumbnailKey(const QString &path);
    static QString sharedThumbnail(const QString &path);
    static QString pngText(const QString &file, const QString &key);
    static QList<Thumbnailer> thumbnailers();
    static QStringList expandExec(const QString &exec, const QString &input,
                                  const QString &output, int size);

    void requestThumbnail(const QString &path);

signals:
    void thumbnailReady(const QString &path, const QString &thumb);
    void thumbnailFailed(const QString &path);

private:
    struct Job {
        QString path;
        QString mime;
        QStringList candidates;
    };

    void pump();
    void startJob(Job job);
    void finishJob(QProcess *process, const Job &job, const QString &tmp, bool ok);

    QList<Job> m_queue;
    QSet<QString> m_inFlight;
    QSet<QString> m_failed;
    QHash<QProcess *, QString> m_activeProcesses;
    int m_running = 0;
};
