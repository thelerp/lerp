#pragma once

#include "GreeterSettings.hpp"

#include <QMap>
#include <QString>
#include <QStringList>

#include <optional>
#include <vector>

namespace lerp::greeter {

struct UserEntry {
  QString username;
  int uid = 0;
  QString displayName;
  QString initials;
  QString avatar;
  QString wallpaper;
  QString wallpaperVideo;
  bool darkMode = true;
  QString variant = QStringLiteral("default");
  bool use24h = true;
  QString uiLanguage;
  ClockConfig clockCfg;

  bool operator==(const UserEntry&) const = default;
};

struct SessionEntry {
  QString id;
  QString name;
  QString comment;
  QString exec;
  QString tryExec;
  QStringList command;
  QString sessionType = QStringLiteral("wayland"); // "wayland" | "x11"
  QString desktopNames;
  QStringList environment;
  QString path;

  bool operator==(const SessionEntry&) const = default;
};

struct KeyboardLayout {
  QString code;
  QString variant;
  QString label;
  QString shortCode;
  bool configured = false;

  bool operator==(const KeyboardLayout&) const = default;
};

struct MergedLayouts {
  std::vector<KeyboardLayout> list;
  int index = -1;
  QString layoutCsv;
  QString variantCsv;
};

struct BatteryStatus {
  bool available = false;
  int percent = 0;
  bool charging = false;

  bool operator==(const BatteryStatus&) const = default;
};

struct NetworkStatus {
  bool ethernet = false;
  int wifiLevel = -1; // -1 disconnected, 0..3 bars

  bool operator==(const NetworkStatus&) const = default;
};

struct KeyboardDiscovery {
  QString activeName;
  QString activeCode;
  std::vector<KeyboardLayout> configured;
  std::vector<KeyboardLayout> catalog;
  bool capsLock = false;
};

struct DiscoveryPaths {
  QString etcDir = QStringLiteral("/etc/lerp-greeter");
  QString cacheDir = QStringLiteral("/var/cache/lerp-greeter");
  QString stateDir = QStringLiteral("/var/lib/lerp-greeter");
  QString waylandSessionsDir = QStringLiteral("/usr/share/wayland-sessions");
  QString xSessionsDir = QStringLiteral("/usr/share/xsessions");
};

struct DiscoverySnapshot {
  GreeterConfig config;
  PersistedState persisted;
  QString hostname;
  std::vector<UserEntry> users;
  QMap<QString, QString> accountsSessions;
  std::vector<SessionEntry> sessions;
  KeyboardDiscovery keyboard;
  BatteryStatus battery;
  NetworkStatus network;
  bool hasStartx = false;
  bool hasOrca = false;
};

// Pure parsing & utility functions (unit-tested headless)
[[nodiscard]] QString initialsFor(const QString& name);
[[nodiscard]] bool isLoginShell(const QString& shell);
[[nodiscard]] bool isSafePath(const QString& path);
[[nodiscard]] QString parseAwwwCacheFile(const QByteArray& raw);
[[nodiscard]] std::vector<UserEntry> parsePasswd(const QString& text,
                                                 const QString& lastUser = {},
                                                 int minUid = 1000,
                                                 int maxUid = 65533);
[[nodiscard]] UserEntry mergeUserProfile(const UserEntry& user,
                                         const QByteArray& profileJson,
                                         const QString& fallbackWallpaper = {},
                                         const QString& fallbackAvatar = {});

[[nodiscard]] QStringList parseExec(const QString& line);
[[nodiscard]] QString sessionIdFromPath(const QString& filePath);
[[nodiscard]] QStringList buildSessionEnvironment(const QString& sessionType,
                                                  const QString& desktopNames,
                                                  const QString& id);
[[nodiscard]] bool supportsSeamlessHandover(const SessionEntry& session,
                                            const QStringList& envList);
[[nodiscard]] QStringList resolveLaunchCommand(const std::optional<SessionEntry>& session,
                                               const QString& x11Wrapper);
[[nodiscard]] std::optional<SessionEntry> parseDesktopEntry(const QString& content,
                                                            const QString& filePath,
                                                            const QString& sessionType);
[[nodiscard]] std::vector<SessionEntry> sortSessions(const std::vector<SessionEntry>& sessions);
[[nodiscard]] int resolveDefaultSessionIndex(const std::vector<SessionEntry>& sessions,
                                             const QString& preferredId);

// Keyboard layout catalog & helpers
[[nodiscard]] const std::vector<KeyboardLayout>& commonKeyboardLayouts();
[[nodiscard]] std::optional<KeyboardLayout> lookupLayoutByCode(const QString& code);
[[nodiscard]] std::optional<KeyboardLayout> lookupLayoutByName(const QString& name);
[[nodiscard]] QString shortCodeForLayout(const QString& nameOrCode);
[[nodiscard]] std::vector<KeyboardLayout> parseLayoutSpec(const QString& layoutCsv,
                                                          const QString& variantCsv);
[[nodiscard]] std::vector<KeyboardLayout> buildLayoutCatalog(
    const std::vector<KeyboardLayout>& configured);
[[nodiscard]] MergedLayouts ensureLayoutInList(const std::vector<KeyboardLayout>& configured,
                                               const QString& code,
                                               const QString& variant = {});

// System discovery (native Linux/Freedesktop/D-Bus)
[[nodiscard]] DiscoveryPaths defaultDiscoveryPaths();
[[nodiscard]] DiscoverySnapshot discoverSystem(const DiscoveryPaths& paths);
[[nodiscard]] DiscoverySnapshot discoverPreviewFixtures(const DiscoveryPaths& paths);
[[nodiscard]] DiscoverySnapshot discoverLockUser(const DiscoveryPaths& paths, bool previewMode);
[[nodiscard]] bool readCapsLockState();
[[nodiscard]] BatteryStatus discoverBattery();
[[nodiscard]] NetworkStatus discoverNetwork();
[[nodiscard]] bool requestSystemPowerAction(const QString& action);

} // namespace lerp::greeter
