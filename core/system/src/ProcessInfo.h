#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

// ProcessInfo: direct /proc/<pid>/statm RSS lookup and owned-process
// termination without shelling out.
class ProcessInfo : public QObject
{
    Q_OBJECT

public:
    explicit ProcessInfo(QObject *parent = nullptr);

    // Returns { "<pid>": rssKiB } for every readable PID in pids.
    QVariantMap rssKiB(const QVariantList &pids) const;
    bool terminatePid(qint64 pid, bool force = false) const;

    static qint64 readRssKiB(qint64 pid, const QString &procRoot = QStringLiteral("/proc"));
    static QVariantMap rssKiBFromRoot(const QVariantList &pids, const QString &procRoot);
};
