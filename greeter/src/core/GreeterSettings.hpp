#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QMap>
#include <QString>

#include <functional>
#include <optional>

namespace lerp::greeter {

struct ClockConfig {
  int size = 138;
  QString material = QStringLiteral("glass");
  double intensity = 0.46;
  bool shortDate = true;
  bool hasCustom = false;

  bool operator==(const ClockConfig&) const = default;
};

struct GreeterConfig {
  QString defaultWallpaper;
  QString defaultWallpaperVideo;
  QString variant = QStringLiteral("default");
  bool darkMode = true;
  bool use24h = true;
  QString uiLanguage;
  bool showHostname = true;
  bool allowPowerActions = true;
  QString bannerMessage;
  ClockConfig clockCfg;

  bool operator==(const GreeterConfig&) const = default;
};

struct PersistedState {
  QString lastUser;
  QMap<QString, QString> lastSessions;
  bool highContrast = false;
  bool reduceMotion = false;
  bool largeText = false;
  bool screenReader = false;
  std::optional<bool> darkModeOverride;
  QString kbLayoutCode;

  bool operator==(const PersistedState&) const = default;
};

struct DebugFlags {
  bool debug = false;
  bool preview = false;
  bool mockFail = false;
  bool mock2fa = false;
  QString clockText;

  bool operator==(const DebugFlags&) const = default;
};

[[nodiscard]] QString sanitizeVariant(const QString& variant);
[[nodiscard]] int wifiLevelFromSignal(int signalPercent) noexcept;
[[nodiscard]] ClockConfig parseClockConfig(const QJsonObject& obj);
[[nodiscard]] GreeterConfig parseConfig(const QByteArray& jsonBytes);
[[nodiscard]] PersistedState parseState(const QByteArray& jsonBytes);
[[nodiscard]] QByteArray serializeState(const PersistedState& st);

[[nodiscard]] GreeterConfig loadConfigFile(const QString& etcDir);
[[nodiscard]] PersistedState loadStateFile(const QString& stateDir);
[[nodiscard]] bool saveStateFileAtomic(const QString& stateDir, const PersistedState& st);

[[nodiscard]] DebugFlags parseDebugFlags(const std::function<QString(const QString&)>& envGet);
[[nodiscard]] DebugFlags parseProcessDebugFlags();

} // namespace lerp::greeter
