#pragma once

#include <QHash>
#include <QPair>
#include <QString>
#include <QStringList>

namespace ThemeIconCache {

// Quickshell sets QIcon::themeName() from QS_ICON_THEME; standalone helpers fall back to env.
QString currentTheme();
QStringList themeSearchPaths();
bool themeExists(const QString &theme);
QString resolveVariant(const QString &theme, bool dark);
QString resolveStyle(const QString &theme, const QString &style, bool dark);

// Layout: <XDG_CACHE_HOME>/lerp/icons/<theme>/<px>/<name>.{png,json}
QString cacheRoot();
QString themeDir(const QString &theme);
QString pngPath(const QString &theme, int px, const QString &name);
QString metaPath(const QString &theme, int px, const QString &name);

struct SourceInfo
{
    QString path;
    qint64 mtime = 0; // msecs since epoch
    QString indexPath;
    qint64 indexMtime = 0;
};

// Single recursive scan of the theme chain: icon name -> newest source file.
class ThemeIndex
{
public:
    explicit ThemeIndex(const QString &theme);
    SourceInfo source(const QString &name) const;

private:
    QString m_indexPath;
    qint64 m_indexMtime = 0;
    QHash<QString, QPair<QString, qint64>> m_sources;
};

bool render(const QString &theme, const QString &name, int px, const QString &png, const QString &meta,
            QString *error = nullptr, const ThemeIndex *index = nullptr);

// Validates the cached PNG and sidecar mtimes without loading QIcon.
bool fresh(const QString &png, const QString &meta, const QString &theme, const QString &name, int px);

} // namespace ThemeIconCache
