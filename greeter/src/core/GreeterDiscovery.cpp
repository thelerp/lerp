#include "GreeterDiscovery.hpp"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QSysInfo>

#include <pwd.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>

namespace lerp::greeter {

namespace {

const QSet<QString>& fieldCodes() {
  static const QSet<QString> kCodes = {
      QStringLiteral("%f"), QStringLiteral("%F"), QStringLiteral("%u"), QStringLiteral("%U"),
      QStringLiteral("%d"), QStringLiteral("%D"), QStringLiteral("%n"), QStringLiteral("%N"),
      QStringLiteral("%i"), QStringLiteral("%c"), QStringLiteral("%k"), QStringLiteral("%v"),
      QStringLiteral("%m"),
  };
  return kCodes;
}

int sessionPriorityRank(const QString& id) {
  const QString k = id.toLower();
  if (k == QStringLiteral("lerp") || k == QStringLiteral("hyprlerp")) return 0;
  if (k == QStringLiteral("lerp-session")) return 1;
  if (k == QStringLiteral("hyprland") || k == QStringLiteral("hyprland-uwsm")) return 2;
  return 10;
}

QString sanitizeKbCode(const QString& code) {
  QString out;
  const QString low = code.trimmed().toLower();
  out.reserve(low.size());
  for (const QChar ch : low) {
    if ((ch >= u'a' && ch <= u'z') || (ch >= u'0' && ch <= u'9') || ch == u'_') {
      out.append(ch);
    }
  }
  return out;
}

QString sanitizeKbVariant(const QString& variant) {
  QString out;
  const QString trimmed = variant.trimmed();
  out.reserve(trimmed.size());
  for (const QChar ch : trimmed) {
    if ((ch >= u'a' && ch <= u'z') || (ch >= u'A' && ch <= u'Z') ||
        (ch >= u'0' && ch <= u'9') || ch == u'_' || ch == u'-') {
      out.append(ch);
    }
  }
  return out;
}

QByteArray readAllBytes(const QString& path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) return {};
  return f.readAll();
}

bool executableExists(const QString& prog) {
  if (prog.isEmpty()) return false;
  if (prog.startsWith(u'/')) {
    const QFileInfo fi(prog);
    return fi.exists() && fi.isFile() && fi.isExecutable();
  }
  return !QStandardPaths::findExecutable(prog).isEmpty();
}

bool desktopEntryExecutableOk(const SessionEntry& entry) {
  if (!entry.tryExec.isEmpty()) {
    return executableExists(entry.tryExec);
  }
  if (entry.command.isEmpty()) return false;
  return executableExists(entry.command.first());
}

QString readPasswdViaNss() {
  QString out;
  setpwent();
  while (const struct passwd* pw = getpwent()) {
    if (!pw->pw_name) continue;
    out += QString::fromLocal8Bit(pw->pw_name) + QStringLiteral(":x:") +
           QString::number(pw->pw_uid) + QLatin1Char(':') +
           QString::number(pw->pw_gid) + QLatin1Char(':') +
           QString::fromLocal8Bit(pw->pw_gecos ? pw->pw_gecos : "") + QLatin1Char(':') +
           QString::fromLocal8Bit(pw->pw_dir ? pw->pw_dir : "") + QLatin1Char(':') +
           QString::fromLocal8Bit(pw->pw_shell ? pw->pw_shell : "") + QLatin1Char('\n');
  }
  endpwent();
  if (!out.isEmpty()) return out;
  return QString::fromUtf8(readAllBytes(QStringLiteral("/etc/passwd")));
}

QString findFirstReadableFile(const QString& dirPath, const QStringList& names) {
  const QDir dir(dirPath);
  for (const QString& name : names) {
    const QFileInfo fi(dir.filePath(name));
    if (fi.exists() && fi.isFile() && fi.isReadable()) {
      return fi.absoluteFilePath();
    }
  }
  return {};
}

QString findCachedAsset(const QString& userDir, const QString& baseName) {
  const QDir dir(userDir);
  if (!dir.exists()) return {};
  const QFileInfo exact(dir.filePath(baseName));
  if (exact.exists() && exact.isFile() && exact.isReadable()) {
    return exact.absoluteFilePath();
  }
  const QStringList matches = dir.entryList({baseName + QStringLiteral(".*")}, QDir::Files | QDir::Readable, QDir::Name);
  if (!matches.isEmpty()) {
    return dir.filePath(matches.first());
  }
  return {};
}

QMap<QString, QString> discoverAccountsSessions() {
  QMap<QString, QString> out;
  const QDir dir(QStringLiteral("/var/lib/AccountsService/users"));
  if (!dir.exists()) return out;
  for (const QFileInfo& fi : dir.entryInfoList(QDir::Files | QDir::Readable)) {
    const QString text = QString::fromUtf8(readAllBytes(fi.absoluteFilePath()));
    for (const QString& rawLine : text.split(u'\n')) {
      const QString line = rawLine.trimmed();
      if (line.startsWith(QStringLiteral("Session="))) {
        const QString val = line.mid(8).trimmed();
        if (!val.isEmpty()) {
          out.insert(fi.fileName(), val);
          break;
        }
      } else if (line.startsWith(QStringLiteral("XSession="))) {
        const QString val = line.mid(9).trimmed();
        if (!val.isEmpty()) {
          out.insert(fi.fileName(), val);
          break;
        }
      }
    }
  }
  return out;
}

std::vector<SessionEntry> scanSessions(const DiscoveryPaths& paths, bool hasStartx) {
  std::vector<SessionEntry> collected;
  const std::vector<std::pair<QString, QString>> dirs = {
      {QStringLiteral("wayland"), paths.waylandSessionsDir},
      {QStringLiteral("wayland"), QStringLiteral("/usr/local/share/wayland-sessions")},
      {QStringLiteral("x11"), paths.xSessionsDir},
      {QStringLiteral("x11"), QStringLiteral("/usr/local/share/xsessions")},
  };

  for (const auto& [type, dirPath] : dirs) {
    if (type == QStringLiteral("x11") && !hasStartx) continue;
    const QDir dir(dirPath);
    if (!dir.exists()) continue;
    const QFileInfoList files = dir.entryInfoList({QStringLiteral("*.desktop")}, QDir::Files | QDir::Readable, QDir::Name);
    for (const QFileInfo& fi : files) {
      const QString content = QString::fromUtf8(readAllBytes(fi.absoluteFilePath()));
      auto parsed = parseDesktopEntry(content, fi.absoluteFilePath(), type);
      if (parsed.has_value() && desktopEntryExecutableOk(*parsed)) {
        collected.push_back(std::move(*parsed));
      }
    }
  }
  return sortSessions(collected);
}

KeyboardDiscovery discoverKeyboard() {
  KeyboardDiscovery kd;
  QString layoutCsv;
  QString variantCsv;

  if (!qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE")) {
    QProcess proc;
    proc.start(QStringLiteral("hyprctl"), {QStringLiteral("devices"), QStringLiteral("-j")});
    if (proc.waitForFinished(400) && proc.exitCode() == 0) {
      QJsonParseError err{};
      const QJsonDocument doc = QJsonDocument::fromJson(proc.readAllStandardOutput(), &err);
      if (err.error == QJsonParseError::NoError && doc.isObject()) {
        const QJsonArray kbs = doc.object().value(QStringLiteral("keyboards")).toArray();
        QJsonObject chosen;
        for (const QJsonValue& v : kbs) {
          if (!v.isObject()) continue;
          const QJsonObject obj = v.toObject();
          if (chosen.isEmpty()) chosen = obj;
          if (obj.value(QStringLiteral("main")).toBool(false)) {
            chosen = obj;
            break;
          }
        }
        if (!chosen.isEmpty()) {
          kd.activeName = chosen.value(QStringLiteral("active_keymap")).toString().trimmed();
          layoutCsv = chosen.value(QStringLiteral("layout")).toString().trimmed();
          variantCsv = chosen.value(QStringLiteral("variant")).toString().trimmed();
          kd.capsLock = chosen.value(QStringLiteral("capsLock")).toBool(false);
        }
      }
    }
  }

  if (layoutCsv.isEmpty()) {
    const QString xkbConf = QString::fromUtf8(readAllBytes(QStringLiteral("/etc/X11/xorg.conf.d/00-keyboard.conf")));
    if (!xkbConf.isEmpty()) {
      static const QRegularExpression kLayRe(QStringLiteral(R"re(Option\s+"XkbLayout"\s+"([^"]+)")re"));
      static const QRegularExpression kVarRe(QStringLiteral(R"re(Option\s+"XkbVariant"\s+"([^"]+)")re"));
      if (const auto m = kLayRe.match(xkbConf); m.hasMatch()) layoutCsv = m.captured(1);
      if (const auto m = kVarRe.match(xkbConf); m.hasMatch()) variantCsv = m.captured(1);
    }
  }

  if (layoutCsv.isEmpty()) {
    const QString vcConf = QString::fromUtf8(readAllBytes(QStringLiteral("/etc/vconsole.conf")));
    if (!vcConf.isEmpty()) {
      static const QRegularExpression kLayRe(QStringLiteral(R"re((?:^|\n)XKBLAYOUT="?([^"\r\n]+)"?)re"));
      static const QRegularExpression kVarRe(QStringLiteral(R"re((?:^|\n)XKBVARIANT="?([^"\r\n]+)"?)re"));
      if (const auto m = kLayRe.match(vcConf); m.hasMatch()) layoutCsv = m.captured(1);
      if (const auto m = kVarRe.match(vcConf); m.hasMatch()) variantCsv = m.captured(1);
    }
  }

  kd.configured = parseLayoutSpec(layoutCsv, variantCsv);
  if (kd.configured.empty()) {
    kd.configured = parseLayoutSpec(QStringLiteral("us"), {});
  }
  kd.catalog = buildLayoutCatalog(kd.configured);

  if (const auto matched = lookupLayoutByName(kd.activeName); matched.has_value()) {
    kd.activeCode = matched->code;
  } else if (!kd.configured.empty()) {
    kd.activeCode = kd.configured.front().code;
    if (kd.activeName.isEmpty()) {
      kd.activeName = kd.configured.front().label;
    }
  }

  if (!kd.capsLock) {
    kd.capsLock = readCapsLockState();
  }
  return kd;
}

QString discoverHostname() {
  const QString etcHost = QString::fromUtf8(readAllBytes(QStringLiteral("/etc/hostname"))).trimmed();
  if (!etcHost.isEmpty()) return etcHost;
  return QSysInfo::machineHostName().trimmed();
}

struct LiveUserConfig {
  QString wallpaper;
  std::optional<bool> darkMode;
  std::optional<bool> use24h;
  std::optional<ClockConfig> clockCfg;
  std::optional<bool> highContrast;
  std::optional<bool> reduceMotion;
};

LiveUserConfig readLiveUserConfig(const QString& homeDir, bool allowXdgConfigHome) {
  LiveUserConfig out;
  if (homeDir.isEmpty()) return out;

  const QString cfgHome = allowXdgConfigHome ? qEnvironmentVariable("XDG_CONFIG_HOME") : QString{};
  const QString cfgPath = !cfgHome.isEmpty()
                              ? QDir(cfgHome).filePath(QStringLiteral("lerp/config.json"))
                              : QDir(homeDir).filePath(QStringLiteral(".config/lerp/config.json"));
  const QByteArray cfgBytes = readAllBytes(cfgPath);
  if (cfgBytes.isEmpty()) return out;

  QJsonParseError err{};
  const QJsonDocument doc = QJsonDocument::fromJson(cfgBytes, &err);
  if (err.error != QJsonParseError::NoError || !doc.isObject()) return out;

  const QJsonObject root = doc.object();
  const QJsonObject bar = root.value(QStringLiteral("bar")).toObject();
  const QJsonObject app = root.value(QStringLiteral("appearance")).toObject();

  const QString wp = bar.value(QStringLiteral("wallpaperPath")).toString();
  if (isSafePath(wp) && QFileInfo(wp).isReadable()) {
    out.wallpaper = wp;
  }
  if (bar.value(QStringLiteral("darkMode")).isBool()) {
    out.darkMode = bar.value(QStringLiteral("darkMode")).toBool();
  } else if (app.value(QStringLiteral("darkMode")).isBool()) {
    out.darkMode = app.value(QStringLiteral("darkMode")).toBool();
  }
  if (bar.value(QStringLiteral("use24h")).isBool()) {
    out.use24h = bar.value(QStringLiteral("use24h")).toBool();
  }
  if (bar.value(QStringLiteral("clock")).isObject()) {
    out.clockCfg = parseClockConfig(bar.value(QStringLiteral("clock")).toObject());
  }
  if (app.value(QStringLiteral("highContrast")).isBool()) {
    out.highContrast = app.value(QStringLiteral("highContrast")).toBool();
  }
  if (app.value(QStringLiteral("reduceMotion")).isBool()) {
    out.reduceMotion = app.value(QStringLiteral("reduceMotion")).toBool();
  }
  return out;
}

QString findUserAvatar(const QString& homeDir, const QString& username) {
  if (!homeDir.isEmpty()) {
    if (QString face = findFirstReadableFile(homeDir, {QStringLiteral(".face"), QStringLiteral(".face.icon")});
        !face.isEmpty()) {
      return face;
    }
  }
  if (!username.isEmpty()) {
    const QString acctIcon = QStringLiteral("/var/lib/AccountsService/icons/") + username;
    if (QFileInfo(acctIcon).isReadable()) return acctIcon;
  }
  return {};
}

QString findAwwwWallpaper(const QString& homeDir) {
  if (homeDir.isEmpty()) return {};
  const QString cacheHome = qEnvironmentVariable("XDG_CACHE_HOME");
  const QString awwwRoot = !cacheHome.isEmpty()
                               ? QDir(cacheHome).filePath(QStringLiteral("awww"))
                               : QDir(homeDir).filePath(QStringLiteral(".cache/awww"));
  const QDir rootDir(awwwRoot);
  if (!rootDir.exists()) return {};

  QFileInfoList candidates;
  const QFileInfoList topEntries = rootDir.entryInfoList(
      QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot, QDir::Time);
  for (const QFileInfo& entry : topEntries) {
    if (entry.isDir()) {
      const QDir sub(entry.absoluteFilePath());
      candidates.append(sub.entryInfoList(QDir::Files | QDir::Readable, QDir::Time));
    } else if (entry.isFile() && entry.isReadable()) {
      candidates.append(entry);
    }
  }
  std::sort(candidates.begin(), candidates.end(), [](const QFileInfo& a, const QFileInfo& b) {
    return a.lastModified() > b.lastModified();
  });

  QString fallbackWallpaper;
  for (const QFileInfo& fi : candidates) {
    const QString parsed = parseAwwwCacheFile(readAllBytes(fi.absoluteFilePath()));
    if (parsed.isEmpty() || !QFileInfo(parsed).isReadable()) continue;
    if (fi.fileName() == QStringLiteral("FALLBACK")) {
      if (fallbackWallpaper.isEmpty()) fallbackWallpaper = parsed;
    } else {
      return parsed;
    }
  }
  return fallbackWallpaper;
}

KeyboardDiscovery makePreviewKeyboard() {
  KeyboardDiscovery kd;
  kd.configured = parseLayoutSpec(QStringLiteral("us,fr,de,ar"), {});
  kd.catalog = buildLayoutCatalog(kd.configured);
  kd.activeCode = QStringLiteral("us");
  kd.activeName = QStringLiteral("English (US)");
  kd.capsLock = false;
  return kd;
}

} // namespace

QString initialsFor(const QString& name) {
  const QString s = name.trimmed();
  if (s.isEmpty()) return QStringLiteral("?");
  static const QRegularExpression kWs(QStringLiteral("\\s+"));
  const QStringList parts = s.split(kWs, Qt::SkipEmptyParts);
  if (parts.size() >= 2) {
    return (QString(parts.first().front()) + QString(parts.last().front())).toUpper();
  }
  return s.left(2).toUpper();
}

bool isLoginShell(const QString& shell) {
  const QString s = shell.trimmed();
  if (s.isEmpty() || s == QStringLiteral("/bin/sync")) return false;
  if (s.endsWith(QStringLiteral("/nologin")) || s.endsWith(QStringLiteral("/false"))) return false;
  return s.startsWith(u'/');
}

bool isSafePath(const QString& path) {
  return path.startsWith(u'/') && !path.contains(QStringLiteral("..")) &&
         !path.contains(u'\n') && !path.contains(u'\r');
}

QString parseAwwwCacheFile(const QByteArray& raw) {
  if (raw.isEmpty()) return {};
  // awww cache entries are NUL-separated metadata ending with the absolute image path
  // (e.g. "\0crop:center\0Lanczos3\0/path/to/wallpaper.png").
  const QList<QByteArray> parts = raw.split('\0');
  for (qsizetype i = parts.size() - 1; i >= 0; --i) {
    const QString candidate = QString::fromUtf8(parts[i]).trimmed();
    if (isSafePath(candidate)) {
      return candidate;
    }
  }
  return {};
}

std::vector<UserEntry> parsePasswd(const QString& text,
                                   const QString& lastUser,
                                   int minUid,
                                   int maxUid) {
  std::vector<UserEntry> users;
  if (text.isEmpty()) return users;

  QSet<QString> seen;
  const QString cleanLast = lastUser.trimmed();

  for (const QString& rawLine : text.split(u'\n')) {
    const QString line = rawLine.trimmed();
    if (line.isEmpty() || line.startsWith(u'#')) continue;
    const QStringList cols = line.split(u':');
    if (cols.size() < 7) continue;

    const QString username = cols[0].trimmed();
    bool ok = false;
    const int uid = cols[2].toInt(&ok);
    if (!ok || username.isEmpty() || seen.contains(username)) continue;
    if (uid < minUid || uid > maxUid) continue;
    if (!isLoginShell(cols[6])) continue;

    seen.insert(username);
    const QString fullName = cols[4].section(u',', 0, 0).trimmed();
    const QString displayName = fullName.isEmpty() ? username : fullName;

    UserEntry u;
    u.username = username;
    u.uid = uid;
    u.displayName = displayName;
    u.initials = initialsFor(displayName);
    users.push_back(std::move(u));
  }

  std::sort(users.begin(), users.end(), [&](const UserEntry& a, const UserEntry& b) {
    if (!cleanLast.isEmpty()) {
      if (a.username == cleanLast && b.username != cleanLast) return true;
      if (b.username == cleanLast && a.username != cleanLast) return false;
    }
    return QString::compare(a.username, b.username, Qt::CaseInsensitive) < 0;
  });
  return users;
}

UserEntry mergeUserProfile(const UserEntry& user,
                           const QByteArray& profileJson,
                           const QString& fallbackWallpaper,
                           const QString& fallbackAvatar) {
  UserEntry out = user;

  QJsonObject prof;
  if (!profileJson.trimmed().isEmpty()) {
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(profileJson, &err);
    if (err.error == QJsonParseError::NoError && doc.isObject()) {
      prof = doc.object();
    }
  }

  if (const auto v = prof.value(QStringLiteral("displayName")); v.isString()) {
    const QString dn = v.toString().trimmed();
    if (!dn.isEmpty()) {
      out.displayName = dn;
      out.initials = initialsFor(dn);
    }
  }

  QString avatar = prof.value(QStringLiteral("avatar")).toString();
  if (avatar.isEmpty()) avatar = fallbackAvatar;
  if (isSafePath(avatar)) out.avatar = avatar;

  QString wallpaper = prof.value(QStringLiteral("wallpaper")).toString();
  if (wallpaper.isEmpty()) wallpaper = fallbackWallpaper;
  if (isSafePath(wallpaper)) out.wallpaper = wallpaper;

  const QString wallVideo = prof.value(QStringLiteral("wallpaperVideo")).toString();
  if (isSafePath(wallVideo)) out.wallpaperVideo = wallVideo;

  if (const auto v = prof.value(QStringLiteral("darkMode")); v.isBool()) {
    out.darkMode = v.toBool();
  }
  if (const auto v = prof.value(QStringLiteral("variant")); v.isString()) {
    out.variant = sanitizeVariant(v.toString());
  }
  if (const auto v = prof.value(QStringLiteral("use24h")); v.isBool()) {
    out.use24h = v.toBool();
  }
  if (const auto v = prof.value(QStringLiteral("uiLanguage")); v.isString()) {
    const QString lang = v.toString().trimmed();
    out.uiLanguage = (lang == QStringLiteral("auto")) ? QString{} : lang;
  }
  if (const auto v = prof.value(QStringLiteral("clockCfg")); v.isObject()) {
    out.clockCfg = parseClockConfig(v.toObject());
  }
  return out;
}

QStringList parseExec(const QString& line) {
  QStringList rawArgs;
  if (line.isEmpty()) return rawArgs;

  QString cur;
  bool hasToken = false;
  QChar quote;

  for (qsizetype i = 0; i < line.size(); ++i) {
    const QChar ch = line.at(i);
    if (quote == u'"') {
      if (ch == u'\\' && i + 1 < line.size()) {
        const QChar nxt = line.at(i + 1);
        if (nxt == u'"' || nxt == u'\\' || nxt == u'$' || nxt == u'`') {
          cur.append(nxt);
          ++i;
          continue;
        }
      }
      if (ch == u'"') {
        quote = QChar();
        continue;
      }
      cur.append(ch);
      continue;
    }
    if (quote == u'\'') {
      if (ch == u'\'') {
        quote = QChar();
        continue;
      }
      cur.append(ch);
      continue;
    }
    if (ch == u' ' || ch == u'\t') {
      if (hasToken) {
        rawArgs.append(cur);
        cur.clear();
        hasToken = false;
      }
      continue;
    }
    if (ch == u'"' || ch == u'\'') {
      quote = ch;
      hasToken = true;
      continue;
    }
    if (ch == u'\\' && i + 1 < line.size()) {
      cur.append(line.at(++i));
      hasToken = true;
      continue;
    }
    cur.append(ch);
    hasToken = true;
  }
  if (hasToken) {
    rawArgs.append(cur);
  }

  QStringList out;
  out.reserve(rawArgs.size());
  const auto& codes = fieldCodes();
  for (QString tok : rawArgs) {
    if (codes.contains(tok)) continue;
    tok.replace(QStringLiteral("%%"), QStringLiteral("%"));
    out.append(tok);
  }
  return out;
}

QString sessionIdFromPath(const QString& filePath) {
  if (filePath.isEmpty()) return {};
  const qsizetype slash = filePath.lastIndexOf(u'/');
  QString base = (slash >= 0) ? filePath.mid(slash + 1) : filePath;
  if (base.endsWith(QStringLiteral(".desktop"), Qt::CaseInsensitive)) {
    base.chop(8);
  }
  return base;
}

QStringList buildSessionEnvironment(const QString& sessionType,
                                    const QString& desktopNames,
                                    const QString& id) {
  const QString type = (sessionType == QStringLiteral("x11")) ? QStringLiteral("x11") : QStringLiteral("wayland");
  QStringList env = {
      QStringLiteral("XDG_SESSION_TYPE=") + type,
      QStringLiteral("XDG_SESSION_CLASS=user"),
  };

  QStringList names;
  for (const QString& part : desktopNames.split(u';')) {
    const QString trimmed = part.trimmed();
    if (!trimmed.isEmpty()) names.append(trimmed);
  }

  if (!names.isEmpty()) {
    env.append(QStringLiteral("XDG_CURRENT_DESKTOP=") + names.join(u':'));
    env.append(QStringLiteral("XDG_SESSION_DESKTOP=") + names.first());
  } else if (!id.isEmpty()) {
    env.append(QStringLiteral("XDG_SESSION_DESKTOP=") + id);
  }
  if (!id.isEmpty()) {
    env.append(QStringLiteral("DESKTOP_SESSION=") + id);
  }
  return env;
}

bool supportsSeamlessHandover(const SessionEntry& session, const QStringList& envList) {
  QString sessionType;
  QString currentDesktop;
  for (const QString& entry : envList) {
    if (entry.startsWith(QStringLiteral("XDG_SESSION_TYPE="))) {
      sessionType = entry.mid(17);
    } else if (entry.startsWith(QStringLiteral("XDG_CURRENT_DESKTOP="))) {
      currentDesktop = entry.mid(20);
    }
  }
  if (sessionType != QStringLiteral("wayland")) {
    return false;
  }
  for (const QString& d : currentDesktop.toLower().split(u':')) {
    if (d == QStringLiteral("hyprland") || d == QStringLiteral("hyprlerp")) {
      return true;
    }
  }
  const QString id = session.id.toLower();
  if (id == QStringLiteral("lerp") || id == QStringLiteral("hyprlerp") ||
      id == QStringLiteral("lerp-session") || id == QStringLiteral("hyprland") ||
      id == QStringLiteral("hyprland-uwsm")) {
    return true;
  }
  if (!session.command.isEmpty()) {
    const QString bin = session.command.first();
    const QString base = bin.mid(bin.lastIndexOf(u'/') + 1);
    if (base == QStringLiteral("hyprlerp-session") || base == QStringLiteral("Hyprland") ||
        base == QStringLiteral("start-hyprland")) {
      return true;
    }
  }
  return false;
}

QStringList resolveLaunchCommand(const std::optional<SessionEntry>& session,
                                 const QString& x11Wrapper) {
  if (!session.has_value() || session->command.isEmpty()) {
    return {QStringLiteral("Hyprland")};
  }
  if (session->sessionType == QStringLiteral("x11")) {
    const QString wrap = x11Wrapper.trimmed();
    if (!wrap.isEmpty()) {
      if (wrap == QStringLiteral("startx") || wrap.endsWith(QStringLiteral("/startx"))) {
        QStringList cmd = {
            QStringLiteral("/bin/sh"),
            QStringLiteral("-c"),
            QStringLiteral(R"(w="$1"; shift; if [ -n "${XDG_VTNR:-}" ]; then exec "$w" "$@" -- "vt${XDG_VTNR}" -keeptty; else exec "$w" "$@"; fi)"),
            QStringLiteral("--"),
            wrap,
        };
        cmd.append(session->command);
        return cmd;
      }
      QStringList cmd = {wrap};
      cmd.append(session->command);
      return cmd;
    }
  }
  return session->command;
}

std::optional<SessionEntry> parseDesktopEntry(const QString& content,
                                              const QString& filePath,
                                              const QString& sessionType) {
  if (content.isEmpty()) return std::nullopt;
  bool inMain = false;
  QMap<QString, QString> fields;

  for (const QString& rawLine : content.split(u'\n')) {
    const QString raw = rawLine.trimmed();
    if (raw.isEmpty() || raw.startsWith(u'#')) continue;
    if (raw.startsWith(u'[') && raw.endsWith(u']')) {
      inMain = (raw == QStringLiteral("[Desktop Entry]"));
      continue;
    }
    if (!inMain) continue;
    const qsizetype eq = raw.indexOf(u'=');
    if (eq <= 0) continue;
    const QString key = raw.left(eq).trimmed();
    if (!fields.contains(key)) {
      fields.insert(key, raw.mid(eq + 1).trimmed());
    }
  }

  if (fields.value(QStringLiteral("Hidden")) == QStringLiteral("true") ||
      fields.value(QStringLiteral("NoDisplay")) == QStringLiteral("true")) {
    return std::nullopt;
  }
  const QString typeField = fields.value(QStringLiteral("Type"));
  if (!typeField.isEmpty() && typeField != QStringLiteral("Application")) {
    return std::nullopt;
  }

  const QString name = fields.value(QStringLiteral("Name"));
  const QString exec = fields.value(QStringLiteral("Exec"));
  if (name.isEmpty() || exec.isEmpty()) return std::nullopt;

  const QStringList command = parseExec(exec);
  if (command.isEmpty()) return std::nullopt;

  const QString id = sessionIdFromPath(filePath);
  const QString type = (sessionType == QStringLiteral("x11")) ? QStringLiteral("x11") : QStringLiteral("wayland");

  SessionEntry entry;
  entry.id = id;
  entry.name = name;
  entry.comment = fields.value(QStringLiteral("Comment"));
  entry.exec = exec;
  entry.tryExec = fields.value(QStringLiteral("TryExec"));
  entry.command = command;
  entry.sessionType = type;
  entry.desktopNames = fields.value(QStringLiteral("DesktopNames"));
  entry.environment = buildSessionEnvironment(type, entry.desktopNames, id);
  entry.path = filePath;
  return entry;
}

std::vector<SessionEntry> sortSessions(const std::vector<SessionEntry>& sessions) {
  std::vector<SessionEntry> list;
  QSet<QString> seen;
  for (const SessionEntry& s : sessions) {
    if (s.id.isEmpty() || s.name.isEmpty() || s.command.isEmpty()) continue;
    const QString key = s.id + QLatin1Char(':') + s.sessionType;
    if (seen.contains(key)) continue;
    seen.insert(key);
    list.push_back(s);
  }

  std::sort(list.begin(), list.end(), [](const SessionEntry& a, const SessionEntry& b) {
    const int diff = sessionPriorityRank(a.id) - sessionPriorityRank(b.id);
    if (diff != 0) return diff < 0;
    if (a.sessionType != b.sessionType) {
      return a.sessionType == QStringLiteral("wayland");
    }
    return QString::compare(a.name, b.name, Qt::CaseInsensitive) < 0;
  });
  return list;
}

int resolveDefaultSessionIndex(const std::vector<SessionEntry>& sessions,
                               const QString& preferredId) {
  if (sessions.empty()) return -1;
  if (!preferredId.isEmpty()) {
    for (std::size_t i = 0; i < sessions.size(); ++i) {
      if (sessions[i].id == preferredId) {
        return static_cast<int>(i);
      }
    }
  }
  return 0;
}

const std::vector<KeyboardLayout>& commonKeyboardLayouts() {
  static const std::vector<KeyboardLayout> kLayouts = {
      {QStringLiteral("us"), {}, QStringLiteral("English (US)"), QStringLiteral("U.S."), false},
      {QStringLiteral("gb"), {}, QStringLiteral("English (UK)"), QStringLiteral("U.K."), false},
      {QStringLiteral("fr"), {}, QStringLiteral("French"), QStringLiteral("FR"), false},
      {QStringLiteral("de"), {}, QStringLiteral("German"), QStringLiteral("DE"), false},
      {QStringLiteral("es"), {}, QStringLiteral("Spanish"), QStringLiteral("ES"), false},
      {QStringLiteral("it"), {}, QStringLiteral("Italian"), QStringLiteral("IT"), false},
      {QStringLiteral("pt"), {}, QStringLiteral("Portuguese"), QStringLiteral("PT"), false},
      {QStringLiteral("br"), {}, QStringLiteral("Portuguese (Brazil)"), QStringLiteral("BR"), false},
      {QStringLiteral("ar"), {}, QStringLiteral("Arabic"), QStringLiteral("AR"), false},
      {QStringLiteral("ru"), {}, QStringLiteral("Russian"), QStringLiteral("RU"), false},
      {QStringLiteral("ua"), {}, QStringLiteral("Ukrainian"), QStringLiteral("UK"), false},
      {QStringLiteral("pl"), {}, QStringLiteral("Polish"), QStringLiteral("PL"), false},
      {QStringLiteral("tr"), {}, QStringLiteral("Turkish"), QStringLiteral("TR"), false},
      {QStringLiteral("nl"), {}, QStringLiteral("Dutch"), QStringLiteral("NL"), false},
      {QStringLiteral("se"), {}, QStringLiteral("Swedish"), QStringLiteral("SV"), false},
      {QStringLiteral("no"), {}, QStringLiteral("Norwegian"), QStringLiteral("NO"), false},
      {QStringLiteral("dk"), {}, QStringLiteral("Danish"), QStringLiteral("DA"), false},
      {QStringLiteral("fi"), {}, QStringLiteral("Finnish"), QStringLiteral("FI"), false},
      {QStringLiteral("ch"), {}, QStringLiteral("Swiss"), QStringLiteral("CH"), false},
      {QStringLiteral("ca"), {}, QStringLiteral("Canadian"), QStringLiteral("CA"), false},
      {QStringLiteral("latam"), {}, QStringLiteral("Spanish (LatAm)"), QStringLiteral("LA"), false},
      {QStringLiteral("jp"), {}, QStringLiteral("Japanese"), QStringLiteral("JA"), false},
      {QStringLiteral("kr"), {}, QStringLiteral("Korean"), QStringLiteral("KO"), false},
      {QStringLiteral("il"), {}, QStringLiteral("Hebrew"), QStringLiteral("HE"), false},
      {QStringLiteral("gr"), {}, QStringLiteral("Greek"), QStringLiteral("EL"), false},
      {QStringLiteral("cz"), {}, QStringLiteral("Czech"), QStringLiteral("CS"), false},
      {QStringLiteral("hu"), {}, QStringLiteral("Hungarian"), QStringLiteral("HU"), false},
      {QStringLiteral("ro"), {}, QStringLiteral("Romanian"), QStringLiteral("RO"), false},
      {QStringLiteral("in"), {}, QStringLiteral("Indian"), QStringLiteral("IN"), false},
  };
  return kLayouts;
}

std::optional<KeyboardLayout> lookupLayoutByCode(const QString& code) {
  const QString k = code.trimmed().toLower();
  for (const auto& entry : commonKeyboardLayouts()) {
    if (entry.code == k) return entry;
  }
  return std::nullopt;
}

std::optional<KeyboardLayout> lookupLayoutByName(const QString& name) {
  const QString raw = name.trimmed().toLower();
  if (raw.isEmpty()) return std::nullopt;
  if (raw.contains(QStringLiteral("british")) || raw.startsWith(QStringLiteral("english (uk)"))) {
    return lookupLayoutByCode(QStringLiteral("gb"));
  }
  if (raw.startsWith(QStringLiteral("spanish (latin"))) {
    return lookupLayoutByCode(QStringLiteral("latam"));
  }
  if (raw.startsWith(QStringLiteral("portuguese (brazil"))) {
    return lookupLayoutByCode(QStringLiteral("br"));
  }

  for (const auto& entry : commonKeyboardLayouts()) {
    const QString lbl = entry.label.toLower();
    const QString base = lbl.section(u' ', 0, 0);
    if (raw == lbl || raw == entry.code || raw.startsWith(base)) {
      return entry;
    }
  }
  return std::nullopt;
}

QString shortCodeForLayout(const QString& nameOrCode) {
  const QString raw = nameOrCode.trimmed();
  if (raw.isEmpty()) return {};
  if (const auto byCode = lookupLayoutByCode(raw); byCode.has_value()) return byCode->shortCode;
  if (const auto byName = lookupLayoutByName(raw); byName.has_value()) return byName->shortCode;

  QString clean;
  for (const QChar ch : raw) {
    if (ch.isLetterOrNumber()) clean.append(ch);
  }
  return (clean.isEmpty() ? raw.left(2) : clean.left(2)).toUpper();
}

std::vector<KeyboardLayout> parseLayoutSpec(const QString& layoutCsv,
                                            const QString& variantCsv) {
  const QStringList rawCodes = layoutCsv.split(u',');
  const QStringList rawVars = variantCsv.split(u',');
  std::vector<KeyboardLayout> result;
  QSet<QString> seen;

  for (qsizetype i = 0; i < rawCodes.size(); ++i) {
    const QString code = sanitizeKbCode(rawCodes[i]);
    if (code.isEmpty()) continue;
    const QString variant = (i < rawVars.size()) ? sanitizeKbVariant(rawVars[i]) : QString{};
    const QString key = code + QLatin1Char(':') + variant;
    if (seen.contains(key)) continue;
    seen.insert(key);

    const auto known = lookupLayoutByCode(code);
    QString label = known.has_value() ? known->label : code.toUpper();
    if (!variant.isEmpty()) {
      label += QStringLiteral(" (") + variant + QLatin1Char(')');
    }
    result.push_back(KeyboardLayout{
        code,
        variant,
        label,
        known.has_value() ? known->shortCode : shortCodeForLayout(code),
        true,
    });
  }
  return result;
}

std::vector<KeyboardLayout> buildLayoutCatalog(const std::vector<KeyboardLayout>& configured) {
  std::vector<KeyboardLayout> out;
  QSet<QString> seen;
  for (const auto& item : configured) {
    if (item.code.isEmpty()) continue;
    const QString key = item.code + QLatin1Char(':') + item.variant;
    if (seen.contains(key)) continue;
    seen.insert(key);
    KeyboardLayout copy = item;
    if (copy.label.isEmpty()) copy.label = copy.code.toUpper();
    if (copy.shortCode.isEmpty()) copy.shortCode = shortCodeForLayout(copy.code);
    copy.configured = true;
    out.push_back(std::move(copy));
  }
  for (const auto& item : commonKeyboardLayouts()) {
    const QString key = item.code + QLatin1Char(':') + item.variant;
    if (seen.contains(key)) continue;
    seen.insert(key);
    KeyboardLayout copy = item;
    copy.configured = false;
    out.push_back(std::move(copy));
  }
  return out;
}

MergedLayouts ensureLayoutInList(const std::vector<KeyboardLayout>& configured,
                                 const QString& code,
                                 const QString& variant) {
  const QString c = sanitizeKbCode(code);
  const QString v = sanitizeKbVariant(variant);
  MergedLayouts out;

  for (const auto& item : configured) {
    if (item.code.isEmpty()) continue;
    KeyboardLayout copy = item;
    if (copy.label.isEmpty()) copy.label = copy.code.toUpper();
    if (copy.shortCode.isEmpty()) copy.shortCode = shortCodeForLayout(copy.code);
    copy.configured = true;
    out.list.push_back(std::move(copy));
  }

  for (std::size_t i = 0; i < out.list.size(); ++i) {
    if (out.list[i].code == c && out.list[i].variant == v) {
      out.index = static_cast<int>(i);
      break;
    }
  }

  if (out.index < 0 && !c.isEmpty()) {
    const auto known = lookupLayoutByCode(c);
    QString label = known.has_value() ? known->label : c.toUpper();
    if (!v.isEmpty()) {
      label += QStringLiteral(" (") + v + QLatin1Char(')');
    }
    out.index = static_cast<int>(out.list.size());
    out.list.push_back(KeyboardLayout{
        c,
        v,
        label,
        known.has_value() ? known->shortCode : shortCodeForLayout(c),
        true,
    });
  }

  QStringList codes;
  QStringList variants;
  codes.reserve(static_cast<qsizetype>(out.list.size()));
  variants.reserve(static_cast<qsizetype>(out.list.size()));
  for (const auto& item : out.list) {
    codes.append(item.code);
    variants.append(item.variant);
  }
  out.layoutCsv = codes.join(u',');
  out.variantCsv = variants.join(u',');
  return out;
}

DiscoveryPaths defaultDiscoveryPaths() {
  DiscoveryPaths p;
  if (const QString v = qEnvironmentVariable("LERP_GREETER_ETC"); !v.isEmpty()) p.etcDir = v;
  if (const QString v = qEnvironmentVariable("LERP_GREETER_CACHE"); !v.isEmpty()) p.cacheDir = v;
  if (const QString v = qEnvironmentVariable("LERP_GREETER_STATE"); !v.isEmpty()) p.stateDir = v;
  if (const QString v = qEnvironmentVariable("LERP_GREETER_WAYLAND_SESSIONS"); !v.isEmpty()) p.waylandSessionsDir = v;
  if (const QString v = qEnvironmentVariable("LERP_GREETER_X_SESSIONS"); !v.isEmpty()) p.xSessionsDir = v;
  return p;
}

bool readCapsLockState() {
  if (!qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE")) {
    QProcess proc;
    proc.start(QStringLiteral("hyprctl"), {QStringLiteral("devices"), QStringLiteral("-j")});
    if (proc.waitForFinished(300) && proc.exitCode() == 0) {
      QJsonParseError err{};
      const QJsonDocument doc = QJsonDocument::fromJson(proc.readAllStandardOutput(), &err);
      if (err.error == QJsonParseError::NoError && doc.isObject()) {
        const QJsonArray kbs = doc.object().value(QStringLiteral("keyboards")).toArray();
        for (const QJsonValue& v : kbs) {
          if (v.isObject() && v.toObject().value(QStringLiteral("main")).toBool(false)) {
            return v.toObject().value(QStringLiteral("capsLock")).toBool(false);
          }
        }
      }
    }
  }

  const QDir ledsDir(QStringLiteral("/sys/class/leds"));
  if (!ledsDir.exists()) return false;
  for (const QString& entry : ledsDir.entryList({QStringLiteral("*capslock")}, QDir::Dirs | QDir::NoDotAndDotDot)) {
    const QByteArray val = readAllBytes(ledsDir.filePath(entry + QStringLiteral("/brightness"))).trimmed();
    if (val == "1") return true;
  }
  return false;
}

BatteryStatus discoverBattery() {
  BatteryStatus st;

  // Fast sysfs check first (zero blocking D-Bus round-trip in greeter/preview).
  const QDir psDir(QStringLiteral("/sys/class/power_supply"));
  if (psDir.exists()) {
    for (const QString& entry : psDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
      const QString base = psDir.filePath(entry);
      const QByteArray type = readAllBytes(base + QStringLiteral("/type")).trimmed();
      if (type != "Battery") continue;
      const QByteArray cap = readAllBytes(base + QStringLiteral("/capacity")).trimmed();
      bool ok = false;
      const int pct = cap.toInt(&ok);
      if (!ok) continue;
      const QByteArray status = readAllBytes(base + QStringLiteral("/status")).trimmed();
      st.available = true;
      st.percent = std::clamp(pct, 0, 100);
      st.charging = (status == "Charging" || status == "Full");
      return st;
    }
  }

  // Fallback to UPower D-Bus display device if sysfs had no battery entry.
  auto bus = QDBusConnection::systemBus();
  if (bus.isConnected()) {
    QDBusInterface dev(QStringLiteral("org.freedesktop.UPower"),
                       QStringLiteral("/org/freedesktop/UPower/devices/DisplayDevice"),
                       QStringLiteral("org.freedesktop.UPower.Device"),
                       bus);
    if (dev.isValid()) {
      const uint type = dev.property("Type").toUInt();
      if (type == 2U) { // Battery
        st.available = true;
        const double pct = dev.property("Percentage").toDouble();
        st.percent = std::clamp(static_cast<int>(std::lround(pct)), 0, 100);
        const uint state = dev.property("State").toUInt();
        st.charging = (state == 1U || state == 4U); // Charging or FullyCharged
      }
    }
  }
  return st;
}

NetworkStatus discoverNetwork() {
  NetworkStatus st;

  const QDir netDir(QStringLiteral("/sys/class/net"));
  if (netDir.exists()) {
    for (const QString& iface : netDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
      if (iface == QStringLiteral("lo")) continue;
      const QString base = netDir.filePath(iface);
      const QByteArray oper = readAllBytes(base + QStringLiteral("/operstate")).trimmed();
      if (oper != "up") continue;
      const bool isWireless = QDir(base + QStringLiteral("/wireless")).exists();
      if (!isWireless) {
        const QByteArray type = readAllBytes(base + QStringLiteral("/type")).trimmed();
        if (type == "1" && !iface.startsWith(QStringLiteral("docker")) &&
            !iface.startsWith(QStringLiteral("br-")) &&
            !iface.startsWith(QStringLiteral("veth")) &&
            !iface.startsWith(QStringLiteral("virbr")) &&
            !iface.startsWith(QStringLiteral("tailscale")) &&
            !iface.startsWith(QStringLiteral("wg"))) {
          st.ethernet = true;
        }
      } else {
        st.wifiLevel = std::max(st.wifiLevel, 2);
      }
    }
  }

  // Refine Wi-Fi signal strength from /proc/net/wireless if available.
  const QString wirelessText = QString::fromUtf8(readAllBytes(QStringLiteral("/proc/net/wireless")));
  if (!wirelessText.isEmpty()) {
    const QStringList lines = wirelessText.split(u'\n');
    for (qsizetype i = 2; i < lines.size(); ++i) {
      const QString line = lines[i].trimmed();
      if (line.isEmpty()) continue;
      const qsizetype colon = line.indexOf(u':');
      if (colon < 0) continue;
      const QStringList cols = line.mid(colon + 1).simplified().split(u' ');
      if (cols.size() >= 2) {
        QString qualStr = cols[1];
        if (qualStr.endsWith(u'.')) qualStr.chop(1);
        bool ok = false;
        const int qual = qualStr.toInt(&ok);
        if (ok) {
          const int pct = std::clamp(static_cast<int>(std::lround((qual / 70.0) * 100.0)), 0, 100);
          st.wifiLevel = wifiLevelFromSignal(pct);
          break;
        }
      }
    }
  }
  return st;
}

DiscoverySnapshot discoverSystem(const DiscoveryPaths& paths) {
  DiscoverySnapshot snap;
  snap.config = loadConfigFile(paths.etcDir);
  snap.persisted = loadStateFile(paths.stateDir);
  snap.hostname = discoverHostname();
  snap.hasStartx = !QStandardPaths::findExecutable(QStringLiteral("startx")).isEmpty();
  snap.hasOrca = !QStandardPaths::findExecutable(QStringLiteral("orca")).isEmpty();
  snap.accountsSessions = discoverAccountsSessions();
  snap.keyboard = discoverKeyboard();
  snap.battery = discoverBattery();
  snap.network = discoverNetwork();

  auto parsedUsers = parsePasswd(readPasswdViaNss(), snap.persisted.lastUser);
  for (UserEntry& u : parsedUsers) {
    const QString userCacheDir = QDir(paths.cacheDir).filePath(QStringLiteral("users/") + u.username);
    const QByteArray profJson = readAllBytes(QDir(userCacheDir).filePath(QStringLiteral("profile.json")));
    const QString wp = findCachedAsset(userCacheDir, QStringLiteral("wallpaper"));
    QString av = findCachedAsset(userCacheDir, QStringLiteral("avatar"));
    if (av.isEmpty()) {
      const QString acctIcon = QStringLiteral("/var/lib/AccountsService/icons/") + u.username;
      if (QFileInfo(acctIcon).isReadable()) av = acctIcon;
    }
    u = mergeUserProfile(u, profJson, wp, av);
  }
  snap.users = std::move(parsedUsers);
  snap.sessions = scanSessions(paths, snap.hasStartx);
  return snap;
}

DiscoverySnapshot discoverPreviewFixtures(const DiscoveryPaths& paths) {
  DiscoverySnapshot snap;
  snap.hostname = discoverHostname();
  if (snap.hostname.isEmpty()) snap.hostname = QStringLiteral("lerp-preview");
  snap.hasStartx = true;
  snap.hasOrca = true;
  snap.battery = discoverBattery();
  snap.network = discoverNetwork();
  if (snap.network.wifiLevel < 0 && !snap.network.ethernet) {
    snap.network.wifiLevel = 3;
  }
  snap.keyboard = makePreviewKeyboard();

  const QString curUser = qEnvironmentVariable("USER");
  const QString userHome = QDir::homePath();
  const LiveUserConfig liveCfg = readLiveUserConfig(userHome, /*allowXdgConfigHome=*/false);
  QString realWallpaper = liveCfg.wallpaper;
  const QString realAvatar = findUserAvatar(userHome, curUser);
  const bool realDarkMode = liveCfg.darkMode.value_or(true);
  const bool realUse24h = liveCfg.use24h.value_or(true);
  const ClockConfig realClockCfg = liveCfg.clockCfg.value_or(ClockConfig{});

  if (realWallpaper.isEmpty() && !curUser.isEmpty()) {
    const QString userCacheDir = QDir(paths.cacheDir).filePath(QStringLiteral("users/") + curUser);
    realWallpaper = findCachedAsset(userCacheDir, QStringLiteral("wallpaper"));
  }

  auto passwdUsers = parsePasswd(readPasswdViaNss(), curUser);
  if (!passwdUsers.empty()) {
    for (UserEntry& u : passwdUsers) {
      if (u.username == curUser) {
        u.wallpaper = realWallpaper;
        u.avatar = realAvatar;
        u.darkMode = realDarkMode;
        u.use24h = realUse24h;
        u.clockCfg = realClockCfg;
      } else {
        const QString userCacheDir = QDir(paths.cacheDir).filePath(QStringLiteral("users/") + u.username);
        u = mergeUserProfile(u,
                             readAllBytes(QDir(userCacheDir).filePath(QStringLiteral("profile.json"))),
                             findCachedAsset(userCacheDir, QStringLiteral("wallpaper")),
                             findCachedAsset(userCacheDir, QStringLiteral("avatar")));
        if (u.wallpaper.isEmpty()) u.wallpaper = realWallpaper;
      }
    }
    snap.users = std::move(passwdUsers);
  } else {
    UserEntry demo;
    demo.username = curUser.isEmpty() ? QStringLiteral("alex") : curUser;
    demo.uid = 1000;
    demo.displayName = curUser.isEmpty() ? QStringLiteral("Alex Rivera") : curUser;
    demo.initials = initialsFor(demo.displayName);
    demo.avatar = realAvatar;
    demo.wallpaper = realWallpaper;
    demo.darkMode = realDarkMode;
    demo.use24h = realUse24h;
    demo.clockCfg = realClockCfg;
    snap.users.push_back(std::move(demo));
  }

  snap.sessions = scanSessions(paths, true);
  if (snap.sessions.empty()) {
    snap.sessions = {
        {QStringLiteral("lerp"), QStringLiteral("Lerp"), QStringLiteral("Lerp desktop session"),
         QStringLiteral("hyprlerp-session"), {}, {QStringLiteral("hyprlerp-session")},
         QStringLiteral("wayland"), QStringLiteral("Hyprland"),
         buildSessionEnvironment(QStringLiteral("wayland"), QStringLiteral("Hyprland"), QStringLiteral("lerp")),
         {}},
        {QStringLiteral("hyprland"), QStringLiteral("Hyprland"), QStringLiteral("Hyprland Wayland compositor"),
         QStringLiteral("Hyprland"), {}, {QStringLiteral("Hyprland")},
         QStringLiteral("wayland"), QStringLiteral("Hyprland"),
         buildSessionEnvironment(QStringLiteral("wayland"), QStringLiteral("Hyprland"), QStringLiteral("hyprland")),
         {}},
        {QStringLiteral("plasma"), QStringLiteral("Plasma (Wayland)"), QStringLiteral("KDE Plasma"),
         QStringLiteral("startplasma-wayland"), {}, {QStringLiteral("startplasma-wayland")},
         QStringLiteral("wayland"), QStringLiteral("KDE"),
         buildSessionEnvironment(QStringLiteral("wayland"), QStringLiteral("KDE"), QStringLiteral("plasma")),
         {}},
    };
  }
  return snap;
}

DiscoverySnapshot discoverLockUser(const DiscoveryPaths& paths, bool previewMode) {
  DiscoverySnapshot snap;
  snap.config = loadConfigFile(paths.etcDir);
  snap.hostname = discoverHostname();
  if (snap.hostname.isEmpty()) snap.hostname = QStringLiteral("lerp");
  snap.hasOrca = previewMode || !QStandardPaths::findExecutable(QStringLiteral("orca")).isEmpty();
  snap.battery = discoverBattery();
  snap.network = discoverNetwork();
  if (previewMode && snap.network.wifiLevel < 0 && !snap.network.ethernet) {
    snap.network.wifiLevel = 3;
  }
  snap.keyboard = previewMode ? makePreviewKeyboard() : discoverKeyboard();

  UserEntry cur;
  QString homeDir = QDir::homePath();
  if (const struct passwd* pw = ::getpwuid(::getuid()); pw && pw->pw_name && pw->pw_name[0] != '\0') {
    cur.username = QString::fromLocal8Bit(pw->pw_name);
    cur.uid = static_cast<int>(pw->pw_uid);
    const QString gecos = QString::fromLocal8Bit(pw->pw_gecos ? pw->pw_gecos : "")
                              .section(u',', 0, 0)
                              .trimmed();
    cur.displayName = gecos.isEmpty() ? cur.username : gecos;
    if (pw->pw_dir && pw->pw_dir[0] != '\0') {
      homeDir = QString::fromLocal8Bit(pw->pw_dir);
    }
  } else {
    cur.username = qEnvironmentVariable("USER");
    if (cur.username.isEmpty()) cur.username = QStringLiteral("user");
    cur.displayName = cur.username;
  }
  cur.initials = initialsFor(cur.displayName);
  cur.darkMode = snap.config.darkMode;
  cur.use24h = snap.config.use24h;
  cur.clockCfg = snap.config.clockCfg;

  if (!cur.username.isEmpty()) {
    const QString userCacheDir = QDir(paths.cacheDir).filePath(QStringLiteral("users/") + cur.username);
    const QByteArray profJson = readAllBytes(QDir(userCacheDir).filePath(QStringLiteral("profile.json")));
    const QString cachedWp = findCachedAsset(userCacheDir, QStringLiteral("wallpaper"));
    const QString cachedAv = findCachedAsset(userCacheDir, QStringLiteral("avatar"));
    cur = mergeUserProfile(cur, profJson, cachedWp, cachedAv);
  }

  if (!homeDir.isEmpty()) {
    const LiveUserConfig liveCfg = readLiveUserConfig(homeDir, /*allowXdgConfigHome=*/true);
    if (liveCfg.darkMode.has_value()) cur.darkMode = *liveCfg.darkMode;
    if (liveCfg.use24h.has_value()) cur.use24h = *liveCfg.use24h;
    if (liveCfg.clockCfg.has_value()) cur.clockCfg = *liveCfg.clockCfg;
    if (liveCfg.highContrast.has_value()) snap.persisted.highContrast = *liveCfg.highContrast;
    if (liveCfg.reduceMotion.has_value()) snap.persisted.reduceMotion = *liveCfg.reduceMotion;

    if (const QString avatar = findUserAvatar(homeDir, cur.username); !avatar.isEmpty()) {
      cur.avatar = avatar;
    }

    const QString awwwWallpaper = findAwwwWallpaper(homeDir);
    if (!awwwWallpaper.isEmpty()) {
      cur.wallpaper = awwwWallpaper;
    } else if (!liveCfg.wallpaper.isEmpty()) {
      cur.wallpaper = liveCfg.wallpaper;
    }
  }

  if (cur.wallpaper.isEmpty() && isSafePath(snap.config.defaultWallpaper) &&
      QFileInfo(snap.config.defaultWallpaper).isReadable()) {
    cur.wallpaper = snap.config.defaultWallpaper;
  }

  snap.users.push_back(std::move(cur));
  return snap;
}

bool requestSystemPowerAction(const QString& action) {
  QString method;
  if (action == QStringLiteral("poweroff")) method = QStringLiteral("PowerOff");
  else if (action == QStringLiteral("reboot")) method = QStringLiteral("Reboot");
  else if (action == QStringLiteral("suspend")) method = QStringLiteral("Suspend");
  else if (action == QStringLiteral("hibernate")) method = QStringLiteral("Hibernate");
  else return false;

  auto bus = QDBusConnection::systemBus();
  if (bus.isConnected()) {
    QDBusInterface logind(QStringLiteral("org.freedesktop.login1"),
                          QStringLiteral("/org/freedesktop/login1"),
                          QStringLiteral("org.freedesktop.login1.Manager"),
                          bus);
    if (logind.isValid()) {
      const QDBusReply<void> reply = logind.call(method, false);
      if (reply.isValid()) return true;
    }
  }
  return QProcess::startDetached(QStringLiteral("systemctl"), {action});
}

} // namespace lerp::greeter
