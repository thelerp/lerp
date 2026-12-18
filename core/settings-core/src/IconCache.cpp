#include "IconCache.h"

#include "ThemeIconCache.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QProcess>
#include <QStandardPaths>
#include <QStringList>
#include <QTimer>
#include <QUrl>

#include <utility>

namespace {

QString requestKey(const QString &name, int px)
{
    return QString::number(px) + QLatin1Char('|') + name;
}

qint64 failureStamp(const QString &name)
{
    if (!QDir::isAbsolutePath(name))
        return -1;
    const QFileInfo info(name);
    return info.isFile() ? info.lastModified().toMSecsSinceEpoch() : -2;
}

} // namespace

IconCache::IconCache(QObject *parent)
    : QObject(parent)
    , m_theme(ThemeIconCache::currentTheme())
    , m_helper(findHelper())
    , m_flushTimer(new QTimer(this))
{
    m_flushTimer->setSingleShot(true);
    m_flushTimer->setInterval(30);
    connect(m_flushTimer, &QTimer::timeout, this, &IconCache::flush);
}

IconCache::~IconCache()
{
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->waitForFinished(1000);
    }
    if (m_clearProcess) {
        m_clearProcess->disconnect(this);
        m_clearProcess->kill();
        m_clearProcess->waitForFinished(1000);
    }
}

QString IconCache::cacheDir() const
{
    return ThemeIconCache::themeDir(m_theme);
}

void IconCache::setTheme(const QString &theme)
{
    const QString next = theme.trimmed();
    if (next.isEmpty() || next == m_theme)
        return;

    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->deleteLater();
        m_process = nullptr;
    }
    m_flushTimer->stop();
    m_queued.clear();
    m_inFlightStamps.clear();
    m_inFlight.clear();
    m_failed.clear();
    m_queue.clear();

    m_theme = next;
    QIcon::setThemeName(m_theme);
    ++m_revision;
    emit themeChanged();
    emit revisionChanged();
}

QString IconCache::setThemeForDark(bool dark)
{
    const QString resolved = ThemeIconCache::resolveVariant(m_theme, dark);
    setTheme(resolved);
    return m_theme;
}

QString IconCache::setThemeForStyle(const QString &style, bool dark)
{
    const QString resolved = ThemeIconCache::resolveStyle(m_theme, style, dark);
    setTheme(resolved);
    return m_theme;
}

void IconCache::refresh()
{
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->deleteLater();
        m_process = nullptr;
    }
    m_flushTimer->stop();
    m_queued.clear();
    m_inFlightStamps.clear();
    m_inFlight.clear();
    m_failed.clear();
    m_queue.clear();
    ++m_revision;
    emit revisionChanged();
}

void IconCache::ensureClearThemes()
{
    if (m_clearProcess || m_helper.isEmpty())
        return;

    auto *process = new QProcess(this);
    m_clearProcess = process;
    process->setProcessChannelMode(QProcess::SeparateChannels);
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        if (m_clearProcess == process)
            m_clearProcess = nullptr;
        process->deleteLater();
    });
    connect(process, &QProcess::finished, this, [this, process](int, QProcess::ExitStatus) {
        const QByteArray out = process->readAllStandardOutput();
        if (m_clearProcess == process)
            m_clearProcess = nullptr;
        process->deleteLater();
        if (out.contains("synced "))
            emit clearThemesSynced();
    });
    process->start(m_helper, {QStringLiteral("--ensure-clear")});
}

QString IconCache::url(const QString &name, int px)
{
    if (name.isEmpty() || px <= 0)
        return QString();

    const int size = qBound(1, px, 1024);
    const QString png = ThemeIconCache::pngPath(m_theme, size, name);
    const QString meta = ThemeIconCache::metaPath(m_theme, size, name);
    if (ThemeIconCache::fresh(png, meta, m_theme, name, size)) {
        m_failed.remove(requestKey(name, size));
        return QUrl::fromLocalFile(png).toString();
    }

    queue({name, size, failureStamp(name)});
    return QString();
}

void IconCache::queue(const Request &request)
{
    const QString key = requestKey(request.name, request.px);
    if (m_queued.contains(key))
        return;
    if (const auto it = m_inFlightStamps.constFind(key);
        it != m_inFlightStamps.constEnd() && it.value() == request.stamp) {
        return;
    }
    if (const auto it = m_failed.constFind(key); it != m_failed.constEnd()) {
        if (it.value() == request.stamp)
            return;
        m_failed.erase(it);
    }
    m_queued.insert(key);
    m_queue << request;
    m_flushTimer->start();
}

void IconCache::flush()
{
    if (m_process || m_queue.isEmpty())
        return;

    if (m_helper.isEmpty()) {
        if (!m_warnedMissingHelper) {
            qWarning("LerpFiles.IconCache: lerp-icon-cache helper not found; icons stay on image://icon");
            m_warnedMissingHelper = true;
        }
        for (const Request &request : std::as_const(m_queue))
            m_failed.insert(requestKey(request.name, request.px), request.stamp);
        m_queue.clear();
        m_queued.clear();
        return;
    }

    QStringList arguments{QStringLiteral("--theme"), m_theme};
    m_inFlight = m_queue;
    m_inFlightStamps.clear();
    for (const Request &request : std::as_const(m_inFlight)) {
        m_inFlightStamps.insert(requestKey(request.name, request.px), request.stamp);
        arguments << QStringLiteral("--icon") << request.name << QStringLiteral("--px") << QString::number(request.px);
    }
    m_queue.clear();
    m_queued.clear();

    auto *process = new QProcess(this);
    m_process = process;
    process->setProcessChannelMode(QProcess::SeparateChannels);
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        qWarning("LerpFiles.IconCache: cannot start %s", qPrintable(m_helper));
        if (m_process == process)
            helperFinished();
        process->deleteLater();
    });
    connect(process, &QProcess::finished, this, [this, process](int, QProcess::ExitStatus) {
        if (m_process == process)
            helperFinished();
        process->deleteLater();
    });
    process->start(m_helper, arguments);
}

void IconCache::helperFinished()
{
    m_process = nullptr;
    // Only record keys that actually failed to produce a fresh cache entry; successful entries
    // stay eligible to re-render whenever an app rewrites its source icon on disk.
    for (const Request &request : std::as_const(m_inFlight)) {
        const QString key = requestKey(request.name, request.px);
        const QString png = ThemeIconCache::pngPath(m_theme, request.px, request.name);
        const QString meta = ThemeIconCache::metaPath(m_theme, request.px, request.name);
        if (ThemeIconCache::fresh(png, meta, m_theme, request.name, request.px))
            m_failed.remove(key);
        else
            m_failed.insert(key, request.stamp);
    }
    m_inFlight.clear();
    m_inFlightStamps.clear();
    ++m_revision;
    emit revisionChanged();
    if (!m_queue.isEmpty())
        m_flushTimer->start();
}

QString IconCache::findHelper()
{
    const QString fromEnv = qEnvironmentVariable("LERP_ICON_CACHE_BIN");
    if (!fromEnv.isEmpty() && QFileInfo(fromEnv).isExecutable())
        return fromEnv;

    const QStringList importPaths =
        qEnvironmentVariable("QML_IMPORT_PATH").split(QLatin1Char(':'), Qt::SkipEmptyParts);
    for (const QString &dir : importPaths) {
        for (const QString &rel : {
                 QStringLiteral("/Lerp/Files/lerp-icon-cache"),
                 QStringLiteral("/LerpFiles/lerp-icon-cache"),
             }) {
            const QString candidate = dir + rel;
            if (QFileInfo(candidate).isExecutable())
                return candidate;
        }
    }

    const QString dataHome = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    for (const QString &candidate : {
             dataHome + QStringLiteral("/lerp/qml/Lerp/Files/lerp-icon-cache"),
             dataHome + QStringLiteral("/lerp/bin/lerp-icon-cache"),
         }) {
        if (QFileInfo(candidate).isExecutable())
            return candidate;
    }

    return QStandardPaths::findExecutable(QStringLiteral("lerp-icon-cache"));
}
