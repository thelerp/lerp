#pragma once

#include <QDBusArgument>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QVariantMap>

struct PortalShortcut {
    QString id;
    QVariantMap props;
};

using PortalShortcutList = QList<PortalShortcut>;

Q_DECLARE_METATYPE(PortalShortcut)
Q_DECLARE_METATYPE(PortalShortcutList)

struct PortalColor {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
};

using PortalSettingsMap = QMap<QString, QVariantMap>;

Q_DECLARE_METATYPE(PortalColor)
Q_DECLARE_METATYPE(PortalSettingsMap)

struct PortalFilterRule {
    quint32 type = 0; // 0 = glob, 1 = MIME
    QString pattern;
};
using PortalFilterRuleList = QList<PortalFilterRule>;

struct PortalFileFilter {
    QString name;
    PortalFilterRuleList rules;
};
using PortalFileFilterList = QList<PortalFileFilter>;

struct PortalChoicePair {
    QString id;
    QString value;
};
using PortalChoicePairList = QList<PortalChoicePair>;

Q_DECLARE_METATYPE(PortalFilterRule)
Q_DECLARE_METATYPE(PortalFilterRuleList)
Q_DECLARE_METATYPE(PortalFileFilter)
Q_DECLARE_METATYPE(PortalFileFilterList)
Q_DECLARE_METATYPE(PortalChoicePair)
Q_DECLARE_METATYPE(PortalChoicePairList)

inline QDBusArgument &operator<<(QDBusArgument &arg, const PortalColor &c)
{
    arg.beginStructure();
    arg << c.r << c.g << c.b;
    arg.endStructure();
    return arg;
}

inline const QDBusArgument &operator>>(const QDBusArgument &arg, PortalColor &c)
{
    arg.beginStructure();
    arg >> c.r >> c.g >> c.b;
    arg.endStructure();
    return arg;
}

inline QDBusArgument &operator<<(QDBusArgument &arg, const PortalFilterRule &r)
{
    arg.beginStructure();
    arg << r.type << r.pattern;
    arg.endStructure();
    return arg;
}

inline const QDBusArgument &operator>>(const QDBusArgument &arg, PortalFilterRule &r)
{
    arg.beginStructure();
    arg >> r.type >> r.pattern;
    arg.endStructure();
    return arg;
}

inline QDBusArgument &operator<<(QDBusArgument &arg, const PortalFileFilter &f)
{
    arg.beginStructure();
    arg << f.name << f.rules;
    arg.endStructure();
    return arg;
}

inline const QDBusArgument &operator>>(const QDBusArgument &arg, PortalFileFilter &f)
{
    arg.beginStructure();
    arg >> f.name >> f.rules;
    arg.endStructure();
    return arg;
}

inline QDBusArgument &operator<<(QDBusArgument &arg, const PortalChoicePair &p)
{
    arg.beginStructure();
    arg << p.id << p.value;
    arg.endStructure();
    return arg;
}

inline const QDBusArgument &operator>>(const QDBusArgument &arg, PortalChoicePair &p)
{
    arg.beginStructure();
    arg >> p.id >> p.value;
    arg.endStructure();
    return arg;
}

inline QDBusArgument &operator<<(QDBusArgument &arg, const PortalShortcut &sc)
{
    arg.beginStructure();
    arg << sc.id << sc.props;
    arg.endStructure();
    return arg;
}

inline const QDBusArgument &operator>>(const QDBusArgument &arg, PortalShortcut &sc)
{
    arg.beginStructure();
    arg >> sc.id >> sc.props;
    arg.endStructure();
    return arg;
}

namespace PortalDbus {

inline constexpr const char *kBusName = "org.freedesktop.impl.portal.desktop.lerp";
inline constexpr const char *kScreenSaverBus = "org.freedesktop.ScreenSaver";
inline constexpr const char *kObjectPath = "/org/freedesktop/portal/desktop";
inline constexpr const char *kGlobalAppId = "lerp-gs";

inline constexpr const char *kGsIface = "org.freedesktop.impl.portal.GlobalShortcuts";
inline constexpr const char *kRdIface = "org.freedesktop.impl.portal.RemoteDesktop";
inline constexpr const char *kWpIface = "org.freedesktop.impl.portal.Wallpaper";
inline constexpr const char *kBgIface = "org.freedesktop.impl.portal.Background";
inline constexpr const char *kAcIface = "org.freedesktop.impl.portal.AppChooser";
inline constexpr const char *kFcIface = "org.freedesktop.impl.portal.FileChooser";
inline constexpr const char *kScIface = "org.freedesktop.impl.portal.Screenshot";
inline constexpr const char *kSettingsIface = "org.freedesktop.impl.portal.Settings";
inline constexpr const char *kSsIface = "org.freedesktop.ScreenSaver";
inline constexpr const char *kSessionIface = "org.freedesktop.impl.portal.Session";
inline constexpr const char *kRequestIface = "org.freedesktop.impl.portal.Request";

inline constexpr const char *kGsInterfaceXml = R"xml(
  <interface name="org.freedesktop.impl.portal.GlobalShortcuts">
    <method name="CreateSession">
      <arg type="o" name="handle" direction="in"/>
      <arg type="o" name="session_handle" direction="in"/>
      <arg type="s" name="app_id" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="u" name="response" direction="out"/>
      <arg type="a{sv}" name="results" direction="out"/>
    </method>
    <method name="BindShortcuts">
      <arg type="o" name="handle" direction="in"/>
      <arg type="o" name="session_handle" direction="in"/>
      <arg type="a(sa{sv})" name="shortcuts" direction="in"/>
      <arg type="s" name="parent_window" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="u" name="response" direction="out"/>
      <arg type="a{sv}" name="results" direction="out"/>
    </method>
    <method name="ListShortcuts">
      <arg type="o" name="handle" direction="in"/>
      <arg type="o" name="session_handle" direction="in"/>
      <arg type="u" name="response" direction="out"/>
      <arg type="a{sv}" name="results" direction="out"/>
    </method>
    <method name="ConfigureShortcuts">
      <arg type="o" name="session_handle" direction="in"/>
      <arg type="s" name="parent_window" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
    </method>
    <signal name="Activated">
      <arg type="o" name="session_handle" direction="out"/>
      <arg type="s" name="shortcut_id" direction="out"/>
      <arg type="t" name="timestamp" direction="out"/>
      <arg type="a{sv}" name="options" direction="out"/>
    </signal>
    <signal name="Deactivated">
      <arg type="o" name="session_handle" direction="out"/>
      <arg type="s" name="shortcut_id" direction="out"/>
      <arg type="t" name="timestamp" direction="out"/>
      <arg type="a{sv}" name="options" direction="out"/>
    </signal>
    <signal name="ShortcutsChanged">
      <arg type="o" name="session_handle" direction="out"/>
      <arg type="a(sa{sv})" name="shortcuts" direction="out"/>
    </signal>
    <property name="version" type="u" access="read"/>
  </interface>
)xml";

inline constexpr const char *kRdInterfaceXml = R"xml(
  <interface name="org.freedesktop.impl.portal.RemoteDesktop">
    <method name="CreateSession">
      <arg type="o" name="handle" direction="in"/>
      <arg type="o" name="session_handle" direction="in"/>
      <arg type="s" name="app_id" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="u" name="response" direction="out"/>
      <arg type="a{sv}" name="results" direction="out"/>
    </method>
    <method name="SelectDevices">
      <arg type="o" name="handle" direction="in"/>
      <arg type="o" name="session_handle" direction="in"/>
      <arg type="s" name="app_id" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="u" name="response" direction="out"/>
      <arg type="a{sv}" name="results" direction="out"/>
    </method>
    <method name="Start">
      <arg type="o" name="handle" direction="in"/>
      <arg type="o" name="session_handle" direction="in"/>
      <arg type="s" name="app_id" direction="in"/>
      <arg type="s" name="parent_window" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="u" name="response" direction="out"/>
      <arg type="a{sv}" name="results" direction="out"/>
    </method>
    <method name="NotifyPointerMotion">
      <arg type="o" name="session_handle" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="d" name="dx" direction="in"/>
      <arg type="d" name="dy" direction="in"/>
    </method>
    <method name="NotifyPointerMotionAbsolute">
      <arg type="o" name="session_handle" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="u" name="stream" direction="in"/>
      <arg type="d" name="x" direction="in"/>
      <arg type="d" name="y" direction="in"/>
    </method>
    <method name="NotifyPointerButton">
      <arg type="o" name="session_handle" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="i" name="button" direction="in"/>
      <arg type="u" name="state" direction="in"/>
    </method>
    <method name="NotifyPointerAxis">
      <arg type="o" name="session_handle" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="d" name="dx" direction="in"/>
      <arg type="d" name="dy" direction="in"/>
    </method>
    <method name="NotifyPointerAxisDiscrete">
      <arg type="o" name="session_handle" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="u" name="axis" direction="in"/>
      <arg type="i" name="steps" direction="in"/>
    </method>
    <method name="NotifyKeyboardKeycode">
      <arg type="o" name="session_handle" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="i" name="keycode" direction="in"/>
      <arg type="u" name="state" direction="in"/>
    </method>
    <method name="NotifyKeyboardKeysym">
      <arg type="o" name="session_handle" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="i" name="keysym" direction="in"/>
      <arg type="u" name="state" direction="in"/>
    </method>
    <method name="NotifyTouchDown">
      <arg type="o" name="session_handle" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="u" name="stream" direction="in"/>
      <arg type="u" name="slot" direction="in"/>
      <arg type="d" name="x" direction="in"/>
      <arg type="d" name="y" direction="in"/>
    </method>
    <method name="NotifyTouchMotion">
      <arg type="o" name="session_handle" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="u" name="stream" direction="in"/>
      <arg type="u" name="slot" direction="in"/>
      <arg type="d" name="x" direction="in"/>
      <arg type="d" name="y" direction="in"/>
    </method>
    <method name="NotifyTouchUp">
      <arg type="o" name="session_handle" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="u" name="slot" direction="in"/>
    </method>
    <property name="AvailableDeviceTypes" type="u" access="read"/>
    <property name="version" type="u" access="read"/>
  </interface>
)xml";

inline constexpr const char *kWpInterfaceXml = R"xml(
  <interface name="org.freedesktop.impl.portal.Wallpaper">
    <method name="SetWallpaperURI">
      <arg type="o" name="handle" direction="in"/>
      <arg type="s" name="app_id" direction="in"/>
      <arg type="s" name="parent_window" direction="in"/>
      <arg type="s" name="uri" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="u" name="response" direction="out"/>
    </method>
    <property name="version" type="u" access="read"/>
  </interface>
)xml";

inline constexpr const char *kBgInterfaceXml = R"xml(
  <interface name="org.freedesktop.impl.portal.Background">
    <method name="GetAppState">
      <arg type="a{sv}" name="apps" direction="out"/>
    </method>
    <method name="NotifyBackground">
      <arg type="o" name="handle" direction="in"/>
      <arg type="s" name="app_id" direction="in"/>
      <arg type="s" name="name" direction="in"/>
      <arg type="u" name="response" direction="out"/>
      <arg type="a{sv}" name="results" direction="out"/>
    </method>
    <method name="EnableAutostart">
      <arg type="s" name="app_id" direction="in"/>
      <arg type="b" name="enable" direction="in"/>
      <arg type="as" name="commandline" direction="in"/>
      <arg type="u" name="flags" direction="in"/>
      <arg type="b" name="result" direction="out"/>
    </method>
    <property name="version" type="u" access="read"/>
  </interface>
)xml";

inline constexpr const char *kAcInterfaceXml = R"xml(
  <interface name="org.freedesktop.impl.portal.AppChooser">
    <method name="ChooseApplication">
      <arg type="o" name="handle" direction="in"/>
      <arg type="s" name="app_id" direction="in"/>
      <arg type="s" name="parent_window" direction="in"/>
      <arg type="as" name="choices" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="u" name="response" direction="out"/>
      <arg type="a{sv}" name="results" direction="out"/>
    </method>
    <method name="UpdateChoices">
      <arg type="o" name="handle" direction="in"/>
      <arg type="as" name="choices" direction="in"/>
    </method>
    <property name="version" type="u" access="read"/>
  </interface>
)xml";

inline constexpr const char *kScInterfaceXml = R"xml(
  <interface name="org.freedesktop.impl.portal.Screenshot">
    <method name="Screenshot">
      <arg type="o" name="handle" direction="in"/>
      <arg type="s" name="app_id" direction="in"/>
      <arg type="s" name="parent_window" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="u" name="response" direction="out"/>
      <arg type="a{sv}" name="results" direction="out"/>
    </method>
    <method name="PickColor">
      <arg type="o" name="handle" direction="in"/>
      <arg type="s" name="app_id" direction="in"/>
      <arg type="s" name="parent_window" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="u" name="response" direction="out"/>
      <arg type="a{sv}" name="results" direction="out"/>
    </method>
    <property name="version" type="u" access="read"/>
  </interface>
)xml";

inline constexpr const char *kFcInterfaceXml = R"xml(
  <interface name="org.freedesktop.impl.portal.FileChooser">
    <method name="OpenFile">
      <arg type="o" name="handle" direction="in"/>
      <arg type="s" name="app_id" direction="in"/>
      <arg type="s" name="parent_window" direction="in"/>
      <arg type="s" name="title" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="u" name="response" direction="out"/>
      <arg type="a{sv}" name="results" direction="out"/>
    </method>
    <method name="SaveFile">
      <arg type="o" name="handle" direction="in"/>
      <arg type="s" name="app_id" direction="in"/>
      <arg type="s" name="parent_window" direction="in"/>
      <arg type="s" name="title" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="u" name="response" direction="out"/>
      <arg type="a{sv}" name="results" direction="out"/>
    </method>
    <method name="SaveFiles">
      <arg type="o" name="handle" direction="in"/>
      <arg type="s" name="app_id" direction="in"/>
      <arg type="s" name="parent_window" direction="in"/>
      <arg type="s" name="title" direction="in"/>
      <arg type="a{sv}" name="options" direction="in"/>
      <arg type="u" name="response" direction="out"/>
      <arg type="a{sv}" name="results" direction="out"/>
    </method>
    <property name="version" type="u" access="read"/>
  </interface>
)xml";

inline constexpr const char *kSsInterfaceXml = R"xml(
  <interface name="org.freedesktop.ScreenSaver">
    <method name="Lock"/>
    <method name="SimulateUserActivity"/>
    <method name="GetActive"><arg type="b" name="active" direction="out"/></method>
    <method name="GetActiveTime"><arg type="u" name="seconds" direction="out"/></method>
    <method name="SetActive"><arg type="b" name="e" direction="in"/></method>
    <method name="Inhibit">
      <arg type="s" name="application_name" direction="in"/>
      <arg type="s" name="reason_for_inhibit" direction="in"/>
      <arg type="u" name="cookie" direction="out"/>
    </method>
    <method name="UnInhibit"><arg type="u" name="cookie" direction="in"/></method>
    <signal name="ActiveChanged"><arg type="b" name="new_value" direction="out"/></signal>
  </interface>
)xml";

inline constexpr const char *kSessionInterfaceXml = R"xml(
  <interface name="org.freedesktop.impl.portal.Session">
    <method name="Close"/>
    <signal name="Closed">
      <arg name="details" type="a{sv}" direction="out"/>
    </signal>
    <property name="version" type="u" access="read"/>
  </interface>
)xml";

inline constexpr const char *kRequestInterfaceXml = R"xml(
  <interface name="org.freedesktop.impl.portal.Request">
    <method name="Close"/>
  </interface>
)xml";

inline constexpr const char *kSettingsInterfaceXml = R"xml(
  <interface name="org.freedesktop.impl.portal.Settings">
    <method name="ReadAll">
      <arg type="as" name="namespaces" direction="in"/>
      <arg type="a{sa{sv}}" name="value" direction="out"/>
    </method>
    <method name="Read">
      <arg type="s" name="namespace" direction="in"/>
      <arg type="s" name="key" direction="in"/>
      <arg type="v" name="value" direction="out"/>
    </method>
    <method name="ReadOne">
      <arg type="s" name="namespace" direction="in"/>
      <arg type="s" name="key" direction="in"/>
      <arg type="v" name="value" direction="out"/>
    </method>
    <signal name="SettingChanged">
      <arg type="s" name="namespace" direction="out"/>
      <arg type="s" name="key" direction="out"/>
      <arg type="v" name="value" direction="out"/>
    </signal>
    <property name="version" type="u" access="read"/>
  </interface>
)xml";

inline QString desktopIntrospectionXml()
{
    return QString::fromLatin1(kGsInterfaceXml)
        + QString::fromLatin1(kRdInterfaceXml)
        + QString::fromLatin1(kWpInterfaceXml)
        + QString::fromLatin1(kBgInterfaceXml)
        + QString::fromLatin1(kAcInterfaceXml)
        + QString::fromLatin1(kFcInterfaceXml)
        + QString::fromLatin1(kScInterfaceXml)
        + QString::fromLatin1(kSettingsInterfaceXml);
}

inline bool isRdNoopMethod(const QString &method)
{
    return method == QLatin1String("NotifyPointerMotion")
        || method == QLatin1String("NotifyPointerMotionAbsolute")
        || method == QLatin1String("NotifyPointerButton")
        || method == QLatin1String("NotifyPointerAxis")
        || method == QLatin1String("NotifyPointerAxisDiscrete")
        || method == QLatin1String("NotifyTouchDown")
        || method == QLatin1String("NotifyTouchMotion")
        || method == QLatin1String("NotifyTouchUp");
}

} // namespace PortalDbus
