// Isolated, async one-way legacy toolkit projection helper (`lerp-sync-toolkits`).
// Links ONLY Qt6::Core + dl (lazy dlopen("libgio-2.0.so.0")).
// Runs outside lerp-settingsd so blocking dconf/g_settings_sync() or broken distro
// GSettings schemas (SIGTRAP) can never stall or crash the settings daemon.

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <cstdio>

#include <cerrno>
#include <climits>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

bool readBoundedFile(const QString &path, qint64 maxBytes, QByteArray *out, QString *errOut)
{
    const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        if (errOut)
            *errOut = QString::fromLocal8Bit(std::strerror(errno));
        return false;
    }
    struct stat st{};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > maxBytes) {
        ::close(fd);
        if (errOut)
            *errOut = QStringLiteral("not a bounded regular file");
        return false;
    }
    QByteArray buf;
    buf.reserve(static_cast<qsizetype>(st.st_size));
    char chunk[8192];
    while (true) {
        const ssize_t n = ::read(fd, chunk, sizeof(chunk));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            ::close(fd);
            if (errOut)
                *errOut = QString::fromLocal8Bit(std::strerror(errno));
            return false;
        }
        if (n == 0)
            break;
        if (buf.size() + n > maxBytes) {
            ::close(fd);
            if (errOut)
                *errOut = QStringLiteral("file exceeds size limit");
            return false;
        }
        buf.append(chunk, static_cast<qsizetype>(n));
    }
    ::close(fd);
    if (out)
        *out = std::move(buf);
    return true;
}

QString xdgConfigHome()
{
    const QString env = qEnvironmentVariable("XDG_CONFIG_HOME").trimmed();
    return env.isEmpty() ? (QDir::homePath() + QStringLiteral("/.config")) : env;
}

// Symlink-preserving atomic text file writer (respects GNU Stow / NixOS symlinks).
// If hadBeforeStat is true, aborts without overwriting if the file changed concurrently.
bool writeTextAtomicSafe(const QString &filePath, const QByteArray &content,
                         bool hadBeforeStat = false, const struct stat *beforeSt = nullptr)
{
    QString writeTarget = filePath;
    const QByteArray origEnc = QFile::encodeName(filePath);
    struct stat lst;
    if (::lstat(origEnc.constData(), &lst) == 0 && S_ISLNK(lst.st_mode)) {
        char buf[PATH_MAX];
        if (::realpath(origEnc.constData(), buf) == nullptr)
            return false;
        writeTarget = QFile::decodeName(buf);
        const QByteArray dirEnc = QFile::encodeName(QFileInfo(writeTarget).absolutePath());
        const QByteArray tgtEnc = QFile::encodeName(writeTarget);
        if (::access(dirEnc.constData(), W_OK | X_OK) != 0
            || (QFileInfo::exists(writeTarget) && ::access(tgtEnc.constData(), W_OK) != 0)) {
            return false;
        }
    }

    const QString dir = QFileInfo(writeTarget).absolutePath();
    if (!QDir().mkpath(dir))
        return false;

    // Preserve existing file mode if target already exists; default to 0644 for new files.
    mode_t targetMode = 0644;
    const QByteArray tgtEnc = QFile::encodeName(writeTarget);
    struct stat existingSt;
    const bool nowExists = (::stat(tgtEnc.constData(), &existingSt) == 0);
    if (nowExists && S_ISREG(existingSt.st_mode))
        targetMode = existingSt.st_mode & 0777;
    if (hadBeforeStat && beforeSt && nowExists) {
        if (existingSt.st_dev != beforeSt->st_dev || existingSt.st_ino != beforeSt->st_ino
            || existingSt.st_size != beforeSt->st_size
            || existingSt.st_mtim.tv_sec != beforeSt->st_mtim.tv_sec
            || existingSt.st_mtim.tv_nsec != beforeSt->st_mtim.tv_nsec) {
            std::fprintf(stderr, "lerp-sync-toolkits: skipping %s (modified concurrently)\n",
                         tgtEnc.constData());
            return false;
        }
    }

    const QString tmp = QStringLiteral("%1/.%2.tmp.%3")
                            .arg(dir, QFileInfo(writeTarget).fileName())
                            .arg(static_cast<qulonglong>(::getpid()));
    const QByteArray tmpEnc = QFile::encodeName(tmp);

    int fd = ::open(tmpEnc.constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, targetMode);
    if (fd < 0)
        return false;

    qsizetype written = 0;
    while (written < content.size()) {
        ssize_t n = ::write(fd, content.constData() + written,
                            static_cast<size_t>(content.size() - written));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            ::close(fd);
            ::unlink(tmpEnc.constData());
            return false;
        }
        written += static_cast<qsizetype>(n);
    }
    if (::fchmod(fd, targetMode) != 0 || ::fsync(fd) != 0) {
        ::close(fd);
        ::unlink(tmpEnc.constData());
        return false;
    }
    if (::close(fd) != 0) {
        ::unlink(tmpEnc.constData());
        return false;
    }

    if (::rename(tmpEnc.constData(), tgtEnc.constData()) != 0) {
        ::unlink(tmpEnc.constData());
        return false;
    }
    return true;
}

void updateIniSectionKeys(const QString &filePath, const QString &sectionHeader,
                          const QList<QPair<QString, QString>> &updates)
{
    QByteArray existing;
    const QByteArray enc = QFile::encodeName(filePath);
    struct stat lst;
    struct stat beforeSt{};
    const bool exists = (::lstat(enc.constData(), &lst) == 0);
    const bool hasBeforeStat = (::stat(enc.constData(), &beforeSt) == 0);
    if (exists) {
        QString readErr;
        if (!readBoundedFile(filePath, 256 * 1024, &existing, &readErr)) {
            std::fprintf(stderr, "lerp-sync-toolkits: refusing to overwrite unreadable/oversized %s: %s\n",
                         enc.constData(), readErr.toUtf8().constData());
            return;
        }
    }
    QStringList lines = existing.isEmpty()
                            ? QStringList{}
                            : QString::fromUtf8(existing).split(QLatin1Char('\n'));
    if (!lines.isEmpty() && lines.last().isEmpty())
        lines.removeLast();

    int secStart = -1;
    int secEnd = lines.size();
    for (int i = 0; i < lines.size(); ++i) {
        const QString trimmed = lines.at(i).trimmed();
        if (trimmed == sectionHeader) {
            secStart = i;
        } else if (secStart >= 0 && trimmed.startsWith(QLatin1Char('['))
                   && trimmed.endsWith(QLatin1Char(']'))) {
            secEnd = i;
            break;
        }
    }

    if (secStart < 0) {
        if (!lines.isEmpty() && !lines.last().trimmed().isEmpty())
            lines.append(QString());
        secStart = lines.size();
        lines.append(sectionHeader);
        secEnd = lines.size();
    }

    for (const auto &kv : updates) {
        bool replaced = false;
        for (int i = secStart + 1; i < secEnd; ++i) {
            const QString t = lines.at(i).trimmed();
            if (t.startsWith(kv.first + QLatin1Char('='))
                || t.startsWith(kv.first + QLatin1String(" ="))) {
                lines[i] = kv.first + QLatin1Char('=') + kv.second;
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            lines.insert(secEnd, kv.first + QLatin1Char('=') + kv.second);
            ++secEnd;
        }
    }

    const QByteArray out = (lines.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8();
    if (out != existing) {
        if (!writeTextAtomicSafe(filePath, out, hasBeforeStat, &beforeSt)) {
            std::fprintf(stderr, "lerp-sync-toolkits: failed to write %s\n", enc.constData());
        }
    }
}

void syncGtkAndQt(const QJsonObject &snap)
{
    const QString cfg = xdgConfigHome();
    const bool dark = snap.value(QStringLiteral("dark")).toBool(true);
    const QString fontSans =
        snap.value(QStringLiteral("fontSans")).toString(QStringLiteral("Inter")).trimmed();
    const QString fontSerif =
        snap.value(QStringLiteral("fontSerif")).toString(QStringLiteral("Noto Serif")).trimmed();
    const QString fontMono =
        snap.value(QStringLiteral("fontMono")).toString(QStringLiteral("JetBrains Mono")).trimmed();
    const QString iconTheme = snap.value(QStringLiteral("iconTheme")).toString().trimmed();
    const QString cursorTheme = snap.value(QStringLiteral("cursorTheme")).toString().trimmed();
    const int cursorSize = snap.value(QStringLiteral("cursorSize")).toInt(24);
    const bool reduceMotion = snap.value(QStringLiteral("reduceMotion")).toBool(false);

    QList<QPair<QString, QString>> gtkKeys = {
        {QStringLiteral("gtk-application-prefer-dark-theme"), dark ? QStringLiteral("1") : QStringLiteral("0")},
        {QStringLiteral("gtk-enable-animations"), reduceMotion ? QStringLiteral("false") : QStringLiteral("true")},
    };
    if (!fontSans.isEmpty())
        gtkKeys.append({QStringLiteral("gtk-font-name"), fontSans + QStringLiteral(" 10")});
    if (!iconTheme.isEmpty())
        gtkKeys.append({QStringLiteral("gtk-icon-theme-name"), iconTheme});
    if (!cursorTheme.isEmpty())
        gtkKeys.append({QStringLiteral("gtk-cursor-theme-name"), cursorTheme});
    if (cursorSize >= 16 && cursorSize <= 96)
        gtkKeys.append({QStringLiteral("gtk-cursor-theme-size"), QString::number(cursorSize)});

    updateIniSectionKeys(cfg + QStringLiteral("/gtk-3.0/settings.ini"),
                         QStringLiteral("[Settings]"), gtkKeys);
    updateIniSectionKeys(cfg + QStringLiteral("/gtk-4.0/settings.ini"),
                         QStringLiteral("[Settings]"), gtkKeys);

    // Fontconfig user alias file.
    if (!fontSans.isEmpty() || !fontSerif.isEmpty() || !fontMono.isEmpty()) {
        auto xmlEscape = [](QString s) {
            return s.replace(QLatin1Char('&'), QLatin1String("&amp;"))
                .replace(QLatin1Char('<'), QLatin1String("&lt;"))
                .replace(QLatin1Char('>'), QLatin1String("&gt;"));
        };
        QString fc = QStringLiteral("<?xml version=\"1.0\"?>\n<!DOCTYPE fontconfig SYSTEM \"fonts.dtd\">\n<fontconfig>\n");
        if (!fontSans.isEmpty()) {
            fc += QStringLiteral("  <alias><family>sans-serif</family><prefer><family>%1</family></prefer></alias>\n")
                      .arg(xmlEscape(fontSans));
        }
        if (!fontSerif.isEmpty()) {
            fc += QStringLiteral("  <alias><family>serif</family><prefer><family>%1</family></prefer></alias>\n")
                      .arg(xmlEscape(fontSerif));
        }
        if (!fontMono.isEmpty()) {
            fc += QStringLiteral("  <alias><family>monospace</family><prefer><family>%1</family></prefer></alias>\n")
                      .arg(xmlEscape(fontMono));
        }
        fc += QStringLiteral("</fontconfig>\n");
        (void)writeTextAtomicSafe(cfg + QStringLiteral("/fontconfig/conf.d/56-lerp-fonts.conf"),
                                  fc.toUtf8());
    }

    // Qt6ct / Qt5ct icon + font projection.
    QList<QPair<QString, QString>> qtAppearance;
    if (!iconTheme.isEmpty())
        qtAppearance.append({QStringLiteral("icon_theme"), iconTheme});
    if (!qtAppearance.isEmpty()) {
        updateIniSectionKeys(cfg + QStringLiteral("/qt6ct/qt6ct.conf"),
                             QStringLiteral("[Appearance]"), qtAppearance);
        updateIniSectionKeys(cfg + QStringLiteral("/qt5ct/qt5ct.conf"),
                             QStringLiteral("[Appearance]"), qtAppearance);
    }

    // Default X11/Wayland cursor index.theme.
    if (!cursorTheme.isEmpty()) {
        const QString idx = QDir::homePath() + QStringLiteral("/.icons/default/index.theme");
        updateIniSectionKeys(idx, QStringLiteral("[Icon Theme]"),
                             {{QStringLiteral("Inherits"), cursorTheme}});
    }
}

void syncGSettingsDlopen(const QJsonObject &snap)
{
    void *handle = ::dlopen("libgio-2.0.so.0", RTLD_LAZY | RTLD_LOCAL);
    if (!handle)
        return;

    using SchemaSourceDefaultFn = void *(*)();
    using SchemaLookupFn = void *(*)(void *, const char *, int);
    using SchemaHasKeyFn = int (*)(void *, const char *);
    using SchemaUnrefFn = void (*)(void *);
    using SettingsNewFullFn = void *(*)(void *, void *, const char *);
    using SetStringFn = int (*)(void *, const char *, const char *);
    using SetIntFn = int (*)(void *, const char *, int);
    using SetBoolFn = int (*)(void *, const char *, int);
    using SyncFn = void (*)();
    using UnrefFn = void (*)(void *);

    auto getDefault = reinterpret_cast<SchemaSourceDefaultFn>(
        ::dlsym(handle, "g_settings_schema_source_get_default"));
    auto lookup = reinterpret_cast<SchemaLookupFn>(
        ::dlsym(handle, "g_settings_schema_source_lookup"));
    auto hasKey = reinterpret_cast<SchemaHasKeyFn>(
        ::dlsym(handle, "g_settings_schema_has_key"));
    auto schemaUnref = reinterpret_cast<SchemaUnrefFn>(
        ::dlsym(handle, "g_settings_schema_unref"));
    auto newFull = reinterpret_cast<SettingsNewFullFn>(
        ::dlsym(handle, "g_settings_new_full"));
    auto setStr = reinterpret_cast<SetStringFn>(::dlsym(handle, "g_settings_set_string"));
    auto setInt = reinterpret_cast<SetIntFn>(::dlsym(handle, "g_settings_set_int"));
    auto setBool = reinterpret_cast<SetBoolFn>(::dlsym(handle, "g_settings_set_boolean"));
    auto syncAll = reinterpret_cast<SyncFn>(::dlsym(handle, "g_settings_sync"));
    auto objUnref = reinterpret_cast<UnrefFn>(::dlsym(handle, "g_object_unref"));

    if (!getDefault || !lookup || !hasKey || !schemaUnref || !newFull
        || !setStr || !setInt || !setBool || !syncAll || !objUnref) {
        ::dlclose(handle);
        return;
    }

    void *source = getDefault();
    if (!source) {
        ::dlclose(handle);
        return;
    }

    const bool dark = snap.value(QStringLiteral("dark")).toBool(true);
    const QString fontSans = snap.value(QStringLiteral("fontSans")).toString().trimmed();
    const QString fontMono = snap.value(QStringLiteral("fontMono")).toString().trimmed();
    const QString iconTheme = snap.value(QStringLiteral("iconTheme")).toString().trimmed();
    const QString cursorTheme = snap.value(QStringLiteral("cursorTheme")).toString().trimmed();
    const int cursorSize = snap.value(QStringLiteral("cursorSize")).toInt(24);
    const bool reduceMotion = snap.value(QStringLiteral("reduceMotion")).toBool(false);
    const bool highContrast = snap.value(QStringLiteral("highContrast")).toBool(false);

    if (void *ifaceSchema = lookup(source, "org.gnome.desktop.interface", 1)) {
        if (void *settings = newFull(ifaceSchema, nullptr, nullptr)) {
            if (hasKey(ifaceSchema, "color-scheme"))
                setStr(settings, "color-scheme", dark ? "prefer-dark" : "prefer-light");
            if (hasKey(ifaceSchema, "enable-animations"))
                setBool(settings, "enable-animations", reduceMotion ? 0 : 1);
            if (!fontSans.isEmpty() && hasKey(ifaceSchema, "font-name"))
                setStr(settings, "font-name", (fontSans + QStringLiteral(" 10")).toUtf8().constData());
            if (!fontMono.isEmpty() && hasKey(ifaceSchema, "monospace-font-name"))
                setStr(settings, "monospace-font-name", (fontMono + QStringLiteral(" 10")).toUtf8().constData());
            if (!iconTheme.isEmpty() && hasKey(ifaceSchema, "icon-theme"))
                setStr(settings, "icon-theme", iconTheme.toUtf8().constData());
            if (!cursorTheme.isEmpty() && hasKey(ifaceSchema, "cursor-theme"))
                setStr(settings, "cursor-theme", cursorTheme.toUtf8().constData());
            if (cursorSize >= 16 && cursorSize <= 96 && hasKey(ifaceSchema, "cursor-size"))
                setInt(settings, "cursor-size", cursorSize);
            objUnref(settings);
        }
        schemaUnref(ifaceSchema);
    }

    if (void *a11ySchema = lookup(source, "org.gnome.desktop.a11y.interface", 1)) {
        if (void *settings = newFull(a11ySchema, nullptr, nullptr)) {
            if (hasKey(a11ySchema, "high-contrast"))
                setBool(settings, "high-contrast", highContrast ? 1 : 0);
            objUnref(settings);
        }
        schemaUnref(a11ySchema);
    }

    syncAll();
    ::dlclose(handle);
}

void syncSessionEnv(const QJsonObject &snap)
{
    QStringList envPairs;
    const QString cursorTheme = snap.value(QStringLiteral("cursorTheme")).toString().trimmed();
    const int cursorSize = snap.value(QStringLiteral("cursorSize")).toInt(24);
    const QString iconTheme = snap.value(QStringLiteral("iconTheme")).toString().trimmed();

    if (!cursorTheme.isEmpty()) {
        envPairs << (QStringLiteral("XCURSOR_THEME=") + cursorTheme)
                 << (QStringLiteral("HYPRCURSOR_THEME=") + cursorTheme);
    }
    if (cursorSize >= 16 && cursorSize <= 96) {
        const QString szStr = QString::number(cursorSize);
        envPairs << (QStringLiteral("XCURSOR_SIZE=") + szStr)
                 << (QStringLiteral("HYPRCURSOR_SIZE=") + szStr);
    }
    if (!iconTheme.isEmpty())
        envPairs << (QStringLiteral("QS_ICON_THEME=") + iconTheme);

    if (envPairs.isEmpty())
        return;

    QStringList sysArgs = {QStringLiteral("--user"), QStringLiteral("set-environment")};
    sysArgs.append(envPairs);
    QProcess::execute(QStringLiteral("systemctl"), sysArgs);
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    QJsonObject snap;
    bool readStdin = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--stdin") == 0)
            readStdin = true;
    }

    if (readStdin) {
        QFile in;
        if (in.open(stdin, QIODevice::ReadOnly)) {
            const QJsonDocument doc = QJsonDocument::fromJson(in.read(256 * 1024));
            if (doc.isObject())
                snap = doc.object();
        }
    } else {
        QByteArray raw;
        QString err;
        if (readBoundedFile(xdgConfigHome() + QStringLiteral("/lerp/config.json"),
                            4 * 1024 * 1024, &raw, &err)) {
            const QJsonDocument parsed = QJsonDocument::fromJson(raw);
            if (parsed.isObject()) {
                const QJsonObject a = parsed.object().value(QStringLiteral("appearance")).toObject();
                snap.insert(QStringLiteral("dark"), a.value(QStringLiteral("darkMode")).toBool(true));
                snap.insert(QStringLiteral("fontSans"), a.value(QStringLiteral("fontFamily")).toString());
                snap.insert(QStringLiteral("fontSerif"), a.value(QStringLiteral("serifFontFamily")).toString());
                snap.insert(QStringLiteral("fontMono"), a.value(QStringLiteral("monoFontFamily")).toString());
                snap.insert(QStringLiteral("iconTheme"), a.value(QStringLiteral("iconTheme")).toString());
                snap.insert(QStringLiteral("cursorTheme"), a.value(QStringLiteral("cursorTheme")).toString());
                snap.insert(QStringLiteral("cursorSize"), a.value(QStringLiteral("cursorSize")).toInt(24));
                snap.insert(QStringLiteral("reduceMotion"), a.value(QStringLiteral("reduceMotion")).toBool(false));
                snap.insert(QStringLiteral("highContrast"), a.value(QStringLiteral("highContrast")).toBool(false));
            }
        }
    }

    if (snap.isEmpty())
        return 0;

    syncGtkAndQt(snap);
    syncGSettingsDlopen(snap);
    syncSessionEnv(snap);
    return 0;
}
