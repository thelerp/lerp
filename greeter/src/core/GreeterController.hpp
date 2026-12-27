#pragma once

#include "GreetdClient.hpp"
#include "GreeterDiscovery.hpp"
#include "GreeterSettings.hpp"
#include "GreeterState.hpp"
#include "lock/PamAuthenticator.hpp"

#include <lerp/kit/Reactive.hpp>

#include <QLocalSocket>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QTimer>

#include <optional>
#include <vector>

namespace lerp::greeter {

class GreeterController final : public QObject {
  Q_OBJECT
public:
  explicit GreeterController(QObject* parent = nullptr);
  ~GreeterController() override;

  void initialize(bool previewMode,
                  const QString& clockOverride = {},
                  std::optional<bool> darkOverride = std::nullopt);
  void initializeLock(bool previewMode,
                      const QString& clockOverride = {},
                      std::optional<bool> darkOverride = std::nullopt);

  void setPaths(const DiscoveryPaths& paths) { m_paths = paths; }
  void setUiControlsLaunch(bool enabled) noexcept { m_uiControlsLaunch = enabled; }
  [[nodiscard]] const AuthState& authState() const noexcept { return m_machine; }

  // Actions
  void poke();
  void selectUserByIndex(int index);
  void enterCustomUserMode();
  void setCustomUsername(const QString& name);
  void selectSession(int index);
  void setInput(const QString& text);
  void typeChar(const QString& ch, bool intoUsername = false);
  void backspace(bool clearAll = false, bool intoUsername = false);
  void submit();
  void cancelAuth();
  void completeLaunch();
  void exitPreview();

  void toggleDarkMode();
  void toggleHighContrast();
  void toggleLargeText();
  void toggleReduceMotion();
  void toggleOsk();
  void setZoomLevel(double level);
  void toggleScreenReader();
  void selectKeyboardLayout(const QString& code, const QString& variant = {});
  void cycleKeyboardLayout();
  void requestPower(const QString& action);
  void clearPendingPower();
  void checkCaps();
  void togglePreviewCaps();

  // Reactive state consumed by the LerpKit UI
  lerp::kit::State<QString> wallpaper{QString{}};
  lerp::kit::State<bool> darkMode{true};
  lerp::kit::State<bool> use24h{true};
  lerp::kit::State<ClockConfig> clockCfg{ClockConfig{}};

  lerp::kit::State<std::vector<UserEntry>> users{std::vector<UserEntry>{}};
  lerp::kit::State<int> userIndex{-1};
  lerp::kit::State<std::optional<UserEntry>> activeUser{std::nullopt};
  lerp::kit::State<bool> customUserMode{false};
  lerp::kit::State<QString> customUsername{QString{}};
  lerp::kit::State<QString> activeUsername{QString{}};
  lerp::kit::State<QString> activeDisplayName{QString{}};
  lerp::kit::State<QString> activeAvatar{QString{}};
  lerp::kit::State<QString> activeInitials{QStringLiteral("?")};

  lerp::kit::State<std::vector<SessionEntry>> sessions{std::vector<SessionEntry>{}};
  lerp::kit::State<int> sessionIndex{-1};
  lerp::kit::State<std::optional<SessionEntry>> activeSession{std::nullopt};

  lerp::kit::State<QString> input{QString{}};
  lerp::kit::State<QString> promptMessage{QString{}};
  lerp::kit::State<QString> infoMessage{QString{}};
  lerp::kit::State<QString> errorMessage{QString{}};
  lerp::kit::State<int> failureCount{0};
  lerp::kit::State<bool> echoInput{false};
  lerp::kit::State<bool> busy{false};
  lerp::kit::State<bool> leaving{false};
  lerp::kit::State<bool> engaged{false};

  lerp::kit::State<bool> highContrast{false};
  lerp::kit::State<bool> largeText{false};
  lerp::kit::State<bool> reduceMotion{false};
  lerp::kit::State<double> zoomLevel{1.0};
  lerp::kit::State<bool> oskOpen{false};
  lerp::kit::State<bool> hasOrca{false};
  lerp::kit::State<bool> screenReader{false};
  lerp::kit::State<bool> anyA11yActive{false};

  lerp::kit::State<bool> capsLock{false};
  lerp::kit::State<bool> batteryAvailable{false};
  lerp::kit::State<int> batteryPercent{0};
  lerp::kit::State<bool> charging{false};
  lerp::kit::State<bool> ethernet{false};
  lerp::kit::State<int> wifiLevel{-1};
  lerp::kit::State<QString> networkStatus{QString{}};

  lerp::kit::State<std::vector<KeyboardLayout>> kbLayouts{std::vector<KeyboardLayout>{}};
  lerp::kit::State<std::vector<KeyboardLayout>> allKbLayouts{std::vector<KeyboardLayout>{}};
  lerp::kit::State<QString> kbLayoutCode{QStringLiteral("us")};
  lerp::kit::State<QString> kbShortCode{QStringLiteral("U.S.")};

  lerp::kit::State<QString> hostname{QString{}};
  lerp::kit::State<bool> showHostname{true};
  lerp::kit::State<bool> allowPowerActions{true};
  lerp::kit::State<QString> bannerMessage{QString{}};
  lerp::kit::State<QString> pendingPowerAction{QString{}};

  lerp::kit::State<QString> nowText{QString{}};
  lerp::kit::State<QString> dateText{QString{}};

  lerp::kit::State<bool> preview{false};
  lerp::kit::State<bool> lockMode{false};
  lerp::kit::State<bool> seamlessHandover{false};

signals:
  void quitRequested();
  void unlockRequested();

private:
  void ensureGreetd();
  void applyDiscoverySnapshot(const DiscoverySnapshot& snap,
                              bool isPreview,
                              bool isLockMode,
                              bool seamless);
  void applyTransition(const TransitionResult& res);
  void syncAuthSignals();
  void syncActiveUserSignals();
  void syncActiveSessionSignals();
  void syncA11yAggregate();
  void syncNetworkLabel();
  void updateClockText();
  void persistState();
  void beginLaunch();
  void cancelPendingLaunch();
  void executeLaunch();
  void applyScreenReader(bool enabled);
  void connectHyprEvents();
  void onHyprEventData();
  void refreshHardwareStatus();

  DiscoveryPaths m_paths;
  GreeterConfig m_config;
  PersistedState m_persisted;
  DebugFlags m_debugFlags;
  QMap<QString, QString> m_accountsSessions;
  AuthState m_machine;
  std::optional<bool> m_darkOverride;
  QString m_clockOverride;
  bool m_hasStartx = false;
  bool m_uiControlsLaunch = false;
  bool m_launchDispatched = false;

  GreetdClient* m_greetd = nullptr;
  PamAuthenticator* m_pam = nullptr;
  QLocalSocket* m_hyprSock = nullptr;
  QByteArray m_hyprBuf;
  QProcess* m_orcaProc = nullptr;

  QTimer m_clockTimer;
  QTimer m_idleTimer;
  QTimer m_launchTimer;
  QTimer m_powerResetTimer;
  QTimer m_statusTimer;
};

} // namespace lerp::greeter
