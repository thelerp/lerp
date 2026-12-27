#include "GreeterController.hpp"

#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QLocale>
#include <QProcess>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <iostream>

namespace lerp::greeter {

namespace {

QString jsonStringLiteral(const QString& s) {
  QString out;
  out.reserve(s.size() + 2);
  out.append(u'"');
  for (const QChar ch : s) {
    if (ch == u'\\' || ch == u'"') {
      out.append(u'\\');
      out.append(ch);
    } else if (ch >= QChar(32)) {
      out.append(ch);
    }
  }
  out.append(u'"');
  return out;
}

} // namespace

GreeterController::GreeterController(QObject* parent)
    : QObject(parent)
    , m_paths(defaultDiscoveryPaths()) {
  m_clockTimer.setInterval(1000);
  connect(&m_clockTimer, &QTimer::timeout, this, &GreeterController::updateClockText);

  m_idleTimer.setSingleShot(true);
  m_idleTimer.setInterval(20000);
  connect(&m_idleTimer, &QTimer::timeout, this, [this]() {
    if (!m_machine.isBusy() && input.peek().isEmpty()) {
      engaged.set(false);
    }
  });

  m_launchTimer.setSingleShot(true);
  connect(&m_launchTimer, &QTimer::timeout, this, &GreeterController::executeLaunch);

  m_powerResetTimer.setSingleShot(true);
  m_powerResetTimer.setInterval(4000);
  connect(&m_powerResetTimer, &QTimer::timeout, this, [this]() {
    pendingPowerAction.set(QString{});
  });

  m_statusTimer.setInterval(5000);
  connect(&m_statusTimer, &QTimer::timeout, this, &GreeterController::refreshHardwareStatus);
}

GreeterController::~GreeterController() {
  m_clockTimer.stop();
  m_idleTimer.stop();
  m_launchTimer.stop();
  m_powerResetTimer.stop();
  m_statusTimer.stop();
  if (m_orcaProc && m_orcaProc->state() != QProcess::NotRunning) {
    m_orcaProc->terminate();
    m_orcaProc->waitForFinished(500);
  }
}

void GreeterController::ensureGreetd() {
  if (m_greetd) return;
  m_greetd = new GreetdClient(this);
  connect(m_greetd, &GreetdClient::authMessage, this,
          [this](const QString& msg, bool isErr, bool reqResp, bool echo) {
            applyTransition(onAuthMessage(m_machine, msg, isErr, reqResp, echo));
          });
  connect(m_greetd, &GreetdClient::authFailure, this, [this](const QString& msg) {
    cancelPendingLaunch();
    input.set(QString{});
    applyTransition(onAuthFailure(m_machine, msg));
  });
  connect(m_greetd, &GreetdClient::readyToLaunch, this, [this]() {
    applyTransition(onReadyToLaunch(m_machine));
  });
  connect(m_greetd, &GreetdClient::launched, this, [this]() {
    applyTransition(onLaunched(m_machine));
    emit quitRequested();
  });
  connect(m_greetd, &GreetdClient::protocolError, this, [this](const QString& err) {
    cancelPendingLaunch();
    input.set(QString{});
    applyTransition(onError(m_machine, err));
  });
}

void GreeterController::applyDiscoverySnapshot(const DiscoverySnapshot& snap,
                                               bool isPreview,
                                               bool isLockMode,
                                               bool seamless) {
  m_config = snap.config;
  m_persisted = snap.persisted;
  m_accountsSessions = isLockMode ? QMap<QString, QString>{} : snap.accountsSessions;
  m_hasStartx = !isLockMode && snap.hasStartx;
  m_machine = createState();

  {
    lerp::kit::BatchScope batch;
    lockMode.set(isLockMode);
    preview.set(isPreview);
    seamlessHandover.set(!isLockMode && seamless);
    hostname.set(snap.hostname);
    showHostname.set(!isLockMode && m_config.showHostname);
    allowPowerActions.set(m_config.allowPowerActions);
    bannerMessage.set(isLockMode ? QString{} : m_config.bannerMessage);

    highContrast.set(m_persisted.highContrast);
    reduceMotion.set(m_persisted.reduceMotion);
    largeText.set(m_persisted.largeText);
    hasOrca.set(snap.hasOrca);
    screenReader.set(!isLockMode && m_persisted.screenReader && snap.hasOrca);

    capsLock.set(snap.keyboard.capsLock);
    batteryAvailable.set(snap.battery.available);
    batteryPercent.set(snap.battery.percent);
    charging.set(snap.battery.charging);
    ethernet.set(snap.network.ethernet);
    wifiLevel.set(snap.network.wifiLevel);
    syncNetworkLabel();

    kbLayouts.set(snap.keyboard.configured);
    allKbLayouts.set(snap.keyboard.catalog);
    kbLayoutCode.set(snap.keyboard.activeCode);
    kbShortCode.set(shortCodeForLayout(snap.keyboard.activeCode.isEmpty()
                                           ? snap.keyboard.activeName
                                           : snap.keyboard.activeCode));

    users.set(snap.users);
    sessions.set(isLockMode ? std::vector<SessionEntry>{} : snap.sessions);
    if (isLockMode) {
      customUserMode.set(false);
      userIndex.set(snap.users.empty() ? -1 : 0);
      sessionIndex.set(-1);
      activeSession.set(std::nullopt);
    }
    syncAuthSignals();
    syncA11yAggregate();
  }
}

void GreeterController::initialize(bool previewMode,
                                   const QString& clockOverride,
                                   std::optional<bool> darkOverride) {
  ensureGreetd();
  m_debugFlags = parseProcessDebugFlags();
  const bool isPreview = previewMode || m_debugFlags.preview;
  m_clockOverride = !clockOverride.isEmpty() ? clockOverride : m_debugFlags.clockText;

  const bool seamless = !isPreview && (qEnvironmentVariable("GREETD_SEAMLESS_HANDOVER") == QStringLiteral("1"));

  m_greetd->setPreviewMode(isPreview, m_debugFlags.mockFail, m_debugFlags.mock2fa);

  const DiscoverySnapshot snap = isPreview ? discoverPreviewFixtures(m_paths) : discoverSystem(m_paths);
  m_darkOverride = darkOverride.has_value() ? darkOverride : snap.persisted.darkModeOverride;
  applyDiscoverySnapshot(snap, isPreview, /*isLockMode=*/false, seamless);

  if (!isPreview && !m_persisted.kbLayoutCode.isEmpty() &&
      m_persisted.kbLayoutCode != kbLayoutCode.peek()) {
    selectKeyboardLayout(m_persisted.kbLayoutCode);
  }

  if (screenReader.peek()) {
    applyScreenReader(true);
  }

  if (!snap.users.empty()) {
    selectUserByIndex(0);
  } else {
    enterCustomUserMode();
    sessionIndex.set(resolveDefaultSessionIndex(snap.sessions, {}));
    syncActiveSessionSignals();
  }

  updateClockText();
  m_clockTimer.start();
  if (!isPreview) {
    connectHyprEvents();
    m_statusTimer.start();
  }
}

void GreeterController::initializeLock(bool previewMode,
                                       const QString& clockOverride,
                                       std::optional<bool> darkOverride) {
  // Never let process environment variables enable mock PAM in live lock mode.
  const bool isPreview = previewMode;
  m_debugFlags = isPreview ? parseProcessDebugFlags() : DebugFlags{};
  m_clockOverride = !clockOverride.isEmpty() ? clockOverride : m_debugFlags.clockText;

  if (!m_pam) {
    m_pam = new PamAuthenticator(this);
    connect(m_pam, &PamAuthenticator::authenticated, this, [this]() {
      busy.set(false);
      errorMessage.set(QString{});
      beginLaunch();
    });
    connect(m_pam, &PamAuthenticator::authFailed, this, [this](const QString& msg) {
      cancelPendingLaunch();
      lerp::kit::BatchScope batch;
      input.set(QString{});
      busy.set(false);
      errorMessage.set(msg);
      failureCount.set(failureCount.peek() + 1);
    });
    connect(m_pam, &PamAuthenticator::infoMessage, this, [this](const QString& msg) {
      infoMessage.set(msg);
    });
  }
  m_pam->setPreviewMode(isPreview);

  const DiscoverySnapshot snap = discoverLockUser(m_paths, isPreview);
  m_darkOverride = darkOverride;
  applyDiscoverySnapshot(snap, isPreview, /*isLockMode=*/true, /*seamless=*/false);

  syncActiveUserSignals();
  updateClockText();
  m_clockTimer.start();
  if (!isPreview) {
    connectHyprEvents();
    m_statusTimer.start();
  }
}

void GreeterController::poke() {
  engaged.set(true);
  m_idleTimer.start();
}

void GreeterController::applyTransition(const TransitionResult& res) {
  m_machine = res.state;
  syncAuthSignals();

  switch (res.action.type) {
  case AuthActionType::None:
    break;
  case AuthActionType::CancelSession:
    if (m_greetd) m_greetd->cancelSession();
    break;
  case AuthActionType::CreateSession:
    if (m_greetd) m_greetd->createSession(res.action.user);
    break;
  case AuthActionType::Respond:
    if (m_greetd) m_greetd->postAuthResponse(res.action.response);
    break;
  case AuthActionType::Launch:
    beginLaunch();
    break;
  }
}

void GreeterController::syncAuthSignals() {
  lerp::kit::BatchScope batch;
  busy.set(m_machine.isBusy());
  echoInput.set(m_machine.echoInput);
  promptMessage.set(m_machine.promptMessage);
  infoMessage.set(m_machine.infoMessage);
  errorMessage.set(m_machine.errorMessage);
  failureCount.set(m_machine.failureCount);
}

void GreeterController::syncActiveUserSignals() {
  lerp::kit::BatchScope batch;
  const bool custom = customUserMode.peek();
  const auto& list = users.peek();
  const int idx = userIndex.peek();

  std::optional<UserEntry> cur;
  if (!custom && idx >= 0 && static_cast<std::size_t>(idx) < list.size()) {
    cur = list[static_cast<std::size_t>(idx)];
  }
  activeUser.set(cur);

  if (custom) {
    const QString uname = customUsername.peek().trimmed();
    activeUsername.set(uname);
    activeDisplayName.set(uname.isEmpty() ? QStringLiteral("Other") : uname);
    activeAvatar.set(QString{});
    activeInitials.set(initialsFor(uname.isEmpty() ? QStringLiteral("?") : uname));
  } else if (cur.has_value()) {
    activeUsername.set(cur->username);
    activeDisplayName.set(cur->displayName);
    activeAvatar.set(cur->avatar);
    activeInitials.set(cur->initials);
  } else {
    activeUsername.set(QString{});
    activeDisplayName.set(QString{});
    activeAvatar.set(QString{});
    activeInitials.set(QStringLiteral("?"));
  }

  const QString wp = (cur.has_value() && !cur->wallpaper.isEmpty())
                         ? cur->wallpaper
                         : m_config.defaultWallpaper;
  wallpaper.set(wp);

  const bool dm = m_darkOverride.has_value()
                      ? *m_darkOverride
                      : (cur.has_value() ? cur->darkMode : m_config.darkMode);
  darkMode.set(dm);

  const bool u24 = cur.has_value() ? cur->use24h : m_config.use24h;
  use24h.set(u24);

  const ClockConfig ck = (cur.has_value() && cur->clockCfg.hasCustom)
                             ? cur->clockCfg
                             : m_config.clockCfg;
  clockCfg.set(ck);
  updateClockText();
}

void GreeterController::syncActiveSessionSignals() {
  const auto& list = sessions.peek();
  const int idx = sessionIndex.peek();
  if (idx >= 0 && static_cast<std::size_t>(idx) < list.size()) {
    activeSession.set(list[static_cast<std::size_t>(idx)]);
  } else {
    activeSession.set(std::nullopt);
  }
}

void GreeterController::syncA11yAggregate() {
  const bool active = highContrast.peek() || largeText.peek() || reduceMotion.peek() ||
                      zoomLevel.peek() > 1.01 || oskOpen.peek() || screenReader.peek();
  anyA11yActive.set(active);
}

void GreeterController::syncNetworkLabel() {
  if (ethernet.peek()) {
    networkStatus.set(QStringLiteral("Ethernet"));
  } else if (wifiLevel.peek() >= 0) {
    networkStatus.set(QStringLiteral("Wi-Fi"));
  } else {
    networkStatus.set(QStringLiteral("Offline"));
  }
}

void GreeterController::updateClockText() {
  const QDateTime now = QDateTime::currentDateTime();
  const QLocale loc;
  const bool shortDate = clockCfg.peek().shortDate;
  dateText.set(loc.toString(now.date(),
                            shortDate ? QStringLiteral("ddd, MMM d")
                                      : QStringLiteral("dddd, MMMM d")));

  if (!m_clockOverride.isEmpty()) {
    nowText.set(m_clockOverride);
    return;
  }

  if (use24h.peek()) {
    nowText.set(now.time().toString(QStringLiteral("H:mm")));
  } else {
    const int h = now.time().hour() % 12;
    nowText.set(QString::number(h == 0 ? 12 : h) + now.time().toString(QStringLiteral(":mm")));
  }
}

void GreeterController::selectUserByIndex(int index) {
  if (lockMode.peek()) return;
  const auto& list = users.peek();
  if (m_machine.isBusy() || index < 0 || static_cast<std::size_t>(index) >= list.size()) {
    return;
  }
  {
    lerp::kit::BatchScope batch;
    customUserMode.set(false);
    customUsername.set(QString{});
    userIndex.set(index);
    input.set(QString{});
  }
  const UserEntry& u = list[static_cast<std::size_t>(index)];
  applyTransition(selectUser(m_machine, u.username));
  syncActiveUserSignals();

  QString pref = m_persisted.lastSessions.value(u.username);
  if (pref.isEmpty()) pref = m_accountsSessions.value(u.username);
  const int si = resolveDefaultSessionIndex(sessions.peek(), pref);
  if (si >= 0) {
    sessionIndex.set(si);
    syncActiveSessionSignals();
  }
}

void GreeterController::enterCustomUserMode() {
  if (lockMode.peek() || m_machine.isBusy()) return;
  {
    lerp::kit::BatchScope batch;
    customUserMode.set(true);
    input.set(QString{});
  }
  applyTransition(selectUser(m_machine, customUsername.peek()));
  syncActiveUserSignals();
}

void GreeterController::setCustomUsername(const QString& name) {
  if (lockMode.peek() || m_machine.isBusy()) return;
  customUsername.set(name);
  applyTransition(selectUser(m_machine, name));
  syncActiveUserSignals();
}

void GreeterController::selectSession(int index) {
  if (lockMode.peek()) return;
  const auto& list = sessions.peek();
  if (index < 0 || static_cast<std::size_t>(index) >= list.size()) return;
  sessionIndex.set(index);
  syncActiveSessionSignals();
  persistState();
}

void GreeterController::setInput(const QString& text) {
  if (busy.peek() || m_machine.isBusy() || leaving.peek()) return;
  input.set(text);
}

void GreeterController::typeChar(const QString& ch, bool intoUsername) {
  if (busy.peek() || m_machine.isBusy() || leaving.peek() || ch.isEmpty()) return;
  poke();
  if (!lockMode.peek() && customUserMode.peek() && intoUsername) {
    setCustomUsername(customUsername.peek() + ch);
  } else {
    input.set(input.peek() + ch);
  }
}

void GreeterController::backspace(bool clearAll, bool intoUsername) {
  if (busy.peek() || m_machine.isBusy() || leaving.peek()) return;
  poke();
  if (!lockMode.peek() && customUserMode.peek() && intoUsername) {
    QString s = customUsername.peek();
    if (clearAll) s.clear();
    else if (!s.isEmpty()) s.chop(1);
    setCustomUsername(s);
  } else {
    QString s = input.peek();
    if (clearAll) s.clear();
    else if (!s.isEmpty()) s.chop(1);
    input.set(s);
  }
}

void GreeterController::submit() {
  if (lockMode.peek()) {
    if (busy.peek() || leaving.peek() || !m_pam) return;
    QString payload = input.peek();
    {
      lerp::kit::BatchScope batch;
      input.set(QString{});
      errorMessage.set(QString{});
      infoMessage.set(QString{});
      busy.set(true);
    }
    m_pam->authenticate(std::move(payload));
    return;
  }

  if (m_machine.isBusy()) return;
  const QString user = activeUsername.peek();
  if (user.isEmpty()) {
    applyTransition(beginAuth(m_machine, QString{}, std::nullopt));
    return;
  }
  if (m_machine.username != user) {
    applyTransition(selectUser(m_machine, user));
  }
  const QString payload = input.peek();
  input.set(QString{});
  applyTransition(submitInput(m_machine, payload));
}

void GreeterController::cancelPendingLaunch() {
  m_launchTimer.stop();
  leaving.set(false);
  m_launchDispatched = false;
}

void GreeterController::cancelAuth() {
  cancelPendingLaunch();
  if (lockMode.peek()) {
    lerp::kit::BatchScope batch;
    input.set(QString{});
    pendingPowerAction.set(QString{});
    errorMessage.set(QString{});
    infoMessage.set(QString{});
    return;
  }
  input.set(QString{});
  pendingPowerAction.set(QString{});
  applyTransition(cancel(m_machine));
}

void GreeterController::beginLaunch() {
  m_launchDispatched = false;
  leaving.set(true);
  persistState();
  const int ms = m_uiControlsLaunch
                     ? (reduceMotion.peek() ? 100 : 800)
                     : (reduceMotion.peek() ? 30 : (seamlessHandover.peek() ? 340 : 280));
  m_launchTimer.start(ms);
}

void GreeterController::completeLaunch() {
  if (!leaving.peek() || m_launchDispatched) return;
  m_launchTimer.stop();
  executeLaunch();
}

void GreeterController::executeLaunch() {
  if (m_launchDispatched) return;
  m_launchDispatched = true;

  if (lockMode.peek()) {
    emit unlockRequested();
    return;
  }

  const auto sess = activeSession.peek();
  const QStringList cmd = resolveLaunchCommand(sess, m_hasStartx ? QStringLiteral("startx") : QString{});
  const QStringList baseEnv = sess.has_value() && !sess->environment.isEmpty()
                                  ? sess->environment
                                  : QStringList{QStringLiteral("XDG_SESSION_TYPE=wayland"),
                                                QStringLiteral("XDG_SESSION_CLASS=user")};

  QStringList env;
  env.reserve(baseEnv.size() + 2);
  for (const QString& entry : baseEnv) {
    if (entry.startsWith(QStringLiteral("GREETD_SEAMLESS_HANDOVER=")) ||
        entry.startsWith(QStringLiteral("GREETD_SEAMLESS_WALLPAPER="))) {
      continue;
    }
    env.append(entry);
  }

  const bool useSeamless = seamlessHandover.peek() && sess.has_value() &&
                           supportsSeamlessHandover(*sess, env);
  if (useSeamless) {
    env.append(QStringLiteral("GREETD_SEAMLESS_HANDOVER=1"));
    QString wp = wallpaper.peek();
    if (wp.startsWith(QLatin1String("file://"), Qt::CaseInsensitive)) {
      const QUrl url(wp);
      if (url.isLocalFile()) wp = url.toLocalFile();
    }
    if (isSafePath(wp)) {
      env.append(QStringLiteral("GREETD_SEAMLESS_WALLPAPER=") + wp);
    }
  }

  if (preview.peek()) {
    std::cerr << "[greeter:preview] launch user=" << activeUsername.peek().toStdString()
              << " cmd=" << cmd.join(u' ').toStdString() << '\n';
  }
  if (m_greetd) {
    m_greetd->startSession(cmd, env);
  }
}

void GreeterController::exitPreview() {
  if (preview.peek()) {
    emit quitRequested();
  }
}

void GreeterController::persistState() {
  if (preview.peek() || lockMode.peek()) return;
  PersistedState next = m_persisted;
  const QString uname = activeUsername.peek();
  if (!uname.isEmpty()) {
    next.lastUser = uname;
    if (const auto sess = activeSession.peek(); sess.has_value() && !sess->id.isEmpty()) {
      next.lastSessions.insert(uname, sess->id);
    }
  }
  next.highContrast = highContrast.peek();
  next.reduceMotion = reduceMotion.peek();
  next.largeText = largeText.peek();
  next.screenReader = screenReader.peek();
  next.darkModeOverride = m_darkOverride;
  next.kbLayoutCode = kbLayoutCode.peek();
  m_persisted = next;
  (void)saveStateFileAtomic(m_paths.stateDir, next);
}

void GreeterController::toggleDarkMode() {
  m_darkOverride = !darkMode.peek();
  darkMode.set(*m_darkOverride);
  persistState();
}

void GreeterController::toggleHighContrast() {
  highContrast.set(!highContrast.peek());
  syncA11yAggregate();
  persistState();
}

void GreeterController::toggleLargeText() {
  largeText.set(!largeText.peek());
  syncA11yAggregate();
  persistState();
}

void GreeterController::toggleReduceMotion() {
  reduceMotion.set(!reduceMotion.peek());
  syncA11yAggregate();
  persistState();
}

void GreeterController::toggleOsk() {
  oskOpen.set(!oskOpen.peek());
  syncA11yAggregate();
}

void GreeterController::setZoomLevel(double level) {
  const double z = (level >= 1.0 && level <= 3.0) ? level : 1.0;
  zoomLevel.set(z);
  syncA11yAggregate();
  if (!preview.peek()) {
    const QString lua = QStringLiteral("hl.config({ cursor = { zoom_factor = %1 } })")
                            .arg(z, 0, 'f', 2);
    QProcess::startDetached(QStringLiteral("hyprctl"), {QStringLiteral("eval"), lua});
  }
}

void GreeterController::applyScreenReader(bool enabled) {
  if (preview.peek()) return;
  if (enabled && hasOrca.peek()) {
    if (!m_orcaProc) {
      m_orcaProc = new QProcess(this);
    }
    if (m_orcaProc->state() == QProcess::NotRunning) {
      m_orcaProc->start(QStringLiteral("orca"), {QStringLiteral("--replace")});
    }
  } else if (m_orcaProc && m_orcaProc->state() != QProcess::NotRunning) {
    m_orcaProc->terminate();
  }
}

void GreeterController::toggleScreenReader() {
  if (!hasOrca.peek() && !preview.peek()) return;
  const bool next = !screenReader.peek();
  screenReader.set(next);
  applyScreenReader(next);
  syncA11yAggregate();
  persistState();
}

void GreeterController::selectKeyboardLayout(const QString& code, const QString& variant) {
  const MergedLayouts merged = ensureLayoutInList(kbLayouts.peek(), code, variant);
  if (merged.index < 0 || static_cast<std::size_t>(merged.index) >= merged.list.size()) {
    return;
  }
  const KeyboardLayout& chosen = merged.list[static_cast<std::size_t>(merged.index)];
  {
    lerp::kit::BatchScope batch;
    kbLayouts.set(merged.list);
    allKbLayouts.set(buildLayoutCatalog(merged.list));
    kbLayoutCode.set(chosen.code);
    kbShortCode.set(chosen.shortCode);
  }
  persistState();

  if (preview.peek()) return;
  const QString lua = QStringLiteral("hl.config({ input = { kb_layout = %1, kb_variant = %2 } })")
                          .arg(jsonStringLiteral(merged.layoutCsv),
                               jsonStringLiteral(merged.variantCsv));
  const QString batchCmd = QStringLiteral("eval %1 ; switchxkblayout all %2")
                               .arg(lua, QString::number(merged.index));
  QProcess::startDetached(QStringLiteral("hyprctl"), {QStringLiteral("--batch"), batchCmd});
}

void GreeterController::cycleKeyboardLayout() {
  const auto& list = kbLayouts.peek();
  if (list.size() > 1) {
    std::size_t cur = 0;
    const QString activeCode = kbLayoutCode.peek();
    for (std::size_t i = 0; i < list.size(); ++i) {
      if (list[i].code == activeCode) {
        cur = i;
        break;
      }
    }
    const auto& next = list[(cur + 1) % list.size()];
    selectKeyboardLayout(next.code, next.variant);
    return;
  }
  if (preview.peek()) {
    selectKeyboardLayout(kbLayoutCode.peek() == QStringLiteral("ar")
                             ? QStringLiteral("us")
                             : QStringLiteral("ar"));
    return;
  }
  QProcess::startDetached(QStringLiteral("hyprctl"),
                          {QStringLiteral("switchxkblayout"), QStringLiteral("all"), QStringLiteral("next")});
}

void GreeterController::requestPower(const QString& action) {
  if (!allowPowerActions.peek()) return;
  if (action != QStringLiteral("poweroff") && action != QStringLiteral("reboot") &&
      action != QStringLiteral("suspend") && action != QStringLiteral("hibernate")) {
    return;
  }
  if (pendingPowerAction.peek() == action) {
    m_powerResetTimer.stop();
    pendingPowerAction.set(QString{});
    if (preview.peek()) {
      std::cerr << "[greeter:preview] power action: " << action.toStdString() << '\n';
      return;
    }
    (void)requestSystemPowerAction(action);
  } else {
    pendingPowerAction.set(action);
    m_powerResetTimer.start();
  }
}

void GreeterController::clearPendingPower() {
  m_powerResetTimer.stop();
  pendingPowerAction.set(QString{});
}

void GreeterController::checkCaps() {
  if (preview.peek()) return;
  capsLock.set(readCapsLockState());
}

void GreeterController::togglePreviewCaps() {
  if (preview.peek()) {
    capsLock.set(!capsLock.peek());
  }
}

void GreeterController::connectHyprEvents() {
  const QString sig = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
  const QString rt = qEnvironmentVariable("XDG_RUNTIME_DIR");
  if (sig.isEmpty() || rt.isEmpty()) return;

  const QString sockPath = QDir(rt).filePath(QStringLiteral("hypr/") + sig + QStringLiteral("/.socket2.sock"));
  if (!QFileInfo::exists(sockPath)) return;

  m_hyprSock = new QLocalSocket(this);
  connect(m_hyprSock, &QLocalSocket::readyRead, this, &GreeterController::onHyprEventData);
  m_hyprSock->connectToServer(sockPath);
}

void GreeterController::onHyprEventData() {
  if (!m_hyprSock) return;
  m_hyprBuf.append(m_hyprSock->readAll());
  while (true) {
    const qsizetype nl = m_hyprBuf.indexOf('\n');
    if (nl < 0) break;
    const QString line = QString::fromUtf8(m_hyprBuf.left(nl)).trimmed();
    m_hyprBuf.remove(0, nl + 1);
    if (line.startsWith(QStringLiteral("activelayout>>"))) {
      const QString data = line.mid(14);
      const qsizetype comma = data.lastIndexOf(u',');
      const QString name = (comma >= 0) ? data.mid(comma + 1).trimmed() : data.trimmed();
      if (!name.isEmpty()) {
        if (const auto matched = lookupLayoutByName(name); matched.has_value()) {
          kbLayoutCode.set(matched->code);
          kbShortCode.set(matched->shortCode);
        } else {
          kbShortCode.set(shortCodeForLayout(name));
        }
      }
    }
  }
}

void GreeterController::refreshHardwareStatus() {
  const BatteryStatus bat = discoverBattery();
  const NetworkStatus net = discoverNetwork();
  lerp::kit::BatchScope batch;
  batteryAvailable.set(bat.available);
  batteryPercent.set(bat.percent);
  charging.set(bat.charging);
  ethernet.set(net.ethernet);
  wifiLevel.set(net.wifiLevel);
  syncNetworkLabel();
  capsLock.set(readCapsLockState());
}

} // namespace lerp::greeter
