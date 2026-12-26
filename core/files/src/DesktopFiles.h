#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantList>

class QFileSystemWatcher;
class QTimer;

// DesktopFiles: watched direct children of the desktop folder and
// basic file operations.
class DesktopFiles : public QObject
{
    Q_OBJECT

public:
    explicit DesktopFiles(QObject *parent = nullptr);

    QString path() const { return m_path; }
    void setPath(const QString &path);
    QVariantList entries() const { return m_entries; }

    void refresh();
    QString newFolder();
    bool rename(const QString &oldPath, const QString &name);
    bool combine(const QString &first, const QString &second);
    bool moveInto(const QStringList &paths, const QString &folder);
    bool duplicate(const QStringList &paths);
    bool makeAliases(const QStringList &paths);
    bool linkFolder(const QString &srcPath);
    QString desktopIcon(const QString &path) const;
    bool launchDesktopFile(const QString &path) const;

    static QStringList parseExec(const QString &exec);

signals:
    void pathChanged();
    void entriesChanged();

private:
    void scan();
    void watch();
    QString uniqueName(const QString &base) const;
    bool isContained(const QString &candidate) const;

    QFileSystemWatcher *m_watcher = nullptr;
    QTimer *m_debounce = nullptr;
    QString m_path;
    QVariantList m_entries;
};
