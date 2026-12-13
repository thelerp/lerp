#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <QtQml/qqmlregistration.h>

#include <memory>

class ThumbnailService;

// LerpFiles.PathInfo: what a file manager knows about a path, natively.
//
//   info(path)             -> { path, kind: "d"|"f"|"x", mime, icon, genericIcon, thumb }
//   stat(path)             -> { size, birth, mod, perms, owner, extra, link, ready }
//   listStack(dir, limit)  -> [{ name, path, isDir, isImage }, ...]
//   scanDesktopEntries(dirs, options) -> [{ path, id, name, exec, icon, flatpak, mimeType }, ...]
//   writeSolidColorPng(hex) -> cached 64x64 solid-colour PNG path, or "" on error
//   recentFiles(limit, xbelPath) -> [{ t, kind: "d"|"f", path }, ...]
//   sampleImageTone(imagePath, yFraction, heightFraction) -> { valid, luma, value, spread, tone }
//   ensureDir(path, mode)  -> creates directory hierarchy and enforces permissions
//   findExecutable(name, preferredDir) -> resolves executable in preferredDir, PATH, or system bin dirs
//   requestThumbnail(path) -> thumbnailReady(path, thumb) once a preview exists
//
// Follows the freedesktop Thumbnail Managing Standard the way GIO/Nautilus do:
// the shared cache ($XDG_CACHE_HOME/thumbnails/<size>/md5(uri).png) is valid only
// when its Thumb::MTime matches the file, and missing previews are made by the
// system thumbnailers ($XDG_DATA_DIRS/thumbnailers/*.thumbnailer) and saved back
// into the shared "large" cache with Thumb::URI / Thumb::MTime, so the file
// manager reuses them too. MIME types and icons come from shared-mime-info.
class PathInfo : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit PathInfo(QObject *parent = nullptr);
    ~PathInfo() override;

    Q_INVOKABLE QVariantMap info(const QString &path) const;
    Q_INVOKABLE QVariantMap stat(const QString &path) const;
    Q_INVOKABLE QVariantList listStack(const QString &dirPath, int limit = 12) const;
    Q_INVOKABLE QVariantList scanDesktopEntries(const QStringList &dirs = {},
                                                const QVariantMap &options = {}) const;
    Q_INVOKABLE QString writeSolidColorPng(const QString &hex) const;
    Q_INVOKABLE QVariantList recentFiles(int limit = 40, const QString &xbelPath = QString()) const;
    Q_INVOKABLE QVariantMap sampleImageTone(const QString &imagePath,
                                            double yFraction = 0.0,
                                            double heightFraction = 0.08) const;
    Q_INVOKABLE bool ensureDir(const QString &path, int mode = 0700) const;
    Q_INVOKABLE QString findExecutable(const QString &name,
                                       const QString &preferredDir = QString()) const;
    Q_INVOKABLE void requestThumbnail(const QString &path);

signals:
    void thumbnailReady(const QString &path, const QString &thumb);
    void thumbnailFailed(const QString &path);

private:
    std::unique_ptr<ThumbnailService> m_thumbnails;

};
