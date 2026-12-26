#include "GreeterSettings.hpp"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonValue>
#include <QRegularExpression>
#include <QSaveFile>

#include <algorithm>

namespace lerp::greeter {

namespace {

QJsonObject parseJsonObject(const QByteArray& data) {
  if (data.trimmed().isEmpty()) {
    return {};
  }
  QJsonParseError err{};
  const QJsonDocument doc = QJsonDocument::fromJson(data, &err);
  if (err.error != QJsonParseError::NoError || !doc.isObject()) {
    return {};
  }
  return doc.object();
}

QByteArray readFileBytes(const QString& path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) {
    return {};
  }
  return f.readAll();
}

} // namespace

QString sanitizeVariant(const QString& variant) {
  static const QRegularExpression kRe(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$"));
  const QString s = variant.trimmed();
  return kRe.match(s).hasMatch() ? s : QStringLiteral("default");
}

int wifiLevelFromSignal(int signalPercent) noexcept {
  if (signalPercent < 0) return -1;
  if (signalPercent == 0) return 0;
  if (signalPercent <= 33) return 1;
  if (signalPercent <= 66) return 2;
  return 3;
}

ClockConfig parseClockConfig(const QJsonObject& obj) {
  ClockConfig cfg;
  if (obj.isEmpty()) {
    return cfg;
  }
  cfg.hasCustom = true;
  if (obj.contains(QStringLiteral("size")) && obj.value(QStringLiteral("size")).isDouble()) {
    cfg.size = std::clamp(obj.value(QStringLiteral("size")).toInt(138), 56, 220);
  }
  if (obj.contains(QStringLiteral("material")) && obj.value(QStringLiteral("material")).isString()) {
    const QString m = obj.value(QStringLiteral("material")).toString().trimmed();
    if (!m.isEmpty()) cfg.material = m;
  }
  if (obj.contains(QStringLiteral("intensity")) && obj.value(QStringLiteral("intensity")).isDouble()) {
    cfg.intensity = std::clamp(obj.value(QStringLiteral("intensity")).toDouble(0.72), 0.0, 1.0);
  }
  if (obj.contains(QStringLiteral("shortDate")) && obj.value(QStringLiteral("shortDate")).isBool()) {
    cfg.shortDate = obj.value(QStringLiteral("shortDate")).toBool(true);
  }
  return cfg;
}

GreeterConfig parseConfig(const QByteArray& jsonBytes) {
  const QJsonObject raw = parseJsonObject(jsonBytes);
  GreeterConfig cfg;

  if (const auto v = raw.value(QStringLiteral("defaultWallpaper")); v.isString()) {
    cfg.defaultWallpaper = v.toString();
  }
  if (const auto v = raw.value(QStringLiteral("defaultWallpaperVideo")); v.isString()) {
    cfg.defaultWallpaperVideo = v.toString();
  }
  if (const auto v = raw.value(QStringLiteral("variant")); v.isString()) {
    cfg.variant = sanitizeVariant(v.toString());
  }
  if (const auto v = raw.value(QStringLiteral("darkMode")); v.isBool()) {
    cfg.darkMode = v.toBool();
  }
  if (const auto v = raw.value(QStringLiteral("use24h")); v.isBool()) {
    cfg.use24h = v.toBool();
  }
  if (const auto v = raw.value(QStringLiteral("uiLanguage")); v.isString()) {
    const QString lang = v.toString().trimmed();
    if (lang != QStringLiteral("auto")) {
      cfg.uiLanguage = lang;
    }
  }
  if (const auto v = raw.value(QStringLiteral("showHostname")); v.isBool()) {
    cfg.showHostname = v.toBool();
  }
  if (const auto v = raw.value(QStringLiteral("allowPowerActions")); v.isBool()) {
    cfg.allowPowerActions = v.toBool();
  }
  if (const auto v = raw.value(QStringLiteral("bannerMessage")); v.isString()) {
    cfg.bannerMessage = v.toString().trimmed();
  }
  if (const auto v = raw.value(QStringLiteral("clockCfg")); v.isObject()) {
    cfg.clockCfg = parseClockConfig(v.toObject());
  }
  return cfg;
}

PersistedState parseState(const QByteArray& jsonBytes) {
  const QJsonObject raw = parseJsonObject(jsonBytes);
  PersistedState st;

  if (const auto v = raw.value(QStringLiteral("lastUser")); v.isString()) {
    st.lastUser = v.toString().trimmed();
  }
  if (const auto v = raw.value(QStringLiteral("lastSessions")); v.isObject()) {
    const QJsonObject map = v.toObject();
    for (auto it = map.constBegin(); it != map.constEnd(); ++it) {
      if (it.value().isString()) {
        const QString sess = it.value().toString().trimmed();
        if (!sess.isEmpty()) {
          st.lastSessions.insert(it.key(), sess);
        }
      }
    }
  }
  st.highContrast = raw.value(QStringLiteral("highContrast")).toBool(false);
  st.reduceMotion = raw.value(QStringLiteral("reduceMotion")).toBool(false);
  st.largeText = raw.value(QStringLiteral("largeText")).toBool(false);
  st.screenReader = raw.value(QStringLiteral("screenReader")).toBool(false);

  const QJsonValue dm = raw.value(QStringLiteral("darkModeOverride"));
  if (dm.isBool()) {
    st.darkModeOverride = dm.toBool();
  }
  if (const auto v = raw.value(QStringLiteral("kbLayoutCode")); v.isString()) {
    st.kbLayoutCode = v.toString().trimmed().toLower();
  }
  return st;
}

QByteArray serializeState(const PersistedState& st) {
  QJsonObject obj;
  obj.insert(QStringLiteral("lastUser"), st.lastUser.trimmed());

  QJsonObject sessObj;
  for (auto it = st.lastSessions.constBegin(); it != st.lastSessions.constEnd(); ++it) {
    const QString val = it.value().trimmed();
    if (!val.isEmpty()) {
      sessObj.insert(it.key(), val);
    }
  }
  obj.insert(QStringLiteral("lastSessions"), sessObj);
  obj.insert(QStringLiteral("highContrast"), st.highContrast);
  obj.insert(QStringLiteral("reduceMotion"), st.reduceMotion);
  obj.insert(QStringLiteral("largeText"), st.largeText);
  obj.insert(QStringLiteral("screenReader"), st.screenReader);
  if (st.darkModeOverride.has_value()) {
    obj.insert(QStringLiteral("darkModeOverride"), *st.darkModeOverride);
  } else {
    obj.insert(QStringLiteral("darkModeOverride"), QJsonValue::Null);
  }
  obj.insert(QStringLiteral("kbLayoutCode"), st.kbLayoutCode.trimmed().toLower());

  QByteArray out = QJsonDocument(obj).toJson(QJsonDocument::Indented);
  if (!out.endsWith('\n')) {
    out.append('\n');
  }
  return out;
}

GreeterConfig loadConfigFile(const QString& etcDir) {
  return parseConfig(readFileBytes(QDir(etcDir).filePath(QStringLiteral("config.json"))));
}

PersistedState loadStateFile(const QString& stateDir) {
  return parseState(readFileBytes(QDir(stateDir).filePath(QStringLiteral("state.json"))));
}

bool saveStateFileAtomic(const QString& stateDir, const PersistedState& st) {
  QDir dir(stateDir);
  if (!dir.exists()) {
    return false;
  }
  QSaveFile sf(dir.filePath(QStringLiteral("state.json")));
  if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    return false;
  }
  const QByteArray payload = serializeState(st);
  if (sf.write(payload) != payload.size()) {
    sf.cancelWriting();
    return false;
  }
  return sf.commit();
}

DebugFlags parseDebugFlags(const std::function<QString(const QString&)>& envGet) {
  DebugFlags flags;
  if (!envGet) {
    return flags;
  }
  const auto get = [&](const QString& key) { return envGet(key); };
  flags.debug = (get(QStringLiteral("LERP_GREETER_DEBUG")) == QStringLiteral("1"));
  if (!flags.debug) {
    return flags;
  }
  flags.preview = (get(QStringLiteral("LERP_GREETER_PREVIEW")) == QStringLiteral("1"));
  flags.mockFail = (get(QStringLiteral("LERP_GREETER_MOCK_FAIL")) == QStringLiteral("1"));
  flags.mock2fa = (get(QStringLiteral("LERP_GREETER_MOCK_2FA")) == QStringLiteral("1"));
  flags.clockText = get(QStringLiteral("LERP_GREETER_CLOCK"));
  return flags;
}

DebugFlags parseProcessDebugFlags() {
  return parseDebugFlags([](const QString& key) {
    return qEnvironmentVariable(key.toUtf8().constData());
  });
}

} // namespace lerp::greeter
