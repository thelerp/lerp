#pragma once

#include <QObject>
#include <QStringList>

class QFileSystemWatcher;
class QTimer;

// Trash: freedesktop home trash ($XDG_DATA_HOME/Trash/{files,info}).
class Trash : public QObject
{
    Q_OBJECT

public:
    explicit Trash(QObject *parent = nullptr);

    bool full() const { return m_full; }

    void refresh();
    bool trash(const QStringList &paths);
    bool empty();

signals:
    void changed();

private:
    void update();
    QString reserveInfo(const QString &base, const QString &source);

    QFileSystemWatcher *m_watcher = nullptr;
    QTimer *m_debounce = nullptr;
    QString m_root;
    QString m_files;
    QString m_info;
    bool m_full = false;
};
